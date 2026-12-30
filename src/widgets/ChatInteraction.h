/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QVariant>
#include <QWidget>

namespace ChatInteraction {
inline constexpr char OpenLinksOnClick[] = "openChatLinksOnClick";

// Resolve the current timeline setting at release, including for nested reply
// previews. Standalone widgets use their default behavior.
inline bool enabled(const QWidget *widget, const char *property, bool fallback)
{
    for (auto *parent = widget->parentWidget(); parent; parent = parent->parentWidget()) {
        const auto policy = parent->property(property);
        if (policy.isValid())
            return policy.toBool();
        if (parent->isWindow())
            break;
    }
    return fallback;
}
}
