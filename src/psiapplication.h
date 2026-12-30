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
#ifdef Q_OS_WIN
#include <QAbstractNativeEventFilter>
#endif
#ifdef Q_OS_MACOS
#include <Carbon/Carbon.h>
#endif

class QEvent;

class PsiApplication : public QApplication
#ifdef Q_OS_WIN
    , private QAbstractNativeEventFilter
#endif
{
    Q_OBJECT
public:
    PsiApplication(int &argc, char **argv, bool GUIenabled = true);
    ~PsiApplication();
    // Empty when the platform palette itself determines the appearance.
    QString preferredColorMode() const { return preferredColorMode_; }

#ifdef Q_OS_MACOS
    bool macEventFilter(EventHandlerCallRef, EventRef);
#endif

signals:
    void dockActivated();
    void applicationPaletteChanged();

protected:
    bool event(QEvent *event) override;

private:
    void init(bool GUIenabled);
    void schedulePaletteNotification(bool afterSystemThemeChange = false);

#ifdef Q_OS_WIN
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    bool nativeEventFilter(const QByteArray &, void *, long *) override;
#else
    bool nativeEventFilter(const QByteArray &, void *, qintptr *) override;
#endif
#endif
    QString preferredColorMode_;
    QTimer paletteSettledTimer_;
    bool paletteChangeScheduled_ = false;
};

#endif // PSIAPPLICATION_H
