/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "ChatMessageText.h"
#include "ChatInteraction.h"
#include "ChatSelectionCopy.h"
#include "ImageGridLayout.h"
#include "psirichtext.h"
#include "qiteanimation.h"
#include "urlobject.h"

#include <QAbstractTextDocumentLayout>
#include <QFontMetrics>
#include <QImage>
#include <QHelpEvent>
#include <QToolTip>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextFragment>
#include <QTextFrame>
#include <QTextImageFormat>
#include <QTimer>
#include <QUrl>
#include <QVector>
#include <QApplication>
#include <QMouseEvent>
#include <QCoreApplication>
#include <QMimeData>
#include <QSet>
#include <QSignalBlocker>
#include <QTextDocumentFragment>
#include <QTextOption>
#include <QPainter>
#include <QPixmap>
#include <QTextObjectInterface>
#include <QScrollBar>
#include <QWheelEvent>
#include <cmath>
#include <utility>

namespace {
// Draws images as Qt does, but never wider than the text: a picture wider than
// the message (a narrow window, or a speech bubble) is scaled down to fit,
// instead of overflowing a view that has no horizontal scrolling. The size is
// derived from the document's current text width, so heightForWidth() and
// painting agree for any width.
const char *const MaximumImageHeight = "_psiMaximumImageHeight";
const char *const ImageGridBorderColor = "_psiImageGridBorderColor";
// PsiRichText uses UserObject/+1, qite uses +2. This type is local to
// ChatMessageText (including its measuring clone).
constexpr int ImageGridObject = QTextFormat::UserObject + 32;
constexpr int ImageGridImages = QTextFormat::UserProperty + 64;

QImage loadImage(QTextDocument *doc, const QTextImageFormat &format)
{
    const QVariant data = doc->resource(QTextDocument::ImageResource, QUrl(format.name()));
    if (data.userType() == QMetaType::QImage)
        return qvariant_cast<QImage>(data);
    if (data.userType() == QMetaType::QPixmap)
        return qvariant_cast<QPixmap>(data).toImage();
    if (data.userType() == QMetaType::QByteArray)
        return QImage::fromData(data.toByteArray());
    return {};
}

// An image's size in a text that is `available` wide (negative: no limit),
// at most `maximumHeight` high (0: no limit), keeping its aspect ratio.
QSizeF fittedImageSize(QTextDocument *doc, const QTextImageFormat &image, qreal available, qreal maximumHeight)
{
    QSizeF size(image.width(), image.height());
    if (size.width() <= 0 || size.height() <= 0) {
        const QImage bitmap  = loadImage(doc, image);
        const QSizeF natural = bitmap.isNull() ? QSizeF(16, 16) : QSizeF(bitmap.size()) / bitmap.devicePixelRatio();
        if (size.width() > 0)
            size.setHeight(natural.width() > 0 ? natural.height() * size.width() / natural.width() : natural.height());
        else if (size.height() > 0)
            size.setWidth(natural.height() > 0 ? natural.width() * size.height() / natural.height() : natural.width());
        else
            size = natural;
    }
    if (available >= 0 && size.width() > available)
        size = QSizeF(available, size.height() * available / size.width());
    if (maximumHeight > 0 && size.height() > maximumHeight)
        size = QSizeF(size.width() * maximumHeight / size.height(), maximumHeight);
    return size;
}

// Only a painted GIF needs playback state. Leave the static document resource
// intact for measuring, copy, saving and fallback when decoding fails.
class GifPreviews final : public QObject {
    Q_OBJECT
public:
    explicit GifPreviews(ChatMessageText *view) : QObject(view->viewport()), viewport_(view->viewport())
    {
        viewport_->installEventFilter(this);
        connect(view->document(), &QTextDocument::contentsChanged, this, &GifPreviews::clear);
    }

    static QPixmap frame(QTextDocument *doc, int position, int tile,
                         const QTextImageFormat &format, const QRectF &rect, QPainter *painter)
    {
        if (!format.hasProperty(PsiTextView::GifPreviewPath))
            return {};
        // The handlers are shared with sizing documents and print/export painters.
        // Only a real chat viewport can own a live subscription.
        auto *viewport = dynamic_cast<QWidget *>(painter->device());
        auto *view = viewport ? qobject_cast<ChatMessageText *>(viewport->parentWidget()) : nullptr;
        if (!view || view->viewport() != viewport || view->document() != doc)
            return {};
        const auto cell = painter->worldTransform().mapRect(rect).toAlignedRect();
        if (!viewport->visibleRegion().intersects(cell))
            return {};
        auto *player = viewport->findChild<GifPreviews *>(QString(), Qt::FindDirectChildrenOnly);
        if (!player)
            player = new GifPreviews(view);
        return player->current({ position, tile }, format, cell);
    }

private:
    using Key = QPair<int, int>;
    struct Entry {
        ITEAnimationScheduler::Subscription id = 0;
        QRect cell;
    };
    QWidget *viewport_;
    QMap<Key, Entry> entries_;

