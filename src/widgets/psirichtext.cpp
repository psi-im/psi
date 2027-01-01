/*
 * psirichtext.h - helper functions to handle Icons in QTextDocuments
 * Copyright (C) 2006  Michail Pishchagin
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

#include "psirichtext.h"
#include "EmojiSupport.h"
#include "common.h"
#include <optional>

#include <QAbstractTextDocumentLayout> // for QTextObjectInterface
#include <QApplication>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QFont>
#include <QFontInfo>
#include <QList>
#include <QPainter>
#include <QQueue>
#include <QPointer>
#include <QScrollBar>
#include <QRegularExpression>
#include <QTextBoundaryFinder>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocumentFragment>
#include <QTextEdit>
#include <QTextFragment>
#include <QTextFrame>
#include <QUrl>
#include <QVariant>

#ifndef WIDGET_PLUGIN
#include "iconset.h"
#include "textutil.h"
#else
class Iconset;
class PsiIcon;
#endif

static const int   IconFormatType   = QTextFormat::UserObject;
static const int   MarkerFormatType = QTextFormat::UserObject + 1;
static QStringList allowedImageDirs;

struct HtmlSize {
    enum Unit { Em, Pt, Px };

    float size;
    Unit  unit;
};
Q_DECLARE_METATYPE(HtmlSize)

namespace {
std::optional<HtmlSize> parseSize(QStringView view)
{
    HtmlSize hsize { 0.0f, HtmlSize::Px };
    bool     ok = true;
    if (view.endsWith(QLatin1String("em"))) {
        view.chop(2);
        hsize.size = view.toFloat(&ok);
        hsize.unit = HtmlSize::Em;
    } else if (view.endsWith(QLatin1String("pt"))) {
        view.chop(2);
        hsize.size = view.toInt(&ok);
        hsize.unit = HtmlSize::Pt;
    } else {
        if (view.endsWith(QLatin1String("px"))) {
            view.chop(2);
        }
        hsize.size = view.toInt(&ok);
    }
    if (ok) {
        return hsize;
    }
    return {};
}

#ifndef WIDGET_PLUGIN
int htmlSizeToPixels(const HtmlSize &size, const QTextCharFormat &format)
{
    if (size.unit == HtmlSize::Pt) {
        return pointToPixel(size.size);
    }
    if (size.unit == HtmlSize::Em) {
        auto fs = format.fontPointSize() ? format.fontPointSize() : format.font().pointSize();
        return int(size.size * pointToPixel(fs) + 0.5);
    }
    return size.size;
}
#endif

}

//----------------------------------------------------------------------------
// TextIconFormat
//----------------------------------------------------------------------------

class TextIconFormat : public QTextCharFormat {
public:
    TextIconFormat(const QString &iconName, const QString &text, std::optional<HtmlSize> width = {},
                   std::optional<HtmlSize> height = {}, std::optional<HtmlSize> minWidth = {},
                   std::optional<HtmlSize> minHeight = {}, std::optional<HtmlSize> maxWidth = {},
                   std::optional<HtmlSize> maxHeight = {}, std::optional<VerticalAlignment> valign = {},
                   std::optional<HtmlSize> fontSize = {});

    enum Property {
        IconName      = QTextFormat::UserProperty + 1,
        IconText      = QTextFormat::UserProperty + 2,
        IconWidth     = QTextFormat::UserProperty + 3,
        IconHeight    = QTextFormat::UserProperty + 4,
        IconMinWidth  = QTextFormat::UserProperty + 5,
        IconMinHeight = QTextFormat::UserProperty + 6,
        IconMaxWidth  = QTextFormat::UserProperty + 7,
        IconMaxHeight = QTextFormat::UserProperty + 8,
        IconFontSize  = QTextFormat::UserProperty + 9,
        Smiley        = QTextFormat::UserProperty + 10,
        MessageHeight = QTextFormat::UserProperty + 11,
        InlineSymbol  = QTextFormat::UserProperty + 12
    };
};

TextIconFormat::TextIconFormat(const QString &iconName, const QString &text, std::optional<HtmlSize> width,
                               std::optional<HtmlSize> height, std::optional<HtmlSize> minWidth,
                               std::optional<HtmlSize> minHeight, std::optional<HtmlSize> maxWidth,
                               std::optional<HtmlSize>                           maxHeight,
                               std::optional<QTextCharFormat::VerticalAlignment> valign,
                               std::optional<HtmlSize>                           fontSize) : QTextCharFormat()
{
    Q_UNUSED(text);

    setObjectType(IconFormatType);
    QTextFormat::setProperty(IconName, iconName);
    QTextFormat::setProperty(IconText, text);
    if (width) {
        QTextFormat::setProperty(IconWidth, QVariant::fromValue<HtmlSize>(*width));
    }
    if (height) {
        QTextFormat::setProperty(IconHeight, QVariant::fromValue<HtmlSize>(*height));
    }
    if (minWidth) {
        QTextFormat::setProperty(IconMinWidth, QVariant::fromValue<HtmlSize>(*minWidth));
    }
    if (minHeight) {
        QTextFormat::setProperty(IconMinHeight, QVariant::fromValue<HtmlSize>(*minHeight));
    }
    if (maxWidth) {
        QTextFormat::setProperty(IconMaxWidth, QVariant::fromValue<HtmlSize>(*maxWidth));
    }
    if (maxHeight) {
        QTextFormat::setProperty(IconMaxHeight, QVariant::fromValue<HtmlSize>(*maxHeight));
    }
    if (valign) {
        setVerticalAlignment(*valign);
    }
    if (fontSize) {
        QTextFormat::setProperty(IconFontSize, QVariant::fromValue<HtmlSize>(*fontSize));
    }
}

//----------------------------------------------------------------------------
// IconTextObjectInterface
//----------------------------------------------------------------------------

#ifndef WIDGET_PLUGIN

class TextIconHandler : public QObject, public QTextObjectInterface {
    Q_OBJECT
    Q_INTERFACES(QTextObjectInterface)
public:
    explicit TextIconHandler(QObject *parent, QTextEdit *view = nullptr) : QObject(parent), view_(view) { }
    ~TextIconHandler() override { clear(); }

    virtual QSizeF intrinsicSize(QTextDocument *doc, int posInDocument, const QTextFormat &format);
    virtual void   drawObject(QPainter *painter, const QRectF &rect, QTextDocument *doc, int posInDocument,
                              const QTextFormat &format);

private:
    struct Playback {
        QPointer<PsiIcon> icon;
        QMetaObject::Connection changed;
        QRegion cells;

        void release()
        {
            QObject::disconnect(changed);
            if (icon)
                icon->stop();
        }
    };
    QTextEdit *view_;
    QHash<QString, Playback> playing_;
    bool watching_ = false;

    void clear()
    {
        for (auto &entry : playing_)
            entry.release();
        playing_.clear();
    }

    // Positions are in viewport coordinates. Let the next paint repopulate them
    // without restarting the animation on every keystroke or scroll.
    void invalidate()
    {
        if (playing_.isEmpty())
            return;
        for (auto &entry : playing_)
            entry.cells = QRegion();
        view_->viewport()->update();
    }

    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Hide)
            clear();
        else if (event->type() == QEvent::Resize)
            invalidate();
        return false;
    }

    QPixmap frame(const QString &name, const QRect &cell)
    {
        auto *viewport = view_->viewport();
        const auto *asset = IconsetFactory::iconPtr(name);
        if (!asset || !asset->isAnimated() || !viewport->visibleRegion().intersects(cell))
            return {};
        if (!watching_) {
            watching_ = true;
            viewport->installEventFilter(this);
            connect(view_->document(), &QTextDocument::contentsChanged, this, &TextIconHandler::invalidate);
            for (auto *bar : { view_->horizontalScrollBar(), view_->verticalScrollBar() })
                connect(bar, &QScrollBar::valueChanged, this, &TextIconHandler::invalidate);
        }
        auto &entry = playing_[name];
        if (entry.icon != asset) {
            entry.release();
            // Iconset owns mutable PsiIcons. Share its reference-counted playback
            // with other views and the picker without copying the decoder.
            entry.icon = const_cast<PsiIcon *>(asset);
            entry.changed = connect(asset, &PsiIcon::pixmapChanged, this, [this, name] {
                auto it = playing_.find(name);
                if (it == playing_.end())
                    return;
                auto *viewport = view_->viewport();
                const auto dirty = it->cells & viewport->visibleRegion();
                if (dirty.isEmpty()) {
                    auto inactive = playing_.take(name);
                    inactive.release();
                } else {
                    viewport->update(dirty);
                }
            });
            entry.icon->activated(false);
        }
        entry.cells += cell;
        return asset->frameImpix().pixmap();
    }

    QFont adjustFontSize(const QTextCharFormat charFormat)
    {
        auto propHeight    = charFormat.property(TextIconFormat::IconHeight);
        auto propMinHeight = charFormat.property(TextIconFormat::IconMinHeight);
        auto propMaxHeight = charFormat.property(TextIconFormat::IconMaxHeight);
        auto propFontSize  = charFormat.property(TextIconFormat::IconFontSize);

        std::optional<int> height;
        std::optional<int> minHeight;
        std::optional<int> maxHeight;

        if (propMinHeight.isValid()) {
            minHeight = htmlSizeToPixels(propMinHeight.value<HtmlSize>(), charFormat);
        }
        if (propMaxHeight.isValid()) {
            maxHeight = htmlSizeToPixels(propMaxHeight.value<HtmlSize>(), charFormat);
        }
        if (propHeight.isValid()) { // we want to scale ignoring aspect ratio
            int limitMin = minHeight ? *minHeight : 8;
            int limitMax = maxHeight ? *maxHeight : 1080;
            height       = htmlSizeToPixels(propHeight.value<HtmlSize>(), charFormat);
            height       = qMax(qMin(limitMax, *height), limitMin);
        }

        auto font = charFormat.font();
        int  ps   = font.pixelSize();
        if (ps == -1) {
            ps = pointToPixel(font.pointSizeF());
        }
        if (propFontSize.isValid()) {
            auto fontSize = propFontSize.value<HtmlSize>();
            if (fontSize.unit == HtmlSize::Em) {
                ps *= fontSize.size;
            } else if (fontSize.unit == HtmlSize::Px) {
                ps = fontSize.size;
            } else if (fontSize.unit == HtmlSize::Pt) {
                ps = pointToPixel(fontSize.size);
            }
        }
        if (height) {
            ps = *height;
        } else if (minHeight && maxHeight) {
            ps = (*minHeight + *maxHeight) / 2;
        } else if (minHeight && ps < *minHeight) {
            ps = *minHeight;
        } else if (maxHeight && ps > *maxHeight) {
            ps = *maxHeight;
        }
        font.setPixelSize(ps);
        return font;
    }
};


QSizeF TextIconHandler::intrinsicSize(QTextDocument *doc, int posInDocument, const QTextFormat &format)
{
    Q_UNUSED(posInDocument)
    QSizeF                ret;
    const QTextCharFormat charFormat = format.toCharFormat();

    auto           iconName  = charFormat.stringProperty(TextIconFormat::IconName);
    auto           iconText  = charFormat.stringProperty(TextIconFormat::IconText);
    const PsiIcon *icon      = nullptr;
    bool           doScaling = true;
    if (!iconName.isEmpty()) {
        icon = IconsetFactory::iconPtr(iconName);
        if (!icon) {
            if (format.boolProperty(TextIconFormat::Smiley))
                return QFontMetricsF(charFormat.font()).boundingRect(iconText).size();
            return {};
        }
        ret       = icon->size();
        doScaling = icon->isScalable();
    } else if (!iconText.isEmpty()) {
        auto font = adjustFontSize(charFormat);
        return QFontMetricsF(font).tightBoundingRect(iconText).size() * 1.16; // 1.16 - magic for Windows
    }
    if (ret.isEmpty()) {
        // something went wrong with this icon
        return ret;
    }

    const int messageHeight = charFormat.intProperty(TextIconFormat::MessageHeight);
    if (icon && messageHeight > 0) {
        // The source is in physical pixels, the layout in logical pixels.
        // Measurement clones share the handler with the displayed document.
        const auto *device = view_ ? view_->viewport() : doc->documentLayout()->paintDevice();
        const qreal dpr = device ? device->devicePixelRatioF() : 1.0;
        const qreal scale = messageHeight / ret.height();
        return ret * (icon->isVector() ? scale : qMin(scale, 1 / dpr));
    }

    // Match chat emoji without stretching non-square artwork or enlarging bitmaps.
    if (icon && format.boolProperty(TextIconFormat::InlineSymbol)) {
        const auto font = charFormat.font().resolve(doc->defaultFont());
        const int  side = qRound(QFontInfo(font).pixelSize() * EmojiSupport::InlineScale);
        if (icon->isVector() || ret.width() > side || ret.height() > side)
            ret.scale(QSizeF(side, side), Qt::KeepAspectRatio);
        return ret;
    }

    auto propWidth     = charFormat.property(TextIconFormat::IconWidth);
    auto propHeight    = charFormat.property(TextIconFormat::IconHeight);
    auto propMinWidth  = charFormat.property(TextIconFormat::IconMinWidth);
    auto propMinHeight = charFormat.property(TextIconFormat::IconMinHeight);
    auto propMaxWidth  = charFormat.property(TextIconFormat::IconMaxWidth);
    auto propMaxHeight = charFormat.property(TextIconFormat::IconMaxHeight);

    std::optional<int> width;
    std::optional<int> height;
    std::optional<int> minWidth;
    std::optional<int> minHeight;
    std::optional<int> maxWidth;
    std::optional<int> maxHeight;
    QSize              maxSize { 20000, 20000 }; // should be enough fow a few decades

    if (propMinWidth.isValid()) {
        minWidth = htmlSizeToPixels(propMinWidth.value<HtmlSize>(), charFormat);
    }
    if (propMinHeight.isValid()) {
        minHeight = htmlSizeToPixels(propMinHeight.value<HtmlSize>(), charFormat);
    }
    if (propMaxWidth.isValid()) {
        maxSize.setWidth(htmlSizeToPixels(propMaxWidth.value<HtmlSize>(), charFormat));
        maxWidth = maxSize.width();
    }
    if (propMaxHeight.isValid()) {
        maxSize.setHeight(htmlSizeToPixels(propMaxHeight.value<HtmlSize>(), charFormat));
        maxHeight = maxSize.height();
    }
    if (propWidth.isValid()) {
        int limitMin = minWidth ? *minWidth : 8;
        width        = qMax(qMin(maxSize.width(), htmlSizeToPixels(propWidth.value<HtmlSize>(), charFormat)), limitMin);
    }
    if (propHeight.isValid()) { // we want to scale ignoring aspect ratio
        int limitMin = minHeight ? *minHeight : 8;
        height = qMax(qMin(maxSize.height(), htmlSizeToPixels(propHeight.value<HtmlSize>(), charFormat)), limitMin);
    }

    if (width || height) {
        QSize scaledTo;
        if (width) {
            if (height) {
                scaledTo = { *width, *height };
            } else {
                scaledTo = { *width, maxSize.height() };
            }
        } else { // scaling by height by not by width
            scaledTo = { maxSize.width(), *height };
        }
        ret.scale(scaledTo, Qt::KeepAspectRatio);
        doScaling = false;
    } else if (!doScaling) {
        // check where scaling is required even for non-scalable
        doScaling = (ret.width() > maxSize.width() || ret.height() > maxSize.height())
            || (minWidth && ret.width() < *minWidth) || (minHeight && ret.height() < *minHeight);
    }

    if (doScaling) {
        QSizeF desiredSize { 0, 0 };
        if (minWidth) {
            if (maxWidth) {
                desiredSize.setWidth((*minWidth + *maxWidth) / 2.0);
            } else {
                desiredSize.setWidth(qMax(qreal(*minWidth), ret.width()));
            }
        } else if (maxWidth) {
            desiredSize.setWidth(qMin(qreal(*maxWidth), ret.width()));
        }
        if (minHeight) {
            if (maxHeight) {
                desiredSize.setHeight((*minHeight + *maxHeight) / 2.0);
            } else {
                desiredSize.setHeight(qMax(qreal(*minHeight), ret.height()));
            }
        } else if (maxHeight) {
            desiredSize.setHeight(qMin(qreal(*maxHeight), ret.height()));
        }
        if (desiredSize.width() && !desiredSize.height()) {
            desiredSize.setHeight(desiredSize.width() / ret.width() * ret.height());
        }
        if (!desiredSize.width() && desiredSize.height()) {
            desiredSize.setWidth(desiredSize.height() / ret.height() * ret.width());
        }
        if (!desiredSize.isEmpty()) {
            ret = desiredSize;
        }
    }
    // qDebug() << ret;
    return ret;
}

void TextIconHandler::drawObject(QPainter *painter, const QRectF &rect, QTextDocument *doc, int posInDocument,
                                 const QTextFormat &format)
{
    Q_UNUSED(posInDocument);

    const QTextCharFormat charFormat = format.toCharFormat();
    auto const            iconName   = charFormat.stringProperty(TextIconFormat::IconName);
    auto const            iconText   = charFormat.stringProperty(TextIconFormat::IconText);

    if (rect.isNull()) {
        qWarning("Null rect for drawing icon %s: %s", qPrintable(iconName), qPrintable(iconText));
        return;
    }

    // qDebug() << "render icon " << iconText << iconName << " in " << rect;
    if (iconName.isEmpty()) {
        auto font = adjustFontSize(charFormat);
        font.setPixelSize(font.pixelSize());
        painter->setFont(font);
        painter->drawText(rect, Qt::AlignCenter, iconText);
    } else {
        QPixmap pixmap;
        const bool smiley = format.boolProperty(TextIconFormat::Smiley);
        if (smiley && view_ && doc == view_->document())
            pixmap = frame(iconName, painter->worldTransform().mapRect(rect).toAlignedRect());
        if (pixmap.isNull()) {
            // Render SVGs at the backing store resolution. Keep raster frames
            // at source resolution until the painter does the final downscale.
            const auto *icon = IconsetFactory::iconPtr(iconName);
            if (icon && (icon->isVector() || format.hasProperty(TextIconFormat::MessageHeight))) {
                const auto pixels = (rect.size() * painter->device()->devicePixelRatioF()).toSize();
                pixmap = IconsetFactory::iconPixmap(iconName, icon->isVector() ? pixels : QSize());
            }
        }
        if (!pixmap.isNull()) {
            painter->save();
            painter->setRenderHint(QPainter::SmoothPixmapTransform);
            painter->drawPixmap(rect, pixmap, pixmap.rect());
            painter->restore();
            return;
        }
        pixmap = IconsetFactory::iconPixmap(iconName, rect.size().toSize());
        if (pixmap.isNull() && smiley) {
            painter->drawText(rect, Qt::AlignCenter, iconText);
            return;
        }
        auto alignedSize = rect.size().toSize();
        if (alignedSize != pixmap.size()) {
            pixmap = pixmap.scaled(alignedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        // qDebug() << "render icon " << iconName << " size " << pixmap.size() << " in " << rect;
        painter->drawPixmap(rect, pixmap, pixmap.rect());
    }
}
#endif // WIDGET_PLUGIN

//----------------------------------------------------------------------------
// TextMarkerFormat
//----------------------------------------------------------------------------

class TextMarkerFormat : public QTextCharFormat {
public:
    TextMarkerFormat(const QString &id);

    enum Property { MarkerId = QTextFormat::UserProperty + 3 };
};

TextMarkerFormat::TextMarkerFormat(const QString &id) : QTextCharFormat()
{
    setObjectType(MarkerFormatType);
    QTextFormat::setProperty(MarkerId, id);
}

//----------------------------------------------------------------------------
// PsiRichText
//----------------------------------------------------------------------------

/**
 * You need to call this function on your QTextDocument to make it
 * capable of displaying inline Icons. Uninstaller ships separately.
 */
