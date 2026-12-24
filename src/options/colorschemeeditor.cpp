/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "colorschemeeditor.h"
#include "desktopcolorpalette.h"
#include "widgets/nativechat/themes/BubbleColors.h"
#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QInputDialog>
#include <QJsonDocument>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <functional>

namespace {
using Colors = ColorSchemeEditor::Colors;

// Palette values from MatterLeast, sources/graphics/AppearancePalette.h
/*
MIT License

Copyright (c) 2026 Sergei Ilinykh

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/
struct Preset {
    const char *name;
    bool        dark;
    QRgb        surface, header, headerText, text, muted, link, accent, accentText, background, incoming, outgoing;
    Colors      apply(Colors colors) const
    {
        auto set = [&](QRgb color, std::initializer_list<const char *> keys) {
            for (const auto *key : keys)
                colors[QString::fromLatin1(key)] = QColor::fromRgb(color);
        };
        set(surface, { "contactlist.background", "contactlist.status-change-animation2" });
        set(header, { "contactlist.grouping.header-background", "tooltip.background" });
        set(headerText, { "contactlist.grouping.header-foreground", "tooltip.text" });
        set(accent, { "contactlist.profile.header-background" });
        set(accentText, { "contactlist.profile.header-foreground" });
        set(text,
            { "chat.text", "contactlist.status.online", "contactlist.status-change-animation1", "muc.role-norole" });
        set(muted,
            { "messages.quote", "messages.informational", "messages.usertext", "contactlist.status.offline",
              "contactlist.status-messages" });
        set(link, { "messages.link", "messages.received" });
        set(background, { "chat.background" });
        set(incoming, { "chat.bubble-incoming" });
        set(outgoing, { "chat.bubble-outgoing" });
        return colors;
    }
};
constexpr Preset presets[] = {
    { "Light", false, 0xffffff, 0xdcece3, 0x203b31, 0x20352e, 0x536c61, 0x17644e, 0x22785d, 0xffffff, 0xe4eee7,
      0xffffff, 0xc9e9d6 },
    { "Lagoon", false, 0xD8EBE9, 0xCEE5E2, 0x23433F, 0x23433F, 0x587B75, 0x1A625E, 0x287C77, 0xffffff, 0xE5F1EF,
      0xF8FDFC, 0xB8DFD7 },
    { "Sandstone", false, 0xE8DFD1, 0xE8DCC9, 0x4B3B2D, 0x4B3B2D, 0x88735E, 0x794923, 0x94613B, 0xffffff, 0xF2EBE0,
      0xFFF9F0, 0xE6CFAD },
    { "Lavender", false, 0xE2DEEF, 0xDCD5EC, 0x433650, 0x433650, 0x827290, 0x6B4597, 0x7958A5, 0xffffff, 0xF0EDF6,
      0xFCFAFF, 0xDDD0EF },
    { "Dark", true, 0x203442, 0x1d3548, 0xf2f7fa, 0xf2f7fa, 0xb7ced9, 0x94d9ef, 0x2284a9, 0xf2f7fa, 0x152532, 0x2b3e4d,
      0x215d75 },
    { "Nordic", true, 0x202E3D, 0x26394A, 0xE5EDF4, 0xE5EDF4, 0x9CAFC0, 0xA2CDDA, 0x417990, 0xffffff, 0x192531,
      0x304353, 0x28556D },
    { "Forest", true, 0x233830, 0x294438, 0xE5F0E8, 0xE5F0E8, 0xA2BDAA, 0xB4DDBE, 0x407C5C, 0xffffff, 0x192D26,
      0x30473D, 0x36644E },
    { "Twilight", true, 0x17212B, 0x242F3D, 0xE5EDF4, 0xE5EDF4, 0xBCCBD8, 0x85C9FF, 0x3675AA, 0xffffff, 0x0E1621,
      0x182533, 0x2B5278 },
};
}

// Draw and hit-test the same rectangles, with foreground roles above their surfaces.
class SchemePreview final : public QWidget {
public:
    using QWidget::QWidget;
    bool hasRole(const QString &key) const
    {
        for (const auto &region : regions_)
            if (region.key == key)
                return true;
        return false;
    }
    Colors                               colors;
    std::function<void(const QString &)> choose;
    QSize minimumSizeHint() const override { return { 260, 8 * fontMetrics().height() + 65 }; }
    QSize sizeHint() const override { return { 420, 12 * fontMetrics().height() }; }

private:
    struct Region {
        QRect   rect;
        QString key;
    };
    QVector<Region> regions_;
    QString         hover_;

    QString roleAt(QPoint point) const
    {
        for (auto it = regions_.crbegin(); it != regions_.crend(); ++it)
            if (it->rect.contains(point))
                return it->key;
        return { };
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        hover_ = roleAt(e->pos());
        update();
    }
    void leaveEvent(QEvent *) override
    {
        hover_.clear();
        update();
    }
    void mouseReleaseEvent(QMouseEvent *e) override
    {
        const auto key = roleAt(e->pos());
        if (e->button() == Qt::LeftButton && !key.isEmpty()) {
            hover_.clear();
            choose(key);
        }
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        regions_.clear();
        auto surface = [&](QRect box, QString key, int radius = 0) {
            p.setBrush(colors.value(key));
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(box, radius, radius);
            regions_.append(Region { box, key });
        };
        auto label = [&](QRect box, QString key, QString text, bool bold = false) {
            QFont f = font();
            f.setBold(bold);
            p.setFont(f);
            const QFontMetrics fm(f);
            text = fm.elidedText(text, Qt::ElideRight, box.width());
            p.setPen(colors.value(key));
            p.drawText(box, Qt::AlignLeft | Qt::AlignVCenter, text);
            box.setWidth(qMin(box.width(), fm.horizontalAdvance(text) + 2));
            regions_.append(Region { box, key });
        };
        const int h = fontMetrics().height() + 2, side = width() / 3;
        surface(rect(), "chat.background");
        surface({ 0, 0, side, height() }, "contactlist.background");
        int  y      = 0;
        auto header = [&](QString prefix, QString title) {
            surface({ 0, y, side, h + 10 }, prefix + "-background");
            label({ 8, y + 5, side - 16, h }, prefix + "-foreground", title, true);
            y += h + 10;
        };
        header("contactlist.profile.header", "Psi");
        header("contactlist.grouping.header", tr("Friends"));
        auto contact = [&](QString key, QString name) {
            label({ 10, y + 3, side - 16, h }, key, name);
            y += h + 3;
        };
        contact("contactlist.status.online", "Alex");
        contact("contactlist.status-messages", tr("Available"));
        contact("contactlist.status.away", "Nina");
        contact("contactlist.status.do-not-disturb", "Max");
        contact("contactlist.status.offline", "Robin");

        const int x = side + 10, w = width() - side - 48;
        y = qMax(6, (height() - 8 * h - 48) / 2);
        surface({ x, y, w, 4 * h + 18 }, "chat.bubble-incoming", 10);
        y += 6;
        label({ x + 10, y, w - 20, h }, "messages.received", "Alex", true);
        y += h;
        surface({ x + 10, y, 3, h }, "messages.quote");
        label({ x + 18, y, w - 28, h }, "messages.quote", tr("Ready for a walk?"));
        y += h + 2;
        label({ x + 10, y, w - 20, h }, "chat.text", tr("See you at the park!"));
        y += h;
        label({ x + 10, y, w - 20, h }, "messages.link", "psi-im.org");
        y += h + 18;
        surface({ width() - w - 10, y, w, 2 * h + 14 }, "chat.bubble-outgoing", 10);
        label({ width() - w, y + 6, w - 20, h }, "messages.sent", tr("Me"), true);
        label({ width() - w, y + h + 6, w - 20, h }, "chat.text", tr("On my way!"));
        y += 2 * h + 20;
        label({ x, y, width() - x - 6, h }, "messages.informational", tr("Alex is away"));
        for (const auto &region : regions_) {
            if (region.key != hover_)
                continue;
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(palette().highlight().color(), 1, Qt::DashLine));
            p.drawRect(region.rect.adjusted(0, 0, -1, -1));
        }
    }
};

ColorSchemeEditor::ColorSchemeEditor(QWidget *controls, QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *row = new QHBoxLayout;
    layout->addLayout(row);
    desktopBox_ = new QComboBox(this);
    desktopBox_->setObjectName("paletteSelector");
    desktopBox_->addItem(tr("Light desktop"), "light");
    desktopBox_->addItem(tr("Dark desktop"), "dark");
    desktopBox_->setToolTip(tr("Psi automatically uses the scheme matching the desktop theme."));
    schemeBox_ = new QComboBox(this);
    schemeBox_->setObjectName("schemeSelector");
    schemeBox_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    schemeBox_->setMinimumContentsLength(9);
    for (auto *box : { desktopBox_, schemeBox_ }) {
        box->setProperty("isOption", false);
        row->addWidget(box, 1);
    }
    auto *save = new QPushButton(tr("Save as…"), this);
    save->setObjectName("saveScheme");
    remove_ = new QPushButton(tr("Delete"), this);
    remove_->setObjectName("deleteScheme");
    row->addWidget(save);
    row->addWidget(remove_);
    tabs_ = new QTabWidget(this);
    layout->addWidget(tabs_, 1);
    preview_ = new SchemePreview(tabs_);
    preview_->setObjectName("schemePreview");
    preview_->setToolTip(tr("Click an element to change its color."));
    preview_->setCursor(Qt::PointingHandCursor);
    preview_->setMouseTracking(true);
    preview_->choose = [this](const QString &key) { choose(key); };
    tabs_->addTab(preview_, tr("Preview"));
    tabs_->addTab(controls, tr("All colors"));
    connect(save, &QPushButton::clicked, this, &ColorSchemeEditor::saveCopy);
    connect(remove_, &QPushButton::clicked, this, &ColorSchemeEditor::removeCopy);
    connect(desktopBox_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        desktop_ = desktopBox_->currentData().toString();
        loadSchemes();
    });
    connect(schemeBox_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int i) {
        if (i < 0)
            return;
        current_[desktop_] = choices_.at(i);
        refresh();
        emit changed();
    });
}

void ColorSchemeEditor::bind(const QString &key, QPalette::ColorRole role, QCheckBox *check, QToolButton *button)
{
    controls_.insert(key, { role, check, button });
    connect(button, &QToolButton::clicked, this, [this, key] { choose(key); });
    connect(check, &QCheckBox::toggled, this, [this, key](bool checked) {
        current_[desktop_][key] = checked ? resolved_.value(key) : QColor();
        refresh();
        emit changed();
    });
}

void ColorSchemeEditor::restore(const Palettes &current, const Palettes &defaults, const QString &desktop,
                                const QString &saved)
{
    current_ = drafts_ = current;
    defaults_          = defaults;
    saved_             = QJsonDocument::fromJson(saved.toUtf8()).object();
    desktop_           = desktop;
    const QSignalBlocker block(desktopBox_);
    desktopBox_->setCurrentIndex(desktopBox_->findData(desktop));
    loadSchemes();
}

QString ColorSchemeEditor::savedSchemes() const
{
    return saved_.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(saved_).toJson(QJsonDocument::Compact));
}

void ColorSchemeEditor::loadSchemes()
{
    const QSignalBlocker block(schemeBox_);
    schemeBox_->clear();
    choices_.clear();
    auto add = [&](const QString &name, const Colors &values, const QString &id = QString()) {
        choices_.append(values);
        schemeBox_->addItem(name, id);
    };
    const auto &base = defaults_[desktop_];
    add(tr("Custom"), drafts_.value(desktop_));
    add(tr("Psi default"), base);
    for (const auto &preset : presets)
        if (preset.dark == (desktop_ == "dark"))
            add(QString::fromLatin1(preset.name), preset.apply(base));
    const auto copies = saved_.value(desktop_).toObject();
    for (auto it = copies.begin(); it != copies.end(); ++it) {
        Colors     colors = base;
        const auto entry  = it.value().toObject();
        for (auto c = colors.begin(); c != colors.end(); ++c)
            if (entry.contains(c.key()))
                c.value() = QColor(entry.value(c.key()).toString());
        add(it.key(), colors, it.key());
    }
    refresh();
}

void ColorSchemeEditor::refresh()
{
    const auto          &values = current_[desktop_];
    const QSignalBlocker block(schemeBox_);
    int                  index = schemeBox_->currentIndex();
    if (index <= 0 || choices_.at(index) != values)
        index = choices_.indexOf(values, 1);
    if (index < 0) {
        index       = 0;
        choices_[0] = drafts_[desktop_] = values;
    }
    schemeBox_->setCurrentIndex(index);
    remove_->setEnabled(!schemeBox_->currentData().toString().isEmpty());
    resolved_ = resolve(values);
    for (auto it = controls_.cbegin(); it != controls_.cend(); ++it) {
        const QSignalBlocker guard(it->check);
        it->check->setChecked(values.value(it.key()).isValid());
        QPixmap icon(16, 16);
        icon.fill(resolved_.value(it.key()));
        it->button->setIcon(QIcon(icon));
        it->button->setToolTip(resolved_.value(it.key()).name());
    }
    preview_->colors = resolved_;
    preview_->update();
}

ColorSchemeEditor::Colors ColorSchemeEditor::resolve(Colors values) const
{
    auto palette = DesktopColorPalette::preview(desktop_, QApplication::palette());
    for (auto it = controls_.cbegin(); it != controls_.cend(); ++it)
        if (!values.value(it.key()).isValid() && it->role != QPalette::NoRole)
            values[it.key()] = palette.color(it->role);
    palette.setColor(QPalette::Base, values.value("chat.background"));
    palette.setColor(QPalette::Text, values.value("chat.text"));
    for (bool own : { false, true }) {
        const QString key = own ? "chat.bubble-outgoing" : "chat.bubble-incoming";
        if (!values.value(key).isValid())
            values[key] = BubbleColors::fill(palette, own);
    }
    return values;
}

void ColorSchemeEditor::choose(const QString &key)
{
    if (!controls_.contains(key))
        return;
    const int originalTab = tabs_->currentIndex();
    if (preview_->hasRole(key))
        tabs_->setCurrentWidget(preview_);
    const auto   before = current_.value(desktop_).value(key);
    QColorDialog dialog(resolved_.value(key), this);
    dialog.setOption(QColorDialog::DontUseNativeDialog);
    dialog.setWindowTitle(controls_.value(key).check->text().remove('&').remove(':'));
    connect(&dialog, &QColorDialog::currentColorChanged, this, [this, key](const QColor &color) {
        auto draft       = current_.value(desktop_);
        draft[key]       = color;
        QPixmap icon(16, 16);
        icon.fill(color);
        controls_.value(key).button->setIcon(QIcon(icon));
        preview_->colors = resolve(draft);
        preview_->update();
    });
    // Prefer the side with more free space so the picker doesn't cover the sample.
    dialog.ensurePolished();
    dialog.adjustSize();
    const QRect sample(tabs_->mapToGlobal(QPoint()), tabs_->size());
    if (auto *screen = QGuiApplication::screenAt(sample.center())) {
        const QRect area = screen->availableGeometry();
        const int x = area.right() - sample.right() > sample.left() - area.left() ? sample.right() + 10
                                                                                  : sample.left() - dialog.width() - 10;
        dialog.move(qBound(area.left(), x, qMax(area.left(), area.right() - dialog.width())),
                    qBound(area.top(), sample.top(), qMax(area.top(), area.bottom() - dialog.height())));
    }
    const bool accepted = dialog.exec() == QDialog::Accepted;
    tabs_->setCurrentIndex(originalTab);
    if (accepted)
        current_[desktop_][key] = dialog.selectedColor();
    refresh();
    if (accepted && before != dialog.selectedColor())
        emit changed();
}

void ColorSchemeEditor::saveCopy()
{
    auto          copies = saved_.value(desktop_).toObject();
    const QString name   = QInputDialog::getText(this, tr("Save color scheme"), tr("Name")).trimmed();
    if (name.isEmpty())
        return;
    for (int i = 0; i < schemeBox_->count(); ++i)
        if (schemeBox_->itemText(i).compare(name, Qt::CaseInsensitive) == 0) {
            QMessageBox::warning(this, tr("Save color scheme"), tr("That name is already in use."));
            return;
        }
    QJsonObject entry;
    const auto &colors = current_[desktop_];
    for (auto it = colors.cbegin(); it != colors.cend(); ++it)
        entry.insert(it.key(), it.value().isValid() ? it.value().name() : QString());
    copies.insert(name, entry);
    saved_.insert(desktop_, copies);
    loadSchemes();
    const QSignalBlocker block(schemeBox_);
    schemeBox_->setCurrentIndex(schemeBox_->findData(name));
    remove_->setEnabled(true);
    emit changed();
}

void ColorSchemeEditor::removeCopy()
{
    const QString name = schemeBox_->currentData().toString();
    if (name.isEmpty()
        || QMessageBox::question(this, tr("Delete color scheme"), tr("Delete “%1”?").arg(name)) != QMessageBox::Yes)
        return;
    auto copies = saved_.value(desktop_).toObject();
    copies.remove(name);
    if (copies.isEmpty())
        saved_.remove(desktop_);
    else
        saved_.insert(desktop_, copies);
    loadSchemes();
    emit changed();
}