    QPixmap current(Key key, const QTextImageFormat &format, const QRect &cell)
    {
        auto &clock = ITEAnimationScheduler::instance();
        auto &entry = entries_[key];
        if (entry.cell == cell) {
            if (!entry.id)
                return {}; // A single-frame GIF or an unsupported file.
            const auto frame = clock.pixmap(entry.id);
            if (!frame.isNull())
                return frame;
        }
        if (entry.id)
            clock.unsubscribe(entry.id);
        entry.cell = cell;
        const QSize size(int(format.width()), int(format.height()));
        entry.id = clock.subscribe(format.stringProperty(PsiTextView::GifPreviewPath), "gif", size, this,
                                   [this, cell] { viewport_->update(cell); },
                                   [this, cell] { return viewport_->visibleRegion().intersects(cell); });
        return clock.pixmap(entry.id);
    }

    void clear()
    {
        for (const auto &entry : std::as_const(entries_))
            if (entry.id)
                ITEAnimationScheduler::instance().unsubscribe(entry.id);
        entries_.clear();
    }

    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Hide || event->type() == QEvent::Resize)
            clear();
        return false;
    }
};

class FittingImageHandler final : public QObject, public QTextObjectInterface {
    Q_OBJECT
    Q_INTERFACES(QTextObjectInterface)
public:
    using QObject::QObject;

    QSizeF intrinsicSize(QTextDocument *doc, int, const QTextFormat &format) override
    {
        // A negative text width means no limit (natural width); a zero width
        // (a widget not laid out yet) is a limit too.
        const qreal available
            = doc->textWidth() >= 0 ? qMax<qreal>(1, doc->textWidth() - 2 * doc->documentMargin()) : -1.0;
        return fittedImageSize(doc, format.toImageFormat(), available, doc->property(MaximumImageHeight).toReal());
    }

    void drawObject(QPainter *painter, const QRectF &rect, QTextDocument *doc, int position,
                    const QTextFormat &format) override
    {
        const auto image = format.toImageFormat();
        const auto frame = GifPreviews::frame(doc, position, 0, image, rect, painter);
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        if (frame.isNull())
            painter->drawImage(rect, loadImage(doc, image));
        else
            painter->drawPixmap(rect, frame, frame.rect());
        painter->restore();
    }
};

// A grid is a single inline object for QTextDocument's layout engine, but
// stores every original media format (URL, tooltip, etc.) for per-tile actions.
// Resolving missing dimensions once also makes document clones independent of
// whether they can retrieve the original image resource while measuring.
QVector<QTextCharFormat> gridImages(const QTextFormat &format)
{
    const QVariantList stored = format.property(ImageGridImages).toList();
    QVector<QTextCharFormat> images;
    images.reserve(stored.size());
    for (const auto &value : stored)
        images.append(value.value<QTextFormat>().toCharFormat());
    return images;
}

QTextCharFormat gridFormat(const QVector<QTextCharFormat> &images)
{
    QVariantList stored;
    stored.reserve(images.size());
    for (const auto &image : images)
        stored.append(QVariant::fromValue(QTextFormat(image)));
    QTextCharFormat format;
    format.setObjectType(ImageGridObject);
    format.setProperty(ImageGridImages, stored);
    return format;
}