void PsiRichText::install(QTextDocument *doc)
{
    Q_ASSERT(doc);
#ifndef WIDGET_PLUGIN
    static TextIconHandler *handler = nullptr;
    if (!handler) {
        handler = new TextIconHandler(qApp);
    }

    doc->documentLayout()->registerHandler(IconFormatType, handler);
#endif
}

void PsiRichText::installAnimatedIcons(QTextEdit *view)
{
#ifndef WIDGET_PLUGIN
    auto *handler = new TextIconHandler(view->viewport(), view);
    view->document()->documentLayout()->registerHandler(IconFormatType, handler);
#else
    install(view->document());
#endif
}

bool PsiRichText::isMonospace(const QTextCharFormat &style)
{
    const QFont formatted = style.font();
    const QString family = formatted.family();
    return style.fontFixedPitch() || formatted.styleHint() == QFont::Monospace
        || family.contains(QLatin1String("mono"), Qt::CaseInsensitive)
        || family.contains(QLatin1String("courier"), Qt::CaseInsensitive)
        || family.contains(QLatin1String("consolas"), Qt::CaseInsensitive);
}

void PsiRichText::decorateInlineCode(QTextDocument *doc, const QColor &base, const QColor &text)
{
    if (!doc)
        return;
    // A faint neutral backing gives inline monospace spans a boundary without
    // replacing the conversation's text color with a bright code-theme color.
    const QColor fill((base.red() * 91 + text.red() * 9) / 100,
                      (base.green() * 91 + text.green() * 9) / 100,
                      (base.blue() * 91 + text.blue() * 9) / 100);
    QList<QPair<int, int>> ranges;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next())
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid() || !isMonospace(fragment.charFormat()))
                continue;
            // XEP-0393 code directives stay in the rendered rich text. The
            // single/double backtick pairs distinguish inline code from triple
            // fenced code and arbitrary fixed-width text.
            const QString value = fragment.text();
            const int firstTick = value.indexOf(QChar(0x60));
            if (firstTick < 0 || value.indexOf(QChar(0x60), firstTick + 1) < 0
                || value.contains(QString(3, QChar(0x60))))
                continue;
            ranges.append({ fragment.position(), fragment.length() });
        }
    if (ranges.isEmpty())
        return;
    QTextCursor cursor(doc);
    QTextCharFormat format;
    format.setBackground(fill);
    cursor.beginEditBlock();
    for (const auto &range : ranges) {
        cursor.setPosition(range.first);
        cursor.setPosition(range.first + range.second, QTextCursor::KeepAnchor);
        cursor.mergeCharFormat(format);
    }
    cursor.endEditBlock();
}

