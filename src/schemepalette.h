/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "psicolorscheme.h"
#include <QApplication>
#ifdef Q_OS_WIN
#include <QStyle>
#include <QToolTip>
#endif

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
        // A style change can reset the palette. Preserve any newer desktop colors.
        const bool restoreDesktop = QApplication::palette() == applied_;
        const auto restore = restoreDesktop ? desktop_ : QApplication::palette();
        active_ = false;
#ifdef Q_OS_WIN
        if (!nativeStyle_.isEmpty()) {
            if (QApplication::style()->objectName() == QLatin1String("fusion"))
                QApplication::setStyle(nativeStyle_);
            nativeStyle_.clear();
        }
#endif
        if (restoreDesktop || QApplication::palette() != restore)
            QApplication::setPalette(restore);
#ifdef Q_OS_WIN
        if (QToolTip::palette() != desktopToolTip_)
            QToolTip::setPalette(desktopToolTip_);
#endif
    }

    void apply(const PsiColorScheme::Colors &values, const QString &mode = {}, const QString &preferred = {})
    {
        const auto effective = widgetMode(mode, desktop(), preferred);
        if (!DesktopColorPalette::forced(effective) && !PsiColorScheme::hasInterface(values)) {
            clear();
            return;
        }
        desktop_ = desktop();
#ifdef Q_OS_WIN
        // Native Windows styles paint some controls with system brushes even
        // when the application supplies its own background and text colors.
        if (!active_) {
            desktopToolTip_ = QToolTip::palette();
            const auto style = QApplication::style()->objectName();
            if ((style == QLatin1String("windows11") || style == QLatin1String("windowsvista")
                 || style == QLatin1String("windows")) && QApplication::setStyle(QStringLiteral("Fusion")))
                nativeStyle_ = style;
        }
#endif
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
#ifdef Q_OS_WIN
        // Windows can retain a separate system palette for QTipLabel even under Fusion.
        if (QToolTip::palette() != applied_)
            QToolTip::setPalette(applied_);
#endif
    }

private:
#ifdef Q_OS_WIN
    QString  nativeStyle_;
    QPalette desktopToolTip_;
#endif
    QPalette desktop_, applied_, requested_;
    bool     active_ = false;
};