Psi::ImageGridLayout::Result gridLayout(QTextDocument *doc, int position,
                                       const QVector<QTextCharFormat> &images,
                                       qreal textWidth, int maximumHeight)
{
    Psi::ImageGridLayout::Options options;
    if (textWidth >= 0) {
        const auto block = doc->findBlock(position).blockFormat();
        const qreal inset = 2 * doc->documentMargin() + block.leftMargin() + block.rightMargin()
            + block.indent() * doc->indentWidth() + qMax<qreal>(0, block.textIndent());
        options.maxWidth = int(qBound<qreal>(1, std::floor(textWidth - inset), options.maxWidth));
    }
    if (maximumHeight > 0)
        options.maxRowHeight = qMin(options.maxRowHeight, maximumHeight);
    QVector<QSize> sizes;
    sizes.reserve(images.size());
    const auto dimension = [](qreal value) {
        // QTextImageFormat can carry arbitrary dimensions from rich text.
        return std::isfinite(value) ? qRound(qBound<qreal>(1, value, 1000000)) : 1;
    };
    for (const auto &tile : images) {
        if (tile.hasProperty(PsiTextView::GalleryVideo)) {
            sizes.append(QSize(320, 180));
            continue;
        }
        const auto image = tile.toImageFormat();
        sizes.append(QSize(dimension(image.width()), dimension(image.height())));
    }
    return Psi::ImageGridLayout::calculate(sizes, options);
}

class ImageGridHandler final : public QObject, public QTextObjectInterface {
    Q_OBJECT
    Q_INTERFACES(QTextObjectInterface)
public:
    using QObject::QObject;

    QSizeF intrinsicSize(QTextDocument *doc, int position, const QTextFormat &format) override
    {
        return gridLayout(doc, position, gridImages(format), doc->textWidth(),
                          doc->property(MaximumImageHeight).toInt()).size;
    }

    void drawObject(QPainter *painter, const QRectF &rect, QTextDocument *doc, int position,
                    const QTextFormat &format) override
    {
        const auto images = gridImages(format);
        const auto grid = gridLayout(doc, position, images, doc->textWidth(),
                                     doc->property(MaximumImageHeight).toInt());
        painter->save();
        painter->setClipRect(rect, Qt::IntersectClip);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        QColor border = doc->property(ImageGridBorderColor).value<QColor>();
        if (!border.isValid())
            border = qApp->palette().color(QPalette::Text);
        border.setAlpha(112);
        painter->setPen(QPen(border, 1.0));
        painter->setBrush(Qt::NoBrush);
        for (int i = 0; i < grid.items.size(); ++i) {
            const QRectF tile = QRectF(grid.items.at(i)).translated(rect.topLeft());
            const auto &media = images.at(i);
            if (media.hasProperty(PsiTextView::GalleryVideo)) {
                // Never instantiate players or fetch video frames during layout.
                painter->save();
                painter->setClipRect(tile, Qt::IntersectClip);
                painter->fillRect(tile, QColor(32, 34, 38));
                painter->setRenderHint(QPainter::Antialiasing);
                painter->setPen(Qt::NoPen);
                painter->setBrush(Qt::white);
                const auto center = tile.center();
                const qreal r = qMin<qreal>(14, qMin(tile.width(), tile.height()) / 5);
                painter->drawPolygon(QPolygonF() << center + QPointF(-r * .6, -r)
                                                 << center + QPointF(r, 0) << center + QPointF(-r * .6, r));
                const auto metrics = painter->fontMetrics();
                if (tile.height() / 2 > r + metrics.height() + 8 && tile.width() > 16) {
                    painter->setPen(Qt::white);
                    const auto label = metrics.elidedText(media.stringProperty(PsiTextView::GalleryVideo),
                                                          Qt::ElideMiddle, int(tile.width()) - 12);
                    painter->drawText(tile.adjusted(6, 0, -6, -4), Qt::AlignBottom | Qt::AlignHCenter, label);
                }
                painter->restore();
                continue;
            }
            const auto image = media.toImageFormat();
            const QImage bitmap = loadImage(doc, image);
            if (bitmap.isNull())
                continue;
            QRectF fitted(QPointF(), QSizeF(bitmap.size()).scaled(tile.size(), Qt::KeepAspectRatio));
            fitted.moveCenter(tile.center());
            const auto frame = GifPreviews::frame(doc, position, i, image, fitted, painter);
            if (frame.isNull())
                painter->drawImage(fitted, bitmap);
            else
                painter->drawPixmap(fitted, frame, frame.rect());
            // Keep the tile gap clear and outline the actual image, including
            // when its background matches the chat surface. The stroke stays
            // inside the image and does not affect measuring or hit testing.
            if (fitted.width() >= 2 && fitted.height() >= 2)
                painter->drawRect(fitted.adjusted(0.5, 0.5, -0.5, -0.5));
        }
        painter->restore();
    }
};