bool PsiRichText::isSmiley(const QTextCharFormat &format)
{
    return (format.objectType() == QTextFormat::NoObject || format.objectType() == IconFormatType)
        && format.boolProperty(TextIconFormat::Smiley);
}

qreal PsiRichText::messageEmojiScale(const QTextDocument *doc)
{
    int count = 0;
    for (auto block = doc->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const auto format = fragment.charFormat();
            if (!isSmiley(format)) {
                if (format.objectType() != QTextFormat::NoObject || !fragment.text().trimmed().isEmpty())
                    return EmojiSupport::InlineScale;
            } else if (count < 2) {
                // A single run can contain adjacent emoji. Only the first two
                // graphemes matter, but later text can still make it inline.
                const auto text = fragment.text();
                QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
                while (count < 2 && finder.toNextBoundary() > 0)
                    ++count;
            }
        }
    }
    return count == 1 ? 3.0 : count >= 2 ? 2.0 : EmojiSupport::InlineScale;
}

void PsiRichText::applyBaseFont(QTextDocument *doc, const QFont &font, qreal emojiScale)
{
    doc->setDefaultFont(font);
    // A full-document family override destroys explicit monospace styling
    // from XEP-0393 code spans/fences. Update size for every fragment, but
    // preserve the family on code and other explicitly fixed-pitch fragments.
    QTextCharFormat sizeFormat;
    if (font.pointSizeF() > 0)
        sizeFormat.setFontPointSize(font.pointSizeF());
    else
        sizeFormat.setProperty(QTextFormat::FontPixelSize, font.pixelSize());

    QList<QPair<int, int>> regularText, unicodeEmoji, graphicEmoji;
    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid())
                continue;
            const auto style = fragment.charFormat();
            if (isSmiley(style)) {
                auto &ranges = style.objectType() == IconFormatType ? graphicEmoji : unicodeEmoji;
                ranges.append({ fragment.position(), fragment.length() });
            } else if (!isMonospace(style))
                regularText.append({ fragment.position(), fragment.length() });
        }
    }
    if (emojiScale <= 0 && (!unicodeEmoji.isEmpty() || !graphicEmoji.isEmpty()))
        emojiScale = messageEmojiScale(doc);
    QTextCursor cursor(doc);
    cursor.beginEditBlock();
    cursor.select(QTextCursor::Document);
    cursor.mergeCharFormat(sizeFormat);
    QTextCharFormat familyFormat;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    familyFormat.setFontFamilies({ font.family() });
