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

#pragma once

#include <QTextCursor>
#include <QTextDocument>
#include <QVariant>

#include <functional>

class QTextEdit;
class QFont;
class ITEMediaOpener;

class PsiRichText {
public:
    enum FormatProperty { AutoColorKind = QTextFormat::UserProperty + 0x100, AutoColorData };

    using ParserRet  = std::pair<QTextCharFormat, QString>;
    using Parser     = std::function<ParserRet(const QStringView &htmlElement, int insertAfter)>;
    using ParsersMap = QMap<QString, Parser>;

    static void install(QTextDocument *doc);
    static void installAnimatedIcons(QTextEdit *view);
    static void restoreIconText(QTextDocument *doc);
    static void recolorLinks(QTextDocument *doc, const QColor &color);
    // Reapply a theme font without overwriting explicit code/monospace families.
    static void applyBaseFont(QTextDocument *doc, const QFont &font, qreal emojiScale = 0);
    static qreal messageEmojiScale(const QTextDocument *doc);
    static bool isSmiley(const QTextCharFormat &format);
    static bool isMonospace(const QTextCharFormat &format);
    // Subtle palette-relative backing for inline XEP-0393 code; do not recolor text.
    static void decorateInlineCode(QTextDocument *doc, const QColor &base, const QColor &text);
    // Character offsets refer to the original QTextDocument. Code excludes
    // the visible fence lines, and end is the exclusive end of the close fence.
    struct CodeBlock { int begin; int end; QString language; QString code; };
    static QList<CodeBlock> codeBlocks(const QTextDocument *doc);
    // A document as alternating prose (HTML) and fenced code (raw source).
    // Empty means the document must stay whole: no complete fence, or an inline
    // object that would not survive being split. Only images that the caller
    // reinstalls into every prose part are allowed, by their resource name.
    struct ContentPart {
        enum Kind { Prose, Code } kind = Prose;
        QString text;
        QString language;
    };
    static QList<ContentPart> splitCodeBlocks(const QTextDocument *doc, const QStringList &allowedInlineImages = {});
    // Apply syntax colors to fenced code within an existing shared QTextDocument.
    static void highlightCodeBlocks(QTextDocument *doc);
    static void ensureTextLayouted(QTextDocument *doc, int documentWidth, Qt::Alignment align = Qt::AlignLeft,
                                   Qt::LayoutDirection layoutDirection = Qt::LeftToRight, bool textWordWrap = true);
    static void setText(QTextDocument *doc, const QString &text, const ParsersMap &parsers = ParsersMap());
    static void insertIcon(QTextCursor &cursor, const QString &iconName, const QString &iconText);
    static void appendText(QTextDocument *doc, QTextCursor &cursor, const QString &text, bool append = true,
                           const ParsersMap &parsers = ParsersMap(), QTextCursor *inserted = nullptr);
    static void insertTextFragment(QTextDocument *doc, QTextCursor &cursor, const QString &text,
                                   const ParsersMap &parsers = ParsersMap(), QTextCursor *inserted = nullptr);
    static void addEmoticon(QTextEdit *textEdit, const QString &emoticon, const QString &iconName = {});
    static void setAllowedImageDirs(const QStringList &);

    static void markAutoForeground(QTextCursor cursor, const QColor &currentColor, int kind, const QVariant &data = {});
    static void recolorAutoForegrounds(QTextDocument                                               *doc,
                                       const std::function<QColor(int kind, const QVariant &data)> &resolveColor);

    static QString convertToPlainText(const QTextDocument *doc);

    static QTextCharFormat markerFormat(const QString &uniqueId);
    static void            insertMarker(QTextCursor &cursor, const QString &uniqueId);
    static QTextCursor     findMarker(const QTextCursor &cursor,
                                      const QString     &uniqueId); // will modify cursor to stay right after marker.

    struct Selection {
        int start, end;
    };
    static Selection saveSelection(QTextEdit *textEdit, QTextCursor &cursor);
    static void      restoreSelection(QTextEdit *textEdit, QTextCursor &cursor, Selection selection);
};