// Only whitespace may separate images in a gallery. Never join across
// differently styled blocks (e.g. a quoted line), tables or nested frames.
bool canJoinImages(QTextDocument *doc, int end, int next)
{
    const auto firstBlock = doc->findBlock(end - 1);
    const auto lastBlock = doc->findBlock(next);
    QTextCursor first(doc), last(doc);
    first.setPosition(end - 1);
    last.setPosition(next);
    if (first.currentFrame() != doc->rootFrame() || last.currentFrame() != doc->rootFrame())
        return false;
    if (firstBlock != lastBlock) {
        const auto format = firstBlock.blockFormat();
        for (auto block = firstBlock.next(); block.isValid() && block.position() <= lastBlock.position();
             block = block.next())
            if (block.blockFormat() != format)
                return false;
    }
    for (int at = end; at < next; ++at)
        if (!doc->characterAt(at).isSpace())
            return false;
    return true;
}
}

ChatMessageText::ChatMessageText(QWidget *parent) : PsiTextView(parent)
{
    setReadOnly(true);
    setKeepAtBottom(false); // The outer timeline owns scrolling and viewport anchoring.
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setContentsMargins(0, 0, 0, 0);
    viewport()->setAutoFillBackground(false);
    // The surrounding timeline scrolls; this view always shows its whole
    // document from the top left. QTextEdit can keep stale scroll ranges and
    // offsets: after a layout at width 0 that scrolled to the end, Qt's
    // layout-loop guard in QTextEdit's relayoutDocument() may skip adjusting
    // the scroll bars when the real width arrives together with a height that
    // fits the document, leaving the content scrolled out of view until the
    // next width change.
    for (QScrollBar *bar : { horizontalScrollBar(), verticalScrollBar() })
        connect(bar, &QAbstractSlider::valueChanged, this, [bar](int value) {
            if (value != 0)
                bar->setValue(0);
        });
    static auto *images = new FittingImageHandler(qApp);
    document()->documentLayout()->registerHandler(QTextFormat::ImageObject, images);
    static auto *grids = new ImageGridHandler(qApp);
    document()->documentLayout()->registerHandler(ImageGridObject, grids);
    auto policy = QSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    policy.setHeightForWidth(true);
    setSizePolicy(policy);
    setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    document()->setDocumentMargin(0);
    document()->setProperty(ImageGridBorderColor, palette().color(QPalette::Text));
    auto option = document()->defaultTextOption();
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    document()->setDefaultTextOption(option);
    connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this,
            [this] { updateGeometry(); });
    connect(document(), &QTextDocument::contentsChanged, this, [this] { resetMeasuring(); });
    // Cached SIMS media is present at parse time; uncached images are inserted
    // later by PsiTextView after their downloads finish. Normalize both paths.
    connect(document(), &QTextDocument::contentsChanged, this, [this] {
        if (!hasMediaMarkup_ || isolatingMedia_ || mediaLayoutScheduled_)
            return;
        mediaLayoutScheduled_ = true;
        QTimer::singleShot(0, this, [this] {
            mediaLayoutScheduled_ = false;
            isolateLargeMedia();
        });
    });
}

void ChatMessageText::synchronizeBaseFont(const QFont &base)
{
    if (font() != base)
        setFont(base);
    // A QTextDocument keeps explicit per-fragment sizes independent of its
    // QWidget font. Do not wait for a row to be evicted/reconstructed after
    // changing the chat font in Settings.
    if (document()->defaultFont() != font())
        applyDocumentFont();
}

void ChatMessageText::setRichText(const QString &text, qreal emojiScale)
{
    emojiScale_ = emojiScale;
    hasMediaMarkup_ = text.contains(QLatin1String("<share"))
        || text.contains(QLatin1String("<img"))
        || text.contains(QLatin1String("<icon"));
    isolatingMedia_ = true;
    document()->setDefaultFont(font());
    PsiTextView::setRichText(text);
    applyDocumentFont();
    PsiRichText::recolorLinks(document(), palette().color(QPalette::Link));
    isolatingMedia_ = false;
    isolateLargeMedia();
}