#else
    familyFormat.setFontFamily(font.family());
#endif
    for (const auto &[start, length] : std::as_const(regularText)) {
        cursor.setPosition(start);
        cursor.setPosition(start + length, QTextCursor::KeepAnchor);
        cursor.mergeCharFormat(familyFormat);
    }
    // ChatMessageText reapplies the base font after parsing and on font changes.
    if (!unicodeEmoji.isEmpty()) {
        auto emojiFormat = familyFormat;
        emojiFormat.merge(EmojiSupport::editorFormat(font, emojiScale));
        for (const auto &[start, length] : std::as_const(unicodeEmoji)) {
            cursor.setPosition(start);
            cursor.setPosition(start + length, QTextCursor::KeepAnchor);
            cursor.mergeCharFormat(emojiFormat);
        }
    }
    if (!graphicEmoji.isEmpty()) {
        auto iconFormat = familyFormat;
        iconFormat.setProperty(TextIconFormat::MessageHeight, qRound(QFontInfo(font).pixelSize() * emojiScale));
        for (const auto &[start, length] : std::as_const(graphicEmoji)) {
            cursor.setPosition(start);
            cursor.setPosition(start + length, QTextCursor::KeepAnchor);
            cursor.mergeCharFormat(iconFormat);
        }
    }
    cursor.endEditBlock();
}

