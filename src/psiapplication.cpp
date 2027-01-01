/*
 * psiapplication.cpp - subclass of QApplication to do some workarounds
 * Copyright (C) 2003  Michail Pishchagin
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "psiapplication.h"

#ifdef Q_OS_MACOS
#include "CocoaUtilities/CocoaTrayClick.h"
#endif
#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
#include <qt_windows.h>
#endif

#ifdef Q_OS_MACOS
#include <Carbon/Carbon.h>
#include <QFileOpenEvent>
#include <QUrl>
#include <utility>
#endif
#include <QEvent>
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#include <QStyleHints>
#endif
#include <QSessionManager>
#include <QTimer>

#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
static QString windowsAppMode()
{
    // Do not substitute a normal app theme for a high-contrast system palette.
    HIGHCONTRASTW contrast {};
    contrast.cbSize = sizeof(contrast);
    if (!SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0)
        || (contrast.dwFlags & HCF_HIGHCONTRASTON))
        return {};

    DWORD light = 0;
    DWORD size  = sizeof(light);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) != ERROR_SUCCESS
        || light > 1)
        return {};
    return light ? QStringLiteral("light") : QStringLiteral("dark");
}

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
bool PsiApplication::nativeEventFilter(const QByteArray &type, void *message, long *)
#else
bool PsiApplication::nativeEventFilter(const QByteArray &type, void *message, qintptr *)
#endif
{
    if (type == "windows_generic_MSG" && message) {
        const auto id = static_cast<MSG *>(message)->message;
        if (id == WM_SETTINGCHANGE || id == WM_THEMECHANGED)
            schedulePaletteNotification(true);
    }
    return false;
}
#endif

//----------------------------------------------------------------------------
// PsiApplication
//----------------------------------------------------------------------------

PsiApplication::PsiApplication(int &argc, char **argv, bool GUIenabled) : QApplication(argc, argv, GUIenabled)
{
    init(GUIenabled);
#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
    preferredColorMode_ = windowsAppMode();
    installNativeEventFilter(this);
#endif
    paletteSettledTimer_.setSingleShot(true);
    paletteSettledTimer_.setInterval(250);
    connect(&paletteSettledTimer_, &QTimer::timeout, this, [this] { schedulePaletteNotification(); });
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    // A system's automatic dusk/dawn switch can report a new color scheme
    // before Qt has installed its corresponding application palette. This
    // signal complements (rather than replaces) ApplicationPaletteChange.
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this,
            [this](Qt::ColorScheme) { schedulePaletteNotification(true); });
#endif
#ifdef Q_OS_MACOS
    connect(CocoaTrayClick::instance(), SIGNAL(trayClicked()), this, SIGNAL(dockActivated()));
#endif
}

PsiApplication::~PsiApplication()
{
#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
    removeNativeEventFilter(this);
#endif
}

QString PsiApplication::preferredColorMode() const
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    // Read the current hint after the queued notification, even if Qt kept our custom palette.
    const auto scheme = QGuiApplication::styleHints()->colorScheme();
    if (scheme == Qt::ColorScheme::Dark)
        return QStringLiteral("dark");
    if (scheme == Qt::ColorScheme::Light)
        return QStringLiteral("light");
#elif defined(Q_OS_WIN)
    return preferredColorMode_;
#endif
    return {};
}

bool PsiApplication::event(QEvent *event)
{
#ifdef Q_OS_MACOS
    if (event->type() == QEvent::FileOpen) {
        const auto url = static_cast<QFileOpenEvent *>(event)->url();
        if (url.isValid() && url.scheme() == QLatin1String("xmpp")) {
            // Launch Services can deliver the first link before a profile is ready.
            pendingXmppLinks_.append(url.toString(QUrl::FullyEncoded));
            emit xmppLinkReceived();
            return true;
        }
    }
#endif
    const bool handled = QApplication::event(event);
    if (event->type() == QEvent::ApplicationPaletteChange) {
        schedulePaletteNotification();
    } else if (event->type() == QEvent::ThemeChange) {
        // Some platforms deliver ThemeChange without a matching
        // ApplicationPaletteChange (or deliver the palette change later).
        schedulePaletteNotification(true);
    }
    return handled;
}

void PsiApplication::schedulePaletteNotification(bool afterSystemThemeChange)
{
    if (!paletteChangeScheduled_) {
        paletteChangeScheduled_ = true;
        QTimer::singleShot(0, this, [this] {
            paletteChangeScheduled_ = false;
#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
            preferredColorMode_ = windowsAppMode();
#endif
            emit applicationPaletteChanged();
        });
    }
    if (afterSystemThemeChange) {
        // Qt documents that colorSchemeChanged can precede the new palette.
        // Restarting this one-shot timer coalesces rapid platform events and
        // reapplies custom UI colors after the palette/style has settled.
        paletteSettledTimer_.start();
    }
}

void PsiApplication::init(bool GUIenabled)
{
    Q_UNUSED(GUIenabled);
#ifdef Q_OS_MACOS
    setAttribute(Qt::AA_DontShowIconsInMenus, true);
#endif
}

#ifdef Q_OS_MACOS
QStringList PsiApplication::takeXmppLinks() { return std::exchange(pendingXmppLinks_, QStringList()); }

bool PsiApplication::macEventFilter(EventHandlerCallRef, EventRef inEvent)
{
    UInt32 eclass = GetEventClass(inEvent);
    int    etype  = GetEventKind(inEvent);
    if (eclass == 'eppc' && etype == kEventAppleEvent) {
        dockActivated();
    }
    return false;
}
#endif
