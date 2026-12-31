// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "iconset.h"

namespace DefaultIconset {
// Apply the application logo before the user's system iconset overrides.
inline bool loadSystem(Iconset &icons, const QString &shortName)
{
    if (!icons.load(QStringLiteral(":/iconsets/system/default")))
        return false;
    if (shortName == QLatin1String("psi+")) {
        Iconset logos;
        if (!logos.load(QStringLiteral(":/iconsets/system/default/psiplus")))
            return false;
        icons += logos;
    }
    return true;
}
} // namespace DefaultIconset