// Keep existing links readable after palette changes without reparsing messages.
void PsiRichText::recolorLinks(QTextDocument *document, const QColor &color)
{
    QList<QPair<int, int>> ranges;
    for (QTextBlock block = document->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid())
                continue;
            const QTextCharFormat format = fragment.charFormat();
            const QString         href   = format.anchorHref();
            // Background-only palette changes (e.g. row hover) must not edit
            // the document and trigger text reflow for already-colored links.
            if (format.isAnchor() && !href.isEmpty() && !href.startsWith(QLatin1String("addnick://psi/"))
                && format.foreground() != QBrush(color))
                ranges.append({ fragment.position(), fragment.length() });
        }
    }

    QTextCharFormat format;
    format.setForeground(color);
    for (const auto &[position, length] : std::as_const(ranges)) {
        QTextCursor cursor(document);
        cursor.setPosition(position);
        cursor.setPosition(position + length, QTextCursor::KeepAnchor);
        cursor.mergeCharFormat(format);
    }
}

/**
 * Make sure that QTextDocument has correctly layouted its text.
 */
void PsiRichText::ensureTextLayouted(QTextDocument *doc, int documentWidth, Qt::Alignment align,
                                     Qt::LayoutDirection layoutDirection, bool textWordWrap)
{
    // from QLabelPrivate::ensureTextLayouted

    Q_UNUSED(textWordWrap);
    Q_UNUSED(layoutDirection);
    Q_UNUSED(align);
    // bah, QTextDocumentLayout is private :-/
    // QTextDocumentLayout *lout = qobject_cast<QTextDocumentLayout *>(doc->documentLayout());
    // Q_ASSERT(lout);
    //
    // int flags = (textWordWrap ? 0 : Qt::TextSingleLine) | align;
    // flags |= (layoutDirection == Qt::RightToLeft) ? QTextDocumentLayout::RTL : QTextDocumentLayout::LTR;
    // lout->setBlockTextFlags(flags);
    //
    // if (textWordWrap) {
    //     // ensure that we break at words and not just about anywhere
    //     lout->setWordWrapMode(QTextOption::WordWrap);
    // }

    QTextFrameFormat fmt = doc->rootFrame()->frameFormat();
    fmt.setMargin(0);
    doc->rootFrame()->setFrameFormat(fmt);
    doc->setTextWidth(documentWidth);
}

/**
 * Inserts an PsiIcon into document.
 * \param cursor this cursor is used to insert icon
 * \param iconName icon's name, by which it could be found in IconsetFactory
 * \param iconText icon's text, used when copy operation is performed
 */
void PsiRichText::insertIcon(QTextCursor &cursor, const QString &iconName, const QString &iconText)
{
#ifdef WIDGET_PLUGIN
    Q_UNUSED(cursor);
    Q_UNUSED(iconName);
    Q_UNUSED(iconText);
#else
    QTextCharFormat format = cursor.charFormat();

    TextIconFormat icon(iconName, iconText);
    cursor.insertText(QString(QChar::ObjectReplacementCharacter), icon);

    cursor.setCharFormat(format);
#endif
}

typedef QQueue<QTextCharFormat *> TextCharFormatQueue;

/**
 * Adds null format to queue for all ObjectReplacementCharacters that were
 * already in the text. Returns passed \param text to save some code.
 */
static QStringView preserveOriginalObjectReplacementCharacters(const QStringView &text, TextCharFormatQueue *queue)
{
    int objReplChars = 0;
    objReplChars += text.count(QChar::ObjectReplacementCharacter);
    // <img> tags are replaced to ObjectReplacementCharacters
    // internally by Qt functions.
    // But we must be careful if some other character instead of
    // 0x20 is used immediately after tag opening, this could
    // create a hole. ejabberd protects us from it though.
    objReplChars += text.count(QStringLiteral(u"<img "));
    for (int i = objReplChars; i; i--) {
        queue->enqueue(nullptr);
    }

    return text;
}

/**
 * Replaces all <icon> tags with handy ObjectReplacementCharacters, and
 * adds appropriate format to the \param queue. Returns processed
 * \param text.
 */
