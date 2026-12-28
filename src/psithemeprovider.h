/*
 * psithemeprovider.h - kinda adapter for set of themes
 * Copyright (C) 2010-2017  Sergey Ilinykh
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

#ifndef PSITHEMEPROVIDER_H
#define PSITHEMEPROVIDER_H

#include "theme.h"

#include <QFuture>

class PsiCon;
class OptionsTab;

class PsiThemeProvider : public QObject {
    Q_OBJECT

    PsiCon *_psi;

public:
    enum LoadRestult { LoadNotStarted, LoadSuccess, LoadFailure, LoadInProgress };

    PsiThemeProvider(PsiCon *parent);

    inline PsiCon *psi() const { return _psi; }

    virtual const char       *type() const                                                = 0;
    virtual Theme             theme(const QString &id)                                    = 0; // make new theme
    virtual const QStringList themeIds() const                                            = 0;
    virtual LoadRestult       loadCurrent()                                               = 0;
    virtual void              unloadCurrent()                                             = 0;
    virtual void              cancelCurrentLoading()                                      = 0;
    virtual Theme             current() const                                             = 0;
    virtual void              setCurrentTheme(const QString &, const QString &style = {}) = 0;

    // Optional embedded settings page. The theme picker owns its Apply/Restore cycle.
    virtual OptionsTab *themeOptions(const QString &, QObject *) const { return nullptr; }

    virtual bool threadedLoading() const;
    virtual int  screenshotWidth() const;

    virtual QString optionsName() const        = 0;
    virtual QString optionsDescription() const = 0;

    static QString themePath(const QString &name);

signals:
    void themeChanged();
    // Dynamic providers emit after all outstanding theme loads have settled.
    void themeListChanged();
    void currentLoadFailed(); // loading of the current therme has failed
};

#endif // PSITHEMEPROVIDER_H
