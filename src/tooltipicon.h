// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "iconset.h"
#include "widgets/EmojiSupport.h"
#include "widgets/emojiregistry.h"
#include <QBuffer>
#include <QFont>
#include <QFontInfo>
#include <QFontMetrics>
#include <QImage>

namespace TooltipIcon {
// A pack may supply a single emoji as its text alternative. Keep the
// artwork for SVG overrides, ordinary aliases and missing font glyphs.
inline QString tag(const QString &name)
{
    const auto *icon = IconsetFactory::iconPtr(name);
    if (icon && !icon->isVector()) {
        const auto text = icon->defaultText();
        const auto code = text.toUcs4();
        if ((code.size() == 1 || (code.size() == 2 && code.at(1) == 0xfe0f))
            && EmojiRegistry::instance().isEmoji(text)
            && QFontMetrics(QFont(EmojiSupport::platformFamily())).inFontUcs4(code.first())) {
            return QStringLiteral(R"(<icon text="%1" type="smiley">)").arg(text);
        }
    }
    return QStringLiteral(R"(<icon name="%1">)").arg(name.toHtmlEscaped());
}

// Qt 5 can collapse a wrappable icon column to one pixel when the adjacent
// text determines the table width. Keep the icon and its trailing space together.
inline QString detailTable(const QString &iconName, const QString &detailsHtml)
{
    return QStringLiteral("<table cellspacing='0'><tr><td style='white-space:pre'>%1 </td><td>%2</td></tr></table>")
        .arg(tag(iconName), detailsHtml);
}

// Keep the named SVG for normal status icons. A transport or contact can
// override the same name with different artwork, so embed that frame.
inline QString statusTag(const PsiIcon &icon, const QFont &font)
{
    if (IconsetFactory::iconPtr(icon.name()) == &icon)
        return QStringLiteral(R"(<icon name="%1">)").arg(icon.name().toHtmlEscaped());

    const int side = qRound(QFontInfo(font).pixelSize() * EmojiSupport::InlineScale);
    auto image = icon.image(QSize(side, side));
    if (image.width() > side || image.height() > side)
        image = image.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QBuffer buffer;
    if (!image.save(&buffer, "PNG"))
        return {};
    return QStringLiteral(R"(<img src="data:image/png;base64,%1" style="vertical-align:bottom" alt=""/>)")
        .arg(QString::fromLatin1(buffer.data().toBase64()));
}
} // namespace TooltipIcon
