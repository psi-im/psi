// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "iconset.h"
#include <QFile>

namespace DefaultIconset {
inline void addAlias(Iconset &icons, const QString &name, const PsiIcon &source)
{
    PsiIcon alias(source);
    alias.setName(name);
    icons.setIcon(name, alias);
}

// The profile dialog needs the system icons before client icons are registered.
inline bool loadSystem(Iconset &icons, const QString &shortName)
{
    if (!icons.load(QStringLiteral(":/iconsets/system/default")))
        return false;

    const auto addSvg = [&icons](const QString &name, const QString &path) {
        QFile file(path);
        PsiIcon icon;
        if (!file.open(QIODevice::ReadOnly)
            || !icon.loadFromData(QStringLiteral("image/svg+xml"), file.readAll(), false, true))
            return false;
        icon.setName(name);
        icons.setIcon(name, icon);
        return true;
    };

    // Cleaner requests the Psi+ mark even when running in Psi.
    const auto plusLogo = QStringLiteral("psi/psiplus_logo");
    if (!addSvg(plusLogo, QStringLiteral(":/iconsets/clients/default/psiplus.svg")))
        return false;
    if (shortName == QLatin1String("psi+")) {
        addAlias(icons, QStringLiteral("psi/main"), *icons.icon(plusLogo));
        return addSvg(QStringLiteral("psi/logo"), QStringLiteral(":/iconsets/system/default/psiplus/psilogo.svg"));
    }
    return addSvg(QStringLiteral("psi/main"), QStringLiteral(":/iconsets/clients/default/psi.svg"))
        && addSvg(QStringLiteral("psi/logo"), QStringLiteral(":/iconsets/system/default/psilogo.svg"));
}

// Preserve explicit theme overrides and share the main SVG renderer otherwise.
inline void addLegacyLogoAliases(Iconset &icons)
{
    const auto *main = icons.icon(QStringLiteral("psi/main"));
    if (!main)
        return;
    for (int size : { 16, 32, 48, 64, 128 }) {
        const auto name = QStringLiteral("psi/logo_%1").arg(size);
        if (!icons.icon(name))
            addAlias(icons, name, *main);
    }
}
} // namespace DefaultIconset