// Postprocess the rendered document, after PsiRichText has created native
// SIMS images, inline icons and players. Adjacent shares form a gallery.
// Single small images and independent media players keep their inline behavior.
// This is also run after an async image download, so an existing gallery can
// absorb a newly decoded adjacent image without changing the download policy.
void ChatMessageText::isolateLargeMedia()
{
    if (!hasMediaMarkup_ || isolatingMedia_)
        return;

    struct MediaRun {
        int first;
        int end;
        QVector<QTextCharFormat> images; // empty for non-gallery media
        bool existingGrid = false;
    };

    QTextDocument *doc = document();
    const qreal threshold = 2.0 * QFontMetricsF(font()).height();
    QVector<MediaRun> media;

    for (QTextBlock block = doc->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            if (!fragment.isValid())
                continue;
            const QTextCharFormat format = fragment.charFormat();
            if (format.objectType() == QTextFormat::NoObject || PsiRichText::isSmiley(format))
                continue;

            const QString fragmentText = fragment.text();
            for (int offset = 0; offset < fragmentText.size(); ++offset) {
                if (fragmentText.at(offset) != QChar::ObjectReplacementCharacter)
                    continue;

                const int position = fragment.position() + offset;
                MediaRun run { position, position + 1, {}, false };
                if (format.objectType() == ImageGridObject) {
                    run.images = gridImages(format);
                    run.existingGrid = true;
                } else if (format.hasProperty(GalleryVideo)) {
                    run.images.append(format);
                } else if (format.isImageFormat()) {
                    QTextImageFormat image = format.toImageFormat();
                    const QSizeF natural = fittedImageSize(doc, image, -1, 0);
                    if (natural.height() <= threshold && !image.name().startsWith(QLatin1String("share:")))
                        continue;
                    // An explicitly linked HTML image retains its own native
                    // anchor behavior. SIMS thumbnails have no HTML anchor.
                    if (!image.isAnchor() || image.name().startsWith(QLatin1String("share:"))) {
                        image.setWidth(natural.width());
                        image.setHeight(natural.height());
                        run.images.append(image);
                    }
                } else {
                    auto *handler = doc->documentLayout()->handlerForObject(format.objectType());
                    if (!handler || handler->intrinsicSize(doc, position, format).height() <= threshold)
                        continue;
                }

                if (!run.images.isEmpty() && !media.isEmpty() && !media.last().images.isEmpty()
                    && canJoinImages(doc, media.last().end, position)) {
                    media.last().end = run.end;
                    media.last().images += run.images;
                    media.last().existingGrid = false;
                } else {
                    media.append(std::move(run));
                }
            }
        }
    }

    if (media.isEmpty())
        return;

    // Work backwards: replacing a run with one object and isolating it in a
    // paragraph shifts only later positions. A single image retains its
    // ordinary QTextImageFormat and size.
    isolatingMedia_ = true;
    QTextCursor edit(doc);
    edit.beginEditBlock();
    for (int i = media.size() - 1; i >= 0; --i) {
        const auto &run = media.at(i);
        if (run.images.size() == 1 && run.images.first().isImageFormat()
            && run.images.first().toImageFormat().height() <= threshold)
            continue;
        const int position = run.first;
        if (run.images.size() > 1 && !run.existingGrid) {
            edit.setPosition(position);
            edit.setPosition(run.end, QTextCursor::KeepAnchor);
            edit.insertText(QString(QChar::ObjectReplacementCharacter), gridFormat(run.images));
        }

        QTextBlock block = doc->findBlock(position);
        if (!block.isValid())
            continue;
        // Put following text (or another kind of media) in its own paragraph.
        if (position + 1 < block.position() + block.text().size()) {
            edit.setPosition(position + 1);
            edit.insertBlock();
        }
        block = doc->findBlock(position);
        if (position > block.position()) {
            edit.setPosition(position);
            edit.insertBlock();
        }
    }
    edit.endEditBlock();
    isolatingMedia_ = false;
    updateGeometry();
}

void ChatMessageText::setWholeMessageSelectionMode(bool active)
{
    const Qt::TextInteractionFlags flags
        = active ? Qt::NoTextInteraction : Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse;
    if (textInteractionFlags() != flags)
        setTextInteractionFlags(flags);
    if (active && textCursor().hasSelection()) {
        auto cursor = textCursor();
        cursor.clearSelection();
        setTextCursor(cursor);
    }
}

void ChatMessageText::applyDocumentFont()
{
    resetMeasuring();
    PsiRichText::applyBaseFont(document(), font(), emojiScale_);
    updateGeometry();
}

bool ChatMessageText::event(QEvent *event)
{
    const bool handled = PsiTextView::event(event);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    const bool scaleChanged = event->type() == QEvent::DevicePixelRatioChange;
#else
    const bool scaleChanged = event->type() == QEvent::ScreenChangeInternal;
#endif
    if (scaleChanged && hasMediaMarkup_) {
        // Raster smileys have a different logical size on the new screen.
        resetMeasuring();
        document()->markContentsDirty(0, document()->characterCount());
        updateGeometry();
    }
    return handled;
}

