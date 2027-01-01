/*
 * psiapplication.h - subclass of QApplication to do some workarounds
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

#ifndef PSIAPPLICATION_H
#define PSIAPPLICATION_H

#include <QApplication>
#include <QTimer>
#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
#include <QAbstractNativeEventFilter>
#endif
#ifdef Q_OS_MACOS
#include <Carbon/Carbon.h>
#endif

class QEvent;

class PsiApplication : public QApplication
#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
    , private QAbstractNativeEventFilter
#endif
{
    Q_OBJECT
public:
    PsiApplication(int &argc, char **argv, bool GUIenabled = true);
    ~PsiApplication();
    // Empty when the platform palette itself determines the appearance.
    QString preferredColorMode() const;

#ifdef Q_OS_MACOS
    QStringList takeXmppLinks();
    bool macEventFilter(EventHandlerCallRef, EventRef);
#endif

signals:
#ifdef Q_OS_MACOS
    void xmppLinkReceived();
#endif
    void dockActivated();
    void applicationPaletteChanged();

protected:
    bool event(QEvent *event) override;

private:
#ifdef Q_OS_MACOS
    QStringList pendingXmppLinks_;
#endif
    void init(bool GUIenabled);
    void schedulePaletteNotification(bool afterSystemThemeChange = false);

#if defined(Q_OS_WIN) && QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    bool nativeEventFilter(const QByteArray &, void *, long *) override;
#else
    bool nativeEventFilter(const QByteArray &, void *, qintptr *) override;
#endif
    QString preferredColorMode_;
#endif
    QTimer paletteSettledTimer_;
    bool paletteChangeScheduled_ = false;
};

#endif // PSIAPPLICATION_H
