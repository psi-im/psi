/*
 * iconselect.cpp - class that allows user to select an PsiIcon from an Iconset
 * Copyright (C) 2003-2005  Michail Pishchagin
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "iconselect.h"

#include "actionlineedit.h"
#include "emojiregistry.h"
#include "EmojiSupport.h"
#include "ReactionUsage.h"
#include <QAction>
#include "iconset.h"

#include <QHelpEvent>
#include <QKeyEvent>
#include <QPaintEvent>
#include <QRegion>
#include <QTextEdit>
#include <QToolTip>
#include <QtMath>
#include <algorithm>
#include <utility>
#include <QApplication>
#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QVector>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOption>
#include <QWidgetAction>

#include <cmath>
#include <deque>


namespace {
struct Item {
    PsiIcon                    *icon  = nullptr;
    const EmojiRegistry::Emoji *emoji = nullptr;
};
using List = std::deque<Item>;

QString reactionText(const PsiIcon *icon)
{
    if (!icon)
        return {};
    const auto &registry = EmojiRegistry::instance();
    if (registry.isEmoji(icon->defaultText()))
        return icon->defaultText();
    for (const auto &alias : icon->text())
        if (registry.isEmoji(alias.text))
            return alias.text;
    return {};
}

QString rankingText(const Item &item)
{
    if (!item.icon)
        return item.emoji->code;
    const auto emoji = reactionText(item.icon);
    return emoji.isEmpty() ? item.icon->defaultText() : emoji;
}

QHash<QString, PsiIcon *> hashedIconset(const Iconset &is)
{
    QHash<QString, PsiIcon *> isIcons;
    isIcons.reserve(is.count() * 5);
    for (auto const &icon : is) {
        for (auto const &text : icon->text()) {
            isIcons.insert(text.text, icon);
        }
    }
    return isIcons;
}

void drawIconFrame(QPainter &painter, const QRect &target, const QPixmap &pix)
{
    const auto bounds = target.adjusted(2, 2, -2, -2).size();
    QSize size = pix.size() / pix.devicePixelRatio();
    if (size.width() > bounds.width() || size.height() > bounds.height()) {
        size.scale(bounds, Qt::KeepAspectRatio);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
    }
    painter.drawPixmap(QStyle::alignedRect(Qt::LeftToRight, Qt::AlignCenter, size, target), pix);
}

// One mouse-transparent surface per grid. The mask leaves static cells and
// gaps on the parent. Qt coalesces frame damage into a single paint region.
class AnimationLayer final : public QWidget {
public:
    explicit AnimationLayer(QWidget *grid) : QWidget(grid)
    {
        setObjectName(QStringLiteral("emojiAnimationLayer"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    void stop()
    {
        hide();
        for (auto &entry : playing_)
            release(entry);
        playing_.clear();
    }

    void sync(const QHash<PsiIcon *, QRect> &visible)
    {
        if (visible.isEmpty()) {
            stop();
            return;
        }
        for (auto it = playing_.begin(); it != playing_.end();) {
            if (!visible.contains(it.key())) {
                release(it.value());
                it = playing_.erase(it);
            } else {
                ++it;
            }
        }
        QRegion cells;
        for (auto it = visible.cbegin(); it != visible.cend(); ++it) {
            auto *icon = it.key();
            cells += it.value();
            auto &entry = playing_[icon];
            entry.target = it.value();
            if (entry.icon)
                continue;
            entry.icon = icon;
            entry.changed = connect(icon, &PsiIcon::pixmapChanged, this, [this, icon] {
                const auto current = playing_.constFind(icon);
                if (current != playing_.cend())
                    update(current->target);
            });
            icon->activated(false);
        }
        setGeometry(parentWidget()->rect());
        if (mask() != cells)
            setMask(cells);
        show();
        update();
    }

    void highlight(const QRect &target)
    {
        if (target == selected_)
            return;
        update(selected_);
        selected_ = target;
        update(selected_);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        QPainter painter(this);
        auto color = palette().color(QPalette::Window);
        color.setAlpha(255);
        painter.fillRect(event->rect(), color);
        if (event->region().intersects(selected_)) {
            QStyleOptionMenuItem option;
            option.initFrom(parentWidget());
            option.rect = selected_;
            option.state |= QStyle::State_Selected | QStyle::State_Enabled;
            style()->drawControl(QStyle::CE_MenuItem, &option, &painter, parentWidget());
        }
        for (const auto &entry : std::as_const(playing_)) {
            if (entry.icon && event->region().intersects(entry.target))
                drawIconFrame(painter, entry.target, entry.icon->frameImpix().pixmap());
        }
    }

private:
    struct Entry {
        QPointer<PsiIcon> icon;
        QRect target;
        QMetaObject::Connection changed;
    };
    void release(Entry &entry)
    {
        disconnect(entry.changed);
        if (entry.icon)
            entry.icon->stop();
    }
    QHash<PsiIcon *, Entry> playing_;
    QRect selected_;
};

}

// Item pointers belong to the shared iconset or the Unicode registry.
class IconSelect : public QWidget {
    Q_OBJECT

public:
    IconSelect(IconSelectPopup *popup, const char *name) : QWidget(popup), menu(popup)
    {
        setObjectName(QLatin1String(name));
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        connect(menu, &IconSelectPopup::textSelected, this, &IconSelect::closeMenu);
    }

    ~IconSelect() override { stopAnimations(); }

    void setIconset(const Iconset &pack)
    {
        reset();
        is = pack;
        if (menu->isVisible())
            prepare();
    }

    const Iconset &iconset() const { return is; }
    void setEmojiSortingEnabled(bool enabled)
    {
        if (sorted_ != enabled) {
            sorted_ = enabled;
            reset();
            if (menu->isVisible())
                prepare();
        }
    }

    void setReactionOnly(bool enabled)
    {
        if (reactionOnly_ != enabled && !is.isEmpty())
            reset();
        reactionOnly_ = enabled;
        prepare();
    }

    void setIcons(const List &items, const IconSelect &source)
    {
        reset();
        recent_ = true;
        // Hold the same implicitly shared pack as the main grid.
        is = source.iconset();
        columns_ = source.columns_;
        tile_ = source.tile_;
        emojiFont_ = source.emojiFont_;
        items_ = items;
        applyFilter();
    }

    void setTitleFilter(const QString &text)
    {
        filter_ = text;
        if (ready_)
            applyFilter();
    }

    QSize sizeHint() const override { return hint_; }
    QSize minimumSizeHint() const override { return hint_; }
    void clearHover()
    {
        pressed_ = -1;
        highlight(-1);
    }

    bool navigate(int key)
    {
        if (matches_.isEmpty())
            return false;
        int next = active_;
        switch (key) {
        case Qt::Key_Home: next = 0; break;
        case Qt::Key_Left: next += isRightToLeft() ? 1 : -1; break;
        case Qt::Key_Right: next += isRightToLeft() ? -1 : 1; break;
        case Qt::Key_Down: next += columns_; break;
        case Qt::Key_Up: next -= columns_; break;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
            emit selected(itemAt(active_ < 0 ? 0 : active_));
            return true;
        default: return false;
        }
        next = active_ < 0 ? 0 : qBound(0, next, int(matches_.size()) - 1);
        const auto target = cell(next);
        emit reveal(target);
        highlight(next);
        return true;
    }

signals:
    void updatedGeometry();
    void selected(Item item);
    void highlighted();
    void reveal(QRect rect);

private:
    IconSelectPopup *menu;
    Iconset is;
    List items_;
    QVector<int> matches_;
    QFont emojiFont_;
    QString filter_;
    QSize hint_;
    int tile_ = 1;
    int columns_ = 1;
    int active_ = -1;
    int pressed_ = -1;
    bool recent_ = false;
    bool ready_ = false;
    bool reactionOnly_ = false;
    bool sorted_ = true;
    AnimationLayer *layer_ = nullptr;

    QList<PsiIcon *> sortEmojis() const;
    QSizeF computeIconSize() const;
    void closeMenu();

    void reset()
    {
        stopAnimations();
        highlight(-1);
        pressed_ = -1;
        matches_.clear();
        items_.clear();
        ready_ = false;
    }

    void prepare()
    {
        if (ready_)
            return;
        const auto size = computeIconSize();
        emojiFont_ = qApp->font();
        EmojiSupport::applyLegacyFamily(emojiFont_);
        emojiFont_.setPixelSize(qMax(1, qRound(size.height())));
        if (!is.isEmpty()) {
            const auto icons = sorted_ ? sortEmojis() : QList<PsiIcon *>(is.begin(), is.end());
            for (auto *icon : icons)
                if (!reactionOnly_ || !reactionText(icon).isEmpty())
                    items_.push_back({ icon, nullptr });
        }
        // Classic-only packs cannot supply XEP-0444 reactions.
        if (items_.empty()) {
            const QFontMetrics metrics(emojiFont_);
            const auto &registry = EmojiRegistry::instance();
            for (auto it = registry.begin(); it != registry.end(); ++it) {
#ifdef Q_OS_WIN
                if (it.subGroup().name == QStringLiteral("country-flag"))
                    continue;
#endif
                const auto rect = metrics.boundingRect((*it).code);
                if (!rect.isEmpty() && rect.width() < rect.height() * 1.4 && rect.height() < rect.width() * 1.4)
                    items_.push_back({ nullptr, &*it });
            }
        }
        tile_ = qMax(1, qCeil(qMax(size.width(), size.height()))) + 4;
        const auto screen = menu->screen()->availableGeometry();
        const int limit = qMin(screen.width(), screen.height()) / 3;
        columns_ = qMax(1, qMin(qCeil(std::sqrt(double(items_.size()))), limit / (tile_ + 1)));
        ready_ = true;
        applyFilter();
    }

    bool matches(const Item &item) const
    {
        if (filter_.isEmpty())
            return true;
        auto contains = [this](const QString &s) { return s.contains(filter_, Qt::CaseInsensitive); };
        if (item.emoji)
            return contains(item.emoji->name) || contains(item.emoji->code);
        if (contains(item.icon->name()))
            return true;
        for (const auto &alias : item.icon->text())
            if (contains(alias.text))
                return true;
        return false;
    }

    void applyFilter()
    {
        highlight(-1);
        pressed_ = -1;
        matches_.clear();
        matches_.reserve(int(items_.size()));
        for (int i = 0; i < int(items_.size()); ++i)
            if (matches(items_[i]))
                matches_.append(i);
        const int rows = (int(matches_.size()) + columns_ - 1) / columns_;
        hint_ = QSize(columns_ * (tile_ + 1), qMax(recent_ ? 0 : 1, rows) * (tile_ + 1));
        updateGeometry();
        update();
        emit updatedGeometry();
        syncAnimations();
    }

    const Item &itemAt(int index) const { return items_[matches_.at(index)]; }
    QRect cell(int index) const
    {
        const int step = tile_ + 1;
        return QStyle::visualRect(layoutDirection(), rect(),
                                  QRect(index % columns_ * step, index / columns_ * step, tile_, tile_));
    }

    int indexAt(QPoint point) const
    {
        if (!rect().contains(point))
            return -1;
        const int x = isRightToLeft() ? width() - 1 - point.x() : point.x();
        const int step = tile_ + 1;
        const int index = point.y() / step * columns_ + x / step;
        return x / step < columns_ && index < matches_.size() && cell(index).contains(point) ? index : -1;
    }

    void stopAnimations()
    {
        if (layer_)
            layer_->stop();
    }

    void syncAnimations()
    {
        if (!isVisible() || !parentWidget() || matches_.isEmpty()) {
            stopAnimations();
            return;
        }
        // The scroll area's viewport is the grid's direct parent. Include
        // partial rows but never start a decoder for a fully clipped cell.
        const QRect visible = rect().intersected(parentWidget()->rect().translated(-pos()));
        QHash<PsiIcon *, QRect> animated;
        if (!visible.isEmpty()) {
            const int first = visible.top() / (tile_ + 1) * columns_;
            const int end = qMin(int(matches_.size()), (visible.bottom() / (tile_ + 1) + 1) * columns_);
            for (int i = first; i < end; ++i) {
                auto *icon = itemAt(i).icon;
                if (icon && icon->isAnimated() && visible.intersects(cell(i)))
                    animated.insert(icon, cell(i));
            }
        }
        if (!layer_ && !animated.isEmpty())
            layer_ = new AnimationLayer(this);
        if (layer_) {
            layer_->sync(animated);
            layer_->highlight(active_ < 0 ? QRect() : cell(active_));
        }
    }

    void highlight(int index)
    {
        if (index == active_)
            return;
        if (active_ >= 0)
            update(cell(active_));
        active_ = index;
        if (layer_)
            layer_->highlight(index < 0 ? QRect() : cell(index));
        if (index >= 0) {
            emit highlighted();
            update(cell(index));
        }
    }

    void paintEvent(QPaintEvent *event) override
    {
        QPainter painter(this);
        painter.setFont(emojiFont_);
        QStyleOptionMenuItem option;
        option.initFrom(this);
        style()->drawControl(QStyle::CE_MenuEmptyArea, &option, &painter, this);
        if (matches_.isEmpty() && !recent_) {
            painter.setFont(font());
            painter.drawText(rect(), Qt::AlignCenter, tr("No icons available"));
            return;
        }
        const int first = event->rect().top() / (tile_ + 1) * columns_;
        const int end = qMin(int(matches_.size()), (event->rect().bottom() / (tile_ + 1) + 1) * columns_);
        for (int i = first; i < end; ++i) {
            const auto target = cell(i);
            if (!event->region().intersects(target))
                continue;
            if (i == active_) {
                option.rect = target;
                option.state |= QStyle::State_Selected | QStyle::State_Enabled;
                style()->drawControl(QStyle::CE_MenuItem, &option, &painter, this);
            }
            const auto &item = itemAt(i);
            if (item.icon) {
                // Animated duplicates in recents, the grid or a chat share
                // a source. This static surface always paints its poster.
                const auto pix = item.icon->isAnimated() ? item.icon->impix().pixmap()
                    : item.icon->pixmap(QSize(tile_ - 4, tile_ - 4));
                drawIconFrame(painter, target, pix);
            } else {
                painter.drawText(target, Qt::AlignCenter, item.emoji->code);
            }
        }
    }

    bool event(QEvent *event) override
    {
        if (event->type() != QEvent::ToolTip)
            return QWidget::event(event);
        auto *help = static_cast<QHelpEvent *>(event);
        const int index = indexAt(help->pos());
        if (index < 0) {
            QToolTip::hideText();
            return true;
        }
        const auto &item = itemAt(index);
        QStringList labels;
        if (item.icon) {
            for (const auto &alias : item.icon->text())
                labels << alias.text;
        } else {
            labels << item.emoji->name;
        }
        QToolTip::showText(help->globalPos(), labels.join(QStringLiteral(", ")).toHtmlEscaped(), this, cell(index));
        return true;
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object == parentWidget() && event->type() == QEvent::Resize)
            syncAnimations();
        return QWidget::eventFilter(object, event);
    }

    void showEvent(QShowEvent *event) override
    {
        QWidget::showEvent(event);
        parentWidget()->installEventFilter(this);
        syncAnimations();
    }

    void hideEvent(QHideEvent *event) override
    {
        if (parentWidget())
            parentWidget()->removeEventFilter(this);
        stopAnimations();
        clearHover();
        QWidget::hideEvent(event);
    }

    void moveEvent(QMoveEvent *event) override
    {
        QWidget::moveEvent(event);
        syncAnimations();
    }

    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        syncAnimations();
    }

    void mouseMoveEvent(QMouseEvent *event) override { highlight(indexAt(event->pos())); }
    void leaveEvent(QEvent *) override { highlight(-1); }
    void keyPressEvent(QKeyEvent *event) override
    {
        if (!navigate(event->key()))
            QWidget::keyPressEvent(event);
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        pressed_ = event->button() == Qt::LeftButton ? indexAt(event->pos()) : -1;
        highlight(pressed_);
    }
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        const int index = std::exchange(pressed_, -1);
        if (index >= 0 && event->button() == Qt::LeftButton && index == indexAt(event->pos()))
            emit selected(itemAt(index));
    }
};

void IconSelect::closeMenu()
{
    // this way all parent menus (if any) would be closed too
    QMouseEvent me(QEvent::MouseButtonPress, menu->pos() - QPoint(5, 5), QCursor::pos(), Qt::LeftButton, Qt::LeftButton,
                   Qt::NoModifier);
    menu->mousePressEvent(&me);

    // just in case
    menu->close();
}

QSizeF IconSelect::computeIconSize() const
{
    QSizeF iconSize(0, 0);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    const auto fontSz = qApp->fontMetrics().height();
#else
    const auto fontSz = QFontMetrics(qApp->font()).height();
#endif
    int  maxPrefTileHeight = fontSz * 3;
    auto maxPrefSize       = QSize(maxPrefTileHeight, maxPrefTileHeight);

    auto scaledIconSize = [&maxPrefSize](auto icon) {
        auto pixSize = icon->size(maxPrefSize);
        if (pixSize.width() > maxPrefSize.width() || pixSize.height() > maxPrefSize.height()) {
            pixSize.scale(maxPrefSize, Qt::KeepAspectRatio);
        }
        return pixSize;
    };

    if (is.count() > 0) {
        for (auto const icon : is) {
            iconSize += scaledIconSize(icon);
        }
        iconSize /= is.count();
    }
    if (iconSize.isEmpty())
        iconSize = { fontSz * 2.0, fontSz * 2.0 };
    return iconSize;
}

QList<PsiIcon *> IconSelect::sortEmojis() const
{
    QList<PsiIcon *> ret;
    QList<PsiIcon *> notEmoji;
    ret.reserve(is.count());
    QHash<QString, PsiIcon *> cp2icon; // codepoint to icon map

    auto &er = EmojiRegistry::instance();

    for (const auto &icon : is) {
        bool found = false;
        for (const auto &text : icon->text()) {
            if (er.isEmoji(text.text)) {
                cp2icon.insert(text.text, icon);
                found = true;
                break;
            }
        }
        if (!found)
            notEmoji.append(icon);
    }

    for (auto const &group : EmojiRegistry::instance().groups) {
        for (auto const &subgroup : group.subGroups) {
            for (auto const &emoji : subgroup.emojis) {
                auto icon = cp2icon.take(emoji.code);
                if (icon) {
                    ret.append(icon);
                }
            }
        }
    }

    auto unused = cp2icon.values();
    auto unique = QSet<PsiIcon *>(unused.begin(), unused.end());
    ret += notEmoji;
    std::copy(unique.begin(), unique.end(), std::back_inserter(ret));
    return ret;
}

//----------------------------------------------------------------------------
// IconSelectPopup
//----------------------------------------------------------------------------

class IconSelectPopup::Private : public QObject {
    Q_OBJECT

public:
    Private(IconSelectPopup *parent) : QObject(parent), parent_(parent) { }

    IconSelectPopup *parent_;

    IconSelect    *recentSel_    = nullptr;
    QWidgetAction *recentAction_ = nullptr;

    IconSelect    *emotsSel_        = nullptr;
    QWidgetAction *emotsAction_     = nullptr;
    QScrollArea   *emotsScrollArea_ = nullptr;

    ActionLineEdit *findBar_    = nullptr;
    QAction        *findAct_    = nullptr;
    QWidgetAction  *findAction_ = nullptr;
    PsiEmoji::ReactionUsageModel ranking { 16 };
    QHash<QString, PsiIcon *> iconsByText;
    QPointer<QObject> reactionContext;
    std::function<void(const QString &)> reactionSelected;

    void updateRanked()
    {
        List list;
        const auto &registry = EmojiRegistry::instance();
        for (const auto &name : ranking.topNames()) {
            if (reactionSelected && !registry.isEmoji(name))
                continue;
            if (auto *icon = iconsByText.value(name)) {
                list.push_back(Item { icon, nullptr });
                continue;
            }
            auto it = std::find_if(registry.begin(), registry.end(),
                                   [&name](const auto &emoji) { return emoji.code == name; });
            if (it != registry.end())
                list.push_back(Item { nullptr, &*it });
        }
        recentSel_->setIcons(list, *emotsSel_);
        recentAction_->setVisible(!list.empty());
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object == findBar_ && event->type() == QEvent::KeyPress) {
            const auto key = static_cast<QKeyEvent *>(event)->key();
            if (key == Qt::Key_Down || key == Qt::Key_Up || key == Qt::Key_Return || key == Qt::Key_Enter
                || (findBar_->text().isEmpty() && (key == Qt::Key_Left || key == Qt::Key_Right)))
                return emotsSel_->navigate(key);
        }
        return QObject::eventFilter(object, event);
    }

    void updatedGeometry()
    {
        const auto screen = parent_->screen()->availableGeometry();
        const int limit = qMin(screen.width(), screen.height()) / 3;
        const auto hint = emotsSel_->sizeHint();
        const int bar = emotsScrollArea_->verticalScrollBar()->sizeHint().width();
        const int frame = emotsScrollArea_->frameWidth() * 2;
        emotsScrollArea_->setFixedSize(hint.width() + bar + frame, qMin(hint.height(), limit) + frame);
    }

    void selected(Item item)
    {
        if (reactionSelected) {
            const QString emoji = item.icon ? reactionText(item.icon) : item.emoji->code;
            if (emoji.isEmpty())
                return;
            auto callback = std::move(reactionSelected);
            const auto context = reactionContext;
            parent_->close();
            if (context)
                callback(emoji);
            return;
        }
        const QString text = item.icon ? item.icon->defaultText() : item.emoji->code;
        parent_->recordUse(rankingText(item));
        emit parent_->emoticonSelected(text, item.icon ? item.icon->name() : QString());
        if (item.icon)
            emit parent_->iconSelected(item.icon);
        emit parent_->textSelected(text);
    }

    void setTitleFilter(const QString &filter)
    {
        emotsSel_->setTitleFilter(filter);
        emotsScrollArea_->verticalScrollBar()->setValue(0);
    }
};

IconSelectPopup::IconSelectPopup(QWidget *parent) : QMenu(parent), d(new Private(this))
{
    d->findAction_ = new QWidgetAction(this);
    d->findBar_    = new ActionLineEdit(this);
    d->findAct_    = new QAction(d->findBar_);
    d->findAct_->setIcon(QIcon(IconsetFactory::iconPixmap(QStringLiteral("psi/search"), QSize(16, 16))));
    d->findBar_->addAction(d->findAct_);
    d->findAction_->setDefaultWidget(d->findBar_);
    d->parent_->addAction(d->findAction_);

    connect(d->findBar_, &QLineEdit::textChanged, d, &Private::setTitleFilter);

    d->recentSel_    = new IconSelect(this, "recentSelect");
    d->recentAction_ = new QWidgetAction(this);
    d->recentAction_->setDefaultWidget(d->recentSel_);
    addAction(d->recentAction_);
    connect(d->recentSel_, &IconSelect::selected, d, &IconSelectPopup::Private::selected);

    d->emotsSel_ = new IconSelect(this, "emotsSelect");
    connect(d->recentSel_, &IconSelect::highlighted, d->emotsSel_, &IconSelect::clearHover);
    connect(d->emotsSel_, &IconSelect::highlighted, d->recentSel_, &IconSelect::clearHover);
    d->emotsSel_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    d->emotsAction_     = new QWidgetAction(this);
    d->emotsScrollArea_ = new QScrollArea(this);
    d->emotsScrollArea_->setWidget(d->emotsSel_);
    d->emotsScrollArea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    d->emotsScrollArea_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    d->emotsScrollArea_->setWidgetResizable(true);
    d->emotsScrollArea_->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    connect(d->emotsSel_, &IconSelect::updatedGeometry, d, &IconSelectPopup::Private::updatedGeometry);
    connect(d->emotsSel_, &IconSelect::selected, d, &IconSelectPopup::Private::selected);

    d->emotsAction_->setDefaultWidget(d->emotsScrollArea_);
    addAction(d->emotsAction_);
    d->findBar_->installEventFilter(d);
    connect(d->emotsScrollArea_->verticalScrollBar(), &QScrollBar::valueChanged, d->emotsSel_, &IconSelect::clearHover);
    connect(d->emotsSel_, &IconSelect::reveal, this, [this](const QRect &cell) {
        d->emotsScrollArea_->ensureVisible(cell.center().x(), cell.center().y(), 0, cell.height() / 2 + 1);
    });
    connect(this, &QMenu::aboutToShow, this, [this] {
        d->emotsSel_->setReactionOnly(bool(d->reactionSelected));
        d->updateRanked();
    });
}

IconSelectPopup::~IconSelectPopup() { }

void IconSelectPopup::setIconset(const Iconset &i)
{
    d->emotsSel_->setIconset(i);
    d->recentSel_->setIcons({}, *d->emotsSel_);
    d->iconsByText = hashedIconset(d->emotsSel_->iconset());
    if (isVisible())
        d->updateRanked();
}

const Iconset &IconSelectPopup::iconset() const { return d->emotsSel_->iconset(); }

void IconSelectPopup::setEmojiSortingEnabled(bool enabled) { d->emotsSel_->setEmojiSortingEnabled(enabled); }

void IconSelectPopup::restoreRanking(const QByteArray &data, const QStringList &legacyRecent)
{
    d->ranking.restore(PsiEmoji::deserializeReactionUsage(data));
    if (!d->ranking.size()) {
        // Old MRU was newest first. Replay oldest first to preserve its order.
        for (auto it = legacyRecent.crbegin(); it != legacyRecent.crend(); ++it) {
            const auto emoji = reactionText(d->iconsByText.value(*it));
            d->ranking.recordUse(emoji.isEmpty() ? *it : emoji);
        }
        d->ranking.seedIfEmpty(PsiEmoji::defaultReactionSeedNames());
    }
    if (isVisible())
        d->updateRanked();
}

QByteArray IconSelectPopup::rankingData() const
{
    return PsiEmoji::serializeReactionUsage(d->ranking.ranking());
}

QStringList IconSelectPopup::rankedReactions(int limit) const
{
    QStringList result;
    if (limit == 0)
        return result;
    for (const auto &name : d->ranking.topNames()) {
        if (EmojiRegistry::instance().isEmoji(name)) {
            result.append(name);
            if (limit > 0 && result.size() >= limit)
                break;
        }
    }
    return result;
}

QPixmap IconSelectPopup::reactionPixmap(const QString &emoji, const QSize &size) const
{
    if (auto *icon = d->iconsByText.value(emoji))
        return icon->pixmap(size);
    return {};
}

void IconSelectPopup::recordUse(const QString &text)
{
    if (text.trimmed().isEmpty())
        return;
    d->ranking.recordUse(text);
    emit rankingChanged();
}

void IconSelectPopup::popupForKeyboard(QTextEdit *editor)
{
    if (isVisible())
        close();
    d->findBar_->clear();
    popup(editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()));
    d->emotsSel_->navigate(Qt::Key_Home);
}

void IconSelectPopup::popupForReaction(const QPoint &where, QObject *context,
                                       std::function<void(const QString &)> selected)
{
    if (isVisible())
        close();
    d->reactionContext = context;
    d->reactionSelected = std::move(selected);
    popup(where);
}

void IconSelectPopup::hideEvent(QHideEvent *event)
{
    d->recentSel_->clearHover();
    d->emotsSel_->clearHover();
    d->reactionSelected = {};
    d->reactionContext.clear();
    QMenu::hideEvent(event);
}

/**
    It's used by child widget to close the menu by simulating a
    click slightly outside of menu. This seems to be the best way
    to achieve this.
*/
void IconSelectPopup::mousePressEvent(QMouseEvent *e) { QMenu::mousePressEvent(e); }

void IconSelectPopup::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    d->findBar_->setFocus();
}

#include "iconselect.moc"