void ChatMessageText::changeEvent(QEvent *event)
{
    PsiTextView::changeEvent(event);
    if (event->type() == QEvent::FontChange)
        applyDocumentFont();
    else if (event->type() == QEvent::PaletteChange) {
        // A chat window stylesheet can stop Qt propagating the new palette
        // into an existing QTextEdit viewport, even if no rule matches it.
        // Keep the painted surface/text in sync without rebuilding the document.
        viewport()->setPalette(palette());
        document()->setProperty(ImageGridBorderColor, palette().color(QPalette::Text));
        PsiRichText::recolorLinks(document(), palette().color(QPalette::Link));
        viewport()->update();
    }
}

QTextDocument *ChatMessageText::measuringDocument() const
{
    if (!measuring_) {
        measuring_.reset(document()->clone());
        // clone() keeps the root frame's margins but not this setting.
        measuring_->setDocumentMargin(document()->documentMargin());
        measuring_->setUseDesignMetrics(document()->useDesignMetrics());
        measuring_->setProperty(MaximumImageHeight, document()->property(MaximumImageHeight));
        // The same object handlers, so images, icons and players measure as
        // they are drawn.
        QSet<int> types { QTextFormat::ImageObject };
        for (const QTextFormat &format : document()->allFormats())
            if (format.isCharFormat() && format.objectType() != QTextFormat::NoObject)
                types.insert(format.objectType());
        QAbstractTextDocumentLayout *shown = document()->documentLayout();
        for (int type : std::as_const(types))
            if (auto *handler = dynamic_cast<QObject *>(shown->handlerForObject(type)))
                measuring_->documentLayout()->registerHandler(type, handler);
    }
    return measuring_.get();
}

void ChatMessageText::resetMeasuring() const
{
    measuring_.reset();
    naturalWidth_ = -1;
}

int ChatMessageText::heightForWidth(int width) const
{
    // Layouts also ask about hypothetical widths while computing size hints.
    // Measure a copy, never the document QTextEdit lays out and paints.
    // A style sheet border or padding sits between the widget and the text.
    const QMargins chrome = textChrome();
    QTextDocument *doc    = measuringDocument();
    doc->setTextWidth(qMax(1, width - chrome.left() - chrome.right()));
    const int height = int(std::ceil(doc->documentLayout()->documentSize().height()));
    return qMax(fontMetrics().height(), height) + chrome.top() + chrome.bottom();
}

QMargins ChatMessageText::textChrome() const
{
    // QFrame keeps its frame, including a style sheet's border and padding,
    // in the contents margins.
    return contentsMargins() + viewportMargins();
}

int ChatMessageText::naturalWidth() const
{
    if (naturalWidth_ < 0) {
        QTextDocument *doc = measuringDocument();
        doc->setTextWidth(-1);
        naturalWidth_ = int(std::ceil(doc->idealWidth())) + 1;
    }
    const QMargins chrome = textChrome();
    return naturalWidth_ + chrome.left() + chrome.right();
}

QSize ChatMessageText::sizeHint() const
{
    // QTextEdit's preferred size includes a large scrollable editing area.
    // Rows instead use heightForWidth(), including when width grows again.
    return minimumSizeHint();
}
QSize ChatMessageText::minimumSizeHint() const { return QSize(0, fontMetrics().height()); }

std::optional<ChatMessageText::InlineObjectHit> ChatMessageText::objectHitAt(const QPoint &point) const
{
    // QTextEdit's default tooltip lookup uses cursorForPosition(), which picks
    // the nearest insertion position. That can be *before* a rendered icon, or
    // on its neighbour, even when the pointer is directly over the icon.
    // Use the actual rendered object rectangle instead.
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextFragment fragment = it.fragment();
            const QTextCharFormat format = fragment.charFormat();
            if (format.objectType() == QTextFormat::NoObject)
                continue;
            auto *handler = document()->documentLayout()->handlerForObject(format.objectType());
            if (!handler)
                continue;
            const QString text = fragment.text();
            for (int offset = 0; offset < text.size(); ++offset) {
                if (text.at(offset) != QChar::ObjectReplacementCharacter)
                    continue;
                const int position = fragment.position() + offset;
                QTextCursor cursor(document());
                cursor.setPosition(position);
                const QSizeF size = handler->intrinsicSize(document(), position, format);
                const QRectF rect(cursorRect(cursor).topLeft(), size);
                if (!rect.contains(point))
                    continue;
                if (format.objectType() == ImageGridObject) {
                    const auto images = gridImages(format);
                    const auto grid = gridLayout(document(), position, images, document()->textWidth(),
                                                 document()->property(MaximumImageHeight).toInt());
                    for (int i = 0; i < grid.items.size(); ++i) {
                        const QRectF tile = QRectF(grid.items.at(i)).translated(rect.topLeft());
                        if (tile.contains(point))
                            return InlineObjectHit { images.at(i), tile, true };
                    }
                    continue; // The spacing between tiles is not an image.
                }
                return InlineObjectHit { format, rect };
            }
        }
    }
    return std::nullopt;
}