static QString convertIconsToObjectReplacementCharacters(const QStringView &text, TextCharFormatQueue *queue,
                                                         int insertedAfter, const PsiRichText::ParsersMap &parsers)
{
    QString            result;
    QStringView        work(text);

    int start = -1;
    forever
    {
        start = work.indexOf(QLatin1Char('<'), start + 1);
        if (start == -1)
            break;
        if (work.mid(start + 1, 5) == QLatin1String { "icon " }) {
            // Format: <icon name="" text="">
            static QRegularExpression rxName("([a-z-]+)=\"([^\"]+)\"");

            result += preserveOriginalObjectReplacementCharacters(work.left(start), queue);

            int end = work.indexOf(QLatin1Char { '>' }, start);
            Q_ASSERT(end != -1);

            QStringView fragment = work.mid(start + 6, end - start);

            std::optional<HtmlSize> width;
            std::optional<HtmlSize> height;
            std::optional<HtmlSize> minWidth;
            std::optional<HtmlSize> minHeight;
            std::optional<HtmlSize> maxWidth;
            std::optional<HtmlSize> maxHeight;
            std::optional<HtmlSize> fontSize;
            QString                 iconName;
            QString                 iconText;
            QString                 iconType;

            std::optional<QTextCharFormat::VerticalAlignment> valign;

#if QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
            QRegularExpressionMatchIterator i = rxName.globalMatch(fragment);
#else
            QRegularExpressionMatchIterator i = rxName.globalMatchView(fragment);
#endif
            while (i.hasNext()) {
                auto match = i.next();
                if (match.capturedView(1) == QLatin1String("name")) {
                    iconName = match.captured(2);
                } else if (match.capturedView(1) == QLatin1String("text")) {
                    iconText = match.capturedView(2).contains(QLatin1Char('%'))
                        ? QUrl::fromPercentEncoding(match.capturedView(2).toUtf8())
                        : match.capturedView(2).toString();
                } else if (match.capturedView(1) == QLatin1String("width")) {
                    width = parseSize(match.capturedView(2));
                } else if (match.capturedView(1) == QLatin1String("height")) {
                    height = parseSize(match.capturedView(2));
                } else if (match.capturedView(1) == QLatin1String("min-width")) {
                    minWidth = parseSize(match.capturedView(2));
                } else if (match.capturedView(1) == QLatin1String("min-height")) {
                    minHeight = parseSize(match.capturedView(2));
                } else if (match.capturedView(1) == QLatin1String("max-width")) {
                    maxWidth = parseSize(match.capturedView(2));
                } else if (match.capturedView(1) == QLatin1String("max-height")) {
                    maxHeight = parseSize(match.capturedView(2));
                } else if (match.capturedView(1) == QLatin1String("valign")) {
                    static QHash<QString, QTextCharFormat::VerticalAlignment> vaMap {
                        { { QLatin1String("normal"), QTextCharFormat::AlignNormal },
                          { QLatin1String("superscript"), QTextCharFormat::AlignSuperScript },
                          { QLatin1String("subscript"), QTextCharFormat::AlignSubScript },
                          { QLatin1String("middle"), QTextCharFormat::AlignMiddle },
                          { QLatin1String("bottom"), QTextCharFormat::AlignBottom },
                          { QLatin1String("top"), QTextCharFormat::AlignTop },
                          { QLatin1String("baseline"), QTextCharFormat::AlignBaseline } }
                    };
                    auto it = vaMap.find(match.capturedView(2).toString());
                    if (it != vaMap.end()) {
                        valign = *it;
                    }
                } else if (match.capturedView(1) == QLatin1String("type")) {
                    iconType = match.captured(2);
                } else if (match.capturedView(1) == QLatin1String("font-size")) {
                    fontSize = parseSize(match.capturedView(2));
                }
            }

            if (!iconName.isEmpty() || !iconText.isEmpty()) {
                const bool inlineSymbol = !iconName.isEmpty() && iconType != QLatin1String("smiley")
                    && !width && !height && !minWidth && !minHeight && !maxWidth && !maxHeight;
                if (inlineSymbol && !valign)
                    valign = QTextCharFormat::AlignBottom;
                auto format = new TextIconFormat(iconName, iconText, std::move(width), std::move(height),
                                                 std::move(minWidth), std::move(minHeight), std::move(maxWidth),
                                                 std::move(maxHeight), std::move(valign), std::move(fontSize));
                if (inlineSymbol) {
                    format->setProperty(TextIconFormat::InlineSymbol, true);
                } else if (iconType == QLatin1String("smiley")) {
                    format->setProperty(TextIconFormat::Smiley, true);
                    if (!iconName.isEmpty())
                        format->setToolTip(iconText);
                }
                queue->enqueue(format);
                result += QChar::ObjectReplacementCharacter;
            }

            work  = work.mid(end + 1);
            start = -1;
        } else {
            auto it = parsers.constBegin();
            for (; it != parsers.constEnd(); ++it) {
                if (work.mid(start + 1, it.key().length()) == it.key()) {
                    // if parsers key matches with html element name
                    result += preserveOriginalObjectReplacementCharacters(work.left(start), queue);

                    int end = work.indexOf(QLatin1Char { '>' }, start);
                    Q_ASSERT(end != -1);

                    // take attributes part of the tag
                    auto    fragment = work.mid(start + it.key().length() + 1, end - start - it.key().length() - 1);
                    QString replaceHtml;
                    QTextCharFormat charFormat;

                    std::tie(charFormat, replaceHtml) = it.value()(fragment, insertedAfter);
                    if (replaceHtml.size()) {
                        result += convertIconsToObjectReplacementCharacters(replaceHtml, queue, insertedAfter, parsers);
                    }
                    // A default-constructed QTextCharFormat is valid, but
                    // does not describe an inline object. Text-only parser
                    // results must not append a stray U+FFFC after their HTML.
                    if (charFormat.objectType() != QTextFormat::NoObject) {
                        queue->enqueue(new QTextCharFormat(charFormat));
                        result += QChar::ObjectReplacementCharacter;
                    }

                    work  = work.mid(end + 1);
                    start = -1;

                    break;
                }
            }
        }
    }

    result += preserveOriginalObjectReplacementCharacters(work, queue);
    return result;
}

/**
 * Applies text formats from \param queue to all ObjectReplacementCharacters
 * in \param doc, starting from \param cursor's position.
 */
static void applyFormatToIcons(QTextDocument *doc, TextCharFormatQueue *queue, QTextCursor &cursor)
{
    QTextCursor searchCursor = cursor;
    forever
    {
        searchCursor = doc->find(QString(QChar::ObjectReplacementCharacter), searchCursor);
        if (searchCursor.isNull() || queue->isEmpty()) {
            break;
        }
        QTextCharFormat *format = queue->dequeue();
        if (format) {
            if (format->objectType() == IconFormatType && format->boolProperty(TextIconFormat::Smiley)
                && format->stringProperty(TextIconFormat::IconName).isEmpty()) {
                // Let Qt shape Unicode emoji on the text baseline. An inline
                // object's tight glyph bounds can clip color fonts on Windows.
                const auto emoji = format->stringProperty(TextIconFormat::IconText);
                auto       style = searchCursor.charFormat();
                style.merge(EmojiSupport::editorFormat(style.font()));
                style.setProperty(TextIconFormat::Smiley, true);
                style.setToolTip(EmojiSupport::description(emoji));
                searchCursor.insertText(emoji, style);
            } else {
                searchCursor.setCharFormat(*format);
            }
            delete format;
        }
    }

    // if it's not true, there's a memleak
    Q_ASSERT(queue->isEmpty());

    // clear the selection that's left after successful QTextDocument::find()
    cursor.clearSelection();
}

/**
 * Groups some related function calls together.
 */
