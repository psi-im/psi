/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "psicolorscheme.h"
#include <QApplication>

// Keep the desktop's light/dark selection independent of the user's editable
// Base color. A platform palette change supersedes our last application palette.
class SchemePalette {
public:
    QPalette desktop() const
    {
        return active_ && QApplication::palette() == applied_ ? desktop_ : QApplication::palette();
    }

    // Qt can keep a light widget palette even when Windows requests dark apps.
    // Only supply built-in fallback colors for a mismatch, never save them.
    static QString widgetMode(const QString &mode, const QPalette &desktop, const QString &preferred)
    {
        if (!DesktopColorPalette::forced(mode) && DesktopColorPalette::forced(preferred)
            && DesktopColorPalette::name(desktop) != preferred)
            return preferred;
        return mode;
    }

    void clear()
    {
        if (!active_)
            return;
        active_ = false;
        if (QApplication::palette() == applied_)
            QApplication::setPalette(desktop_);
    }

    void apply(const PsiColorScheme::Colors &values, const QString &mode = {}, const QString &preferred = {})
    {
        const auto effective = widgetMode(mode, desktop(), preferred);
        if (!DesktopColorPalette::forced(effective) && !PsiColorScheme::hasInterface(values)) {
            clear();
            return;
        }
        desktop_             = desktop();
        const auto requested = PsiColorScheme::widgetPalette(values, effective).resolve(desktop_);
        // Style polish can change the palette. Compare both the request and
        // the actual result to avoid reapplying on our own palette events.
        if (active_ && QApplication::palette() == applied_ && requested == requested_)
            return;
        requested_ = requested;
        active_    = true;
        applied_   = requested;
        QApplication::setPalette(requested);
        applied_ = QApplication::palette();
    }

private:
    QPalette desktop_, applied_, requested_;
    bool     active_ = false;
};