std::optional<QTextCharFormat> ChatMessageText::objectAt(const QPoint &point) const
{
    const auto hit = objectHitAt(point);
    if (hit)
        return hit->format;
    return std::nullopt;
}

bool ChatMessageText::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        const auto *help = static_cast<QHelpEvent *>(event);
        if (const auto hit = objectHitAt(help->pos()); hit && !hit->format.toolTip().isEmpty()) {
            // Passing the exact icon rect also lets Qt dismiss the tooltip
            // when the pointer leaves this icon for another part of the row.
            QToolTip::showText(help->globalPos(), hit->format.toolTip(), viewport(), hit->rect.toAlignedRect());
            event->accept();
            return true;
        }
    }
    return PsiTextView::viewportEvent(event); // Keep ordinary text/link tooltips.
}

std::optional<QTextImageFormat> ChatMessageText::imageAt(const QPoint &point) const
{
    const auto object = objectAt(point);
    if (!object || !object->isImageFormat())
        return std::nullopt;
    return object->toImageFormat();
}

void ChatMessageText::mousePressEvent(QMouseEvent *event)
{
    pressedLink_.clear();
    pressPosition_ = event->pos();
    if (event->button() == Qt::LeftButton && (textInteractionFlags() & Qt::LinksAccessibleByMouse))
        pressedLink_ = anchorAt(event->pos());
    PsiTextView::mousePressEvent(event);
}

void ChatMessageText::mouseReleaseEvent(QMouseEvent *event)
{
    const QString pressedLink = pressedLink_;
    pressedLink_.clear();
    const auto pressPosition = pressPosition_;
    pressPosition_.reset();

    // Use QTextEdit's selection behavior but not PsiTextView's generic link
    // handler. That handler can open an anchor when link interaction is disabled
    // (whole-message selection), and does not reliably distinguish selection
    // state during a click inside the virtualized timeline.
    QTextEdit::mouseReleaseEvent(event);
    if (event->button() == Qt::LeftButton && isReadOnly() && textCursor().hasSelection()
        && ChatSelectionCopy::enabled(this))
        copy();
    if (!pressPosition || event->button() != Qt::LeftButton
        || (event->pos() - *pressPosition).manhattanLength() > QApplication::startDragDistance())
        return;
    if (!pressedLink.isEmpty()) {
        if ((textInteractionFlags() & Qt::LinksAccessibleByMouse) && anchorAt(event->pos()) == pressedLink) {
            // Internal actions such as inserting a room nickname stay available.
            if ((!linkHandler_ || !linkHandler_(pressedLink))
                && ChatInteraction::enabled(this, ChatInteraction::OpenLinksOnClick, true))
                URLObject::getInstance()->popupAction(pressedLink);
            event->accept();
        }
        return;
    }
    if (event->modifiers() == Qt::NoModifier && !textCursor().hasSelection()) {
        const auto hit = objectHitAt(event->pos());
        if (!hit)
            emit plainClicked();
        else if (hit->inGrid && hit->format.hasProperty(GalleryVideo) && hit->rect.contains(*pressPosition)
                 && (textInteractionFlags() & Qt::LinksAccessibleByMouse)
                 && openGalleryVideo(hit->format.property(MediaSource).toUrl()))
            event->accept();
    }
}

void ChatMessageText::resizeEvent(QResizeEvent *event)
{
    PsiTextView::resizeEvent(event);
    updateGeometry();
}
void ChatMessageText::setPlainMessage(const QString &text)
{
    emojiScale_ = 0;
    hasMediaMarkup_ = false;
    document()->setPlainText(text);
    clearQuoteFormatting();
    applyDocumentFont();
}

