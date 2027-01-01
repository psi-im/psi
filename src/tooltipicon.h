// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "iconset.h"
#include "widgets/EmojiSupport.h"
#include "widgets/emojiregistry.h"
#include <QFont>
#include <QFontMetrics>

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
} // namespace TooltipIcon
