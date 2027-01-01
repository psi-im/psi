/*
 * psitextview.h - PsiIcon-aware QTextView subclass widget
 * Copyright (C) 2003-2006  Michail Pishchagin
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

#ifndef PSITEXTVIEW_H
#define PSITEXTVIEW_H

#include <QTextEdit>
#include <functional>

class QMimeData;
class QTextCursor;
class QTextBlock;
class FileSharingDeviceOpener;

class PsiTextView : public QTextEdit {
    Q_OBJECT
public:
    enum MediaProperty { GifPreviewPath = QTextFormat::UserProperty + 0x52, VideoLink, AudioLink, MediaSource, GalleryVideo };

    PsiTextView(QWidget *parent = nullptr);
    ~PsiTextView();

    // Reimplemented
    QMenu *createStandardContextMenu(const QPoint &position);

    void setKeepAtBottom(bool v = true); // keep scrolls at bottom on resize
    bool atBottom();

    void setRichText(const QString &text); // Full replacement through the same icon/media parsers.
    // Shared XEP-0393 quotation treatment for native chat, legacy chat, and notifications.
    void markQuotedLines();
    void setQuoteColor(const QColor &color);
    void setQuoteStylingEnabled(bool enabled) { quoteStylingEnabled_ = enabled; }
    bool isQuotedBlock(const QTextBlock &block) const;
    // Inside a preformatted XEP-0393 block, where a '>' is literal text.
    bool isPreformattedAt(int position) const;
    virtual void appendText(const QString &text);
    virtual void insertText(const QString &text, QTextCursor &cursor);
    QTextCursor  appendTextWithRange(const QString &text);
    QTextCursor  insertTextWithRange(const QString &text, QTextCursor &cursor);
    QTextCursor  insertTextFragmentWithRange(const QString &text, QTextCursor &cursor);

    QString getHtml() const;
    QString getPlainText() const;
    void    setMediaOpener(FileSharingDeviceOpener *opener);
    void    setVideoOpenHandler(std::function<bool(const QUrl &, qint64, bool)>);
    void    setVideoTransferHandler(
        std::function<bool(const QUrl &, QWidget *, std::function<bool()>, bool)>);

public slots:
    void scrollToBottom();
    void scrollToTop();

protected:
    // make these functions unusable, because they modify
    // document structure and we can't override them to
    // handle Icons correctly
    void append(const QString &) { }
    void toHtml() const { }
    void toPlainText() const { }
    void insertHtml(const QString &) { }
    void insertPlainText(const QString &) { }
    void setHtml(const QString &) { }
    void setPlainText(const QString &) { }

    // reimplemented
    bool       viewportEvent(QEvent *event) override;
    void       contextMenuEvent(QContextMenuEvent *e) override;
    void       mouseMoveEvent(QMouseEvent *e) override;
    void       mousePressEvent(QMouseEvent *e) override;
    void       mouseReleaseEvent(QMouseEvent *e) override;
    QMimeData *createMimeDataFromSelection() const override;
    void       resizeEvent(QResizeEvent *) override;
    void       paintEvent(QPaintEvent *event) override;
    void       clearQuoteFormatting();

    bool openGalleryVideo(const QUrl &source);
    QString getTextHelper(bool html) const;

    class Private;

private:
    Private *d;
    bool     hasQuotes_ = false;
    bool     quoteStylingEnabled_ = true;
    QColor   quoteColor_;
    void applyQuoteColor();
    bool     isSelectedBlock();
};

#endif // PSITEXTVIEW_H