void ChatMessageText::setMaximumImageHeight(int height)
{
    height = qMax(0, height);
    if (document()->property(MaximumImageHeight).toInt() == height)
        return;
    document()->setProperty(MaximumImageHeight, height);
    resetMeasuring();
    document()->markContentsDirty(0, document()->characterCount());
    updateGeometry();
}

bool ChatMessageText::hasImagesTallerThan(int height, int width) const
{
    const QMargins chrome = textChrome();
    const qreal textWidth = qMax(1, width - chrome.left() - chrome.right());
    const qreal available = textWidth - 2 * document()->documentMargin();
    for (auto block = document()->begin(); block.isValid(); block = block.next())
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const QTextCharFormat format = it.fragment().charFormat();
            if (format.isImageFormat()
                && fittedImageSize(document(), format.toImageFormat(), qMax<qreal>(1, available), 0).height() > height)
                return true;
            if (format.objectType() == ImageGridObject
                && gridLayout(document(), it.fragment().position(), gridImages(format), textWidth, 0).size.height()
                       > height)
                return true;
        }
    return false;
}

void ChatMessageText::removeQuotedLines()
{
    // Lines are separated by paragraphs or by line breaks within one. Remove
    // each line that starts with '>' together with the break before it (or
    // after it, for the first line), then trim blank lines at either end.
    QTextDocument *doc = document();
    const auto     isBreak
        = [](QChar c) { return c == QChar::ParagraphSeparator || c == QChar::LineSeparator || c == QLatin1Char('\n'); };
    QList<QPair<int, int>> lines;
    const int              end = doc->characterCount() - 1; // The final paragraph separator is not removable.
    for (int start = 0; start <= end;) {
        int stop = start;
        while (stop < end && !isBreak(doc->characterAt(stop)))
            ++stop;
        lines.append({ start, stop });
        start = stop + 1;
    }
    const auto quoted = [this, doc](const QPair<int, int> &line) {
        // A styled quote has had its leading > markers removed; the block
        // format keeps the semantic quote level even for later previews.
        if (isQuotedBlock(doc->findBlock(line.first)))
            return true;
        for (int at = line.first; at < line.second; ++at) {
            const QChar c = doc->characterAt(at);
            if (c == QLatin1Char('>'))
                return !isPreformattedAt(at);
            if (!c.isSpace())
                return false;
        }
        return false;
    };
    const auto blank = [doc](const QPair<int, int> &line) {
        for (int at = line.first; at < line.second; ++at)
            if (!doc->characterAt(at).isSpace())
                return false;
        return true;
    };
    QVector<bool> remove(lines.size());
    for (int i = 0; i < lines.size(); ++i)
        remove[i] = quoted(lines.at(i));
    for (int i = 0; i < lines.size() && (remove.at(i) || blank(lines.at(i))); ++i)
        remove[i] = true;
    for (int i = lines.size() - 1; i >= 0 && (remove.at(i) || blank(lines.at(i))); --i)
        remove[i] = true;
    if (!remove.contains(true))
        return;
    QTextCursor cursor(doc);
    cursor.beginEditBlock();
    for (int i = lines.size() - 1; i >= 0; --i) {
        if (!remove.at(i))
            continue;
        const auto line = lines.at(i);
        // Take the break before the line, or the one after the first line.
        const int from = i > 0 ? line.first - 1 : line.first;
        const int to   = i > 0 ? line.second : qMin(line.second + 1, end);
        cursor.setPosition(from);
        cursor.setPosition(to, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
    }
    cursor.endEditBlock();
}

void ChatMessageText::wheelEvent(QWheelEvent *event)
{
    // The text editor is a scroll area itself. Route wheel input to the enclosing
    // timeline, rather than scrolling a document with hidden scrollbars.
    for (QWidget *parent = parentWidget(); parent; parent = parent->parentWidget()) {
        if (auto *area = qobject_cast<QAbstractScrollArea *>(parent)) {
            const QPointF global = event->globalPosition();
            QWheelEvent forwarded(QPointF(area->viewport()->mapFromGlobal(global.toPoint())), global,
                                  event->pixelDelta(), event->angleDelta(), event->buttons(), event->modifiers(),
                                  event->phase(), event->inverted(), event->source()
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                                  , event->pointingDevice()
#endif
            );
            QCoreApplication::sendEvent(area->viewport(), &forwarded);
            event->accept();
            return;
        }
    }
    event->ignore();
}


#include "ChatMessageText.moc"