static int appendTextHelper(QTextDocument *doc, QString text, QTextCursor &cursor,
                            const PsiRichText::ParsersMap &parsers)
{
    TextCharFormatQueue queue;

    // we need to save this to start searching from
    // here when applying format to icons
    int initialpos = cursor.position();

    // prepare images and remove insecure images
    static QRegularExpression imgRe("<img[^>]+src\\s*=\\s*(\"[^\"]*\"|'[^']*')[^>]*>");
    QString                   replace;
    QRegularExpressionMatch   match;
    for (int pos = 0; (match = imgRe.match(text, pos)).hasMatch();) {
        replace.clear();
        QString imgSrc    = match.captured(1).mid(1, match.captured(1).size() - 2);
        QUrl    imgSrcUrl = QUrl::fromEncoded(imgSrc.toLatin1());
        if (imgSrcUrl.isValid()) {
            if (imgSrcUrl.scheme() == "data") {
                static QRegularExpression dataRe("^[a-zA-Z]+/[a-zA-Z]+;base64,([a-zA-Z0-9/=+%]+)$");
                auto                      dataMatch = dataRe.match(imgSrcUrl.path());
                if (dataMatch.hasMatch()) {
                    const QByteArray ba = QByteArray::fromBase64(dataMatch.captured(1).toLatin1());
                    if (!ba.isNull()) {
                        QImage image;
                        if (image.loadFromData(ba)) {
                            replace = "srcdata" + QCryptographicHash::hash(ba, QCryptographicHash::Sha1).toHex();
                            doc->addResource(QTextDocument::ImageResource, QUrl(replace), image);
                        }
                    }
                }
            } else if (imgSrc.startsWith(":/") || (!imgSrcUrl.scheme().isEmpty() && imgSrcUrl.scheme() != "file")) {
                pos = match.capturedEnd();
                continue;
            } else {
                // go here when  scheme in ["", "file"] and its not resource
                QString path
                    = QFileInfo(imgSrcUrl.scheme() == "file" ? imgSrcUrl.toLocalFile() : imgSrc).absoluteFilePath();
                bool baseDirFound = false;
                for (const QString &baseDir : std::as_const(allowedImageDirs)) {
                    if (path.startsWith(baseDir)) {
                        baseDirFound = true;
                        break;
                    }
                }
                if (baseDirFound) {
                    if (imgSrcUrl.scheme() == "file") {
                        replace = path;
                    } else {
                        pos = match.capturedEnd();
                        continue;
                    }
                }
            }
        }
        if (replace.isEmpty()) {
            pos = match.capturedStart();
            text.remove(pos, match.capturedLength());
        } else {
            // Continue after the rewritten tag, not at an offset from the
            // previous search position. Otherwise a generated srcdata name
            // can be visited again and rejected as an untrusted local path.
            pos = match.capturedEnd() + replace.size() - imgSrc.size();
            text.replace(match.capturedStart(1) + 1, imgSrc.size(), replace);
        }
    }

    cursor.insertFragment(QTextDocumentFragment::fromHtml(
        convertIconsToObjectReplacementCharacters(text, &queue, cursor.position(), parsers)));
    // Track the end across expansion of single placeholders into UTF-16 runs.
    QTextCursor start(doc);
    start.setPosition(initialpos);
    applyFormatToIcons(doc, &queue, start);
    const int insertedEnd = cursor.position();
    cursor.setPosition(initialpos);
    return insertedEnd;
}

/**
 * Sets entire contents of specified QTextDocument to text.
 * \param text text to append to the QTextDocument. Please note that if you
 *             insert any <icon>s, attributes' values MUST be Qt::escaped.
 */
void PsiRichText::setText(QTextDocument *doc, const QString &text, const ParsersMap &parsers)
{
    QFont font = doc->defaultFont();
    doc->clear();
    QTextCursor     cursor(doc);
    QTextCharFormat charFormat = cursor.charFormat();
    charFormat.setFont(font);
    cursor.setCharFormat(charFormat);
    appendText(doc, cursor, text, true, parsers);
}

/**
 * Appends a new paragraph with text to the end of the document.
 * \param text text to append to the QTextDocument. Please note that if you
 *             insert any <icon>s, attributes' values MUST be Qt::escaped.
 */
void PsiRichText::appendText(QTextDocument *doc, QTextCursor &cursor, const QString &text, bool append,
                             const ParsersMap &parsers, QTextCursor *inserted)
{
    cursor.beginEditBlock();
    if (append) {
        cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        cursor.clearSelection();
    }
    if (!cursor.atBlockStart()) {
        cursor.insertBlock();

        // clear trackbar for new blocks
        QTextBlockFormat blockFormat = cursor.blockFormat();
        blockFormat.setTopMargin(0);
        blockFormat.setBottomMargin(0);
        blockFormat.clearProperty(QTextFormat::BlockTrailingHorizontalRulerWidth);
        cursor.setBlockFormat(blockFormat);
    }

    const int insertedStart = cursor.position();
    const int insertedEnd   = appendTextHelper(doc, text, cursor, parsers);
    if (inserted) {
        *inserted = QTextCursor(doc);
        inserted->setPosition(insertedStart);
        inserted->setPosition(insertedEnd, QTextCursor::KeepAnchor);
    }

    cursor.endEditBlock();
}

void PsiRichText::insertTextFragment(QTextDocument *doc, QTextCursor &cursor, const QString &text,
                                     const ParsersMap &parsers, QTextCursor *inserted)
{
    cursor.beginEditBlock();
    const int insertedStart = cursor.position();
    const int insertedEnd   = appendTextHelper(doc, text, cursor, parsers);
    if (inserted) {
        *inserted = QTextCursor(doc);
        inserted->setPosition(insertedStart);
        inserted->setPosition(insertedEnd, QTextCursor::KeepAnchor);
    }
    cursor.endEditBlock();
}
#if 0
void PsiRichText::insertText(QTextDocument *doc, QTextCursor &cursor, const QString &text)
{
    cursor.beginEditBlock();
    appendTextHelper(doc, text, cursor);
    cursor.endEditBlock();
}
#endif
/**
 * Call this function on your QTextDocument to get plain text
 * representation, and all Icons will be replaced by their
 * initial text.
 */
QString PsiRichText::convertToPlainText(const QTextDocument *doc)
{
    QString                 obrepl = QString(QChar::ObjectReplacementCharacter);
    QQueue<QTextCharFormat> queue;
    QTextCursor             nc = doc->find(obrepl, 0);
    QTextCursor             cursor;

    while (!nc.isNull()) {
        queue.enqueue(nc.charFormat());

        cursor = nc;
        nc     = doc->find(obrepl, cursor);
    }

    QString raw = doc->toPlainText();

    QStringList parts = raw.split(obrepl);

    QString result = parts.at(0);

    for (int i = 1; i < parts.size(); ++i) {
        if (!queue.isEmpty()) {
            QTextCharFormat format = queue.dequeue();
            if ((format).objectType() == IconFormatType) {
                result += format.stringProperty(TextIconFormat::IconText);
            }
        }
        result += parts.at(i);
    }
    return result;
}

// Expand aliases on a detached document for rich clipboard and XHTML export.
void PsiRichText::restoreIconText(QTextDocument *doc)
{
    QTextCursor cursor(doc);
    while (!(cursor = doc->find(QString(QChar::ObjectReplacementCharacter), cursor)).isNull()) {
        auto format = cursor.charFormat();
        if (format.objectType() != IconFormatType)
            continue;
        const auto alias = format.stringProperty(TextIconFormat::IconText);
        format.clearProperty(QTextFormat::ObjectType);
        format.clearProperty(QTextFormat::TextToolTip);
        format.clearProperty(QTextFormat::TextVerticalAlignment);
        for (int key = TextIconFormat::IconName; key <= TextIconFormat::MessageHeight; ++key)
            format.clearProperty(key);
        cursor.insertText(alias, format);
    }
}

void PsiRichText::addEmoticon(QTextEdit *textEdit, const QString &emoticon, const QString &iconName)
{
    if (!textEdit || emoticon.isEmpty())
        return;

    auto cursor = textEdit->textCursor();
    const int start = cursor.selectionStart();
    auto plain = cursor.charFormat();
    if (plain.objectType() != QTextFormat::NoObject)
        plain = QTextCharFormat();
    cursor.beginEditBlock();
    if (start && !cursor.document()->characterAt(start - 1).isSpace())
        cursor.insertText(QStringLiteral(" "), plain);
    if (iconName.isEmpty()) {
        cursor.insertText(emoticon, plain);
    } else {
        auto format = plain;
        format.merge(TextIconFormat(iconName, emoticon, {}, {}, {}, HtmlSize { 1.25f, HtmlSize::Em }, {},
                                    HtmlSize { 1.7f, HtmlSize::Em }, QTextCharFormat::AlignBottom));
        format.setProperty(TextIconFormat::Smiley, true);
        format.setToolTip(emoticon);
        cursor.insertText(QString(QChar::ObjectReplacementCharacter), format);
    }
    cursor.insertText(QStringLiteral(" "), plain);
    cursor.endEditBlock();
    textEdit->setTextCursor(cursor);
}

void PsiRichText::setAllowedImageDirs(const QStringList &dirs) { allowedImageDirs = dirs; }

void PsiRichText::markAutoForeground(QTextCursor cursor, const QColor &currentColor, int kind, const QVariant &data)
{
    if (!cursor.hasSelection() || !currentColor.isValid())
        return;

    const int start = cursor.selectionStart();
    const int end   = cursor.selectionEnd();
    struct Range {
        int position;
        int length;
    };
    QList<Range> ranges;

    for (QTextBlock block = cursor.document()->findBlock(start); block.isValid() && block.position() < end;
         block            = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            const int           first    = fragment.position();
            const int           last     = first + fragment.length();
            const auto          format   = fragment.charFormat();
            if (last <= start || first >= end || format.objectType() != QTextFormat::NoObject
                || format.foreground().color() != currentColor) {
                continue;
            }
            ranges << Range { qMax(first, start), qMin(last, end) - qMax(first, start) };
        }
    }

    QTextCharFormat tag;
    tag.setProperty(AutoColorKind, kind);
    tag.setProperty(AutoColorData, data);
    QTextCursor editCursor(cursor.document());
    editCursor.beginEditBlock();
    for (const auto &range : std::as_const(ranges)) {
        QTextCursor rangeCursor(cursor.document());
        rangeCursor.setPosition(range.position);
        rangeCursor.setPosition(range.position + range.length, QTextCursor::KeepAnchor);
        rangeCursor.mergeCharFormat(tag);
    }
    editCursor.endEditBlock();
}

void PsiRichText::recolorAutoForegrounds(QTextDocument                                               *doc,
                                         const std::function<QColor(int kind, const QVariant &data)> &resolveColor)
{
    struct Update {
        int    position;
        int    length;
        QColor color;
    };
    QList<Update> updates;

    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            const auto          format   = fragment.charFormat();
            if (format.objectType() != QTextFormat::NoObject || !format.hasProperty(AutoColorKind))
                continue;
            QColor color = resolveColor(format.intProperty(AutoColorKind), format.property(AutoColorData));
            if (color.isValid() && color != format.foreground().color())
                updates << Update { fragment.position(), fragment.length(), color };
        }
    }

    QTextCursor editCursor(doc);
    editCursor.beginEditBlock();
    for (const auto &update : std::as_const(updates)) {
        QTextCursor cursor(doc);
        cursor.setPosition(update.position);
        cursor.setPosition(update.position + update.length, QTextCursor::KeepAnchor);
        QTextCharFormat format;
        format.setForeground(update.color);
        cursor.mergeCharFormat(format);
    }
    editCursor.endEditBlock();
}

QTextCharFormat PsiRichText::markerFormat(const QString &uniqueId) { return TextMarkerFormat(uniqueId); }

void PsiRichText::insertMarker(QTextCursor &cursor, const QString &uniqueId)
{
    cursor.insertText(QString(QChar::ObjectReplacementCharacter), TextMarkerFormat(uniqueId));
}

// returns cursor with selection on marker
QTextCursor PsiRichText::findMarker(const QTextCursor &cursor, const QString &uniqueId)
{
    QString     obrepl = QString(QChar::ObjectReplacementCharacter);
    auto        doc    = cursor.document();
    QTextCursor nc     = doc->find(obrepl, cursor);

    while (!nc.isNull()) {
        if (nc.charFormat().objectType() == MarkerFormatType
            && nc.charFormat().stringProperty(TextMarkerFormat::MarkerId) == uniqueId) {
            break;
        }
        nc = doc->find(obrepl, nc);
    }
    return nc;
}

/**
 * Saves current Selection in a structure, so it could be restored at later time.
 */
PsiRichText::Selection PsiRichText::saveSelection(QTextEdit *textEdit, QTextCursor &cursor)
{
    Q_UNUSED(textEdit)

    Selection selection;
    selection.start = selection.end = -1;

    if (cursor.hasSelection()) {
        selection.start = cursor.selectionStart();
        selection.end   = cursor.selectionEnd();
    }

    return selection;
}

/**
 * Restores a Selection that was previously saved by call to saveSelection().
 */
void PsiRichText::restoreSelection(QTextEdit *textEdit, QTextCursor &cursor, PsiRichText::Selection selection)
{
    Q_UNUSED(textEdit)

    if (selection.start != -1 && selection.end != -1) {
        cursor.setPosition(selection.start, QTextCursor::MoveAnchor);
        cursor.setPosition(selection.end, QTextCursor::KeepAnchor);
    }
}

#ifndef WIDGET_PLUGIN
#include "psirichtext.moc"
#endif
