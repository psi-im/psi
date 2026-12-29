/*
 * urlobject.h - helper class for handling links
 * Copyright (C) 2003-2006  Michail Pishchagin
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#ifndef URLOBJECT_H
#define URLOBJECT_H

#include <QObject>
#include <QUrl>

class QMenu;

// TODO: This class should be further refactored into more modular system.
// It should allow registering/unregistering of QRegularExpressions corresponding to
// different actions. Also class's base API should be made public.
//
// Examples of future use:
// URLObject::getInstance()::registerAction(QRegularExpression("^http:\/\/"), act_open_browser);

class URLObject : public QObject {
    Q_OBJECT

protected:
    URLObject();

public:
    static URLObject *getInstance();
    QMenu            *createPopupMenu(const QString &lnk);

    void popupAction(QString lnk);

    // Keep the scheme and parameters when copying a link. A separate action
    // copies just the target, without the account authority or the query.
    static QString targetAddress(const QString &link)
    {
        const QUrl url(link);
        const auto scheme = url.scheme();
        if (!url.isValid() || (scheme != QLatin1String("xmpp") && scheme != QLatin1String("jid")
            && scheme != QLatin1String("jabber") && scheme != QLatin1String("x-psi-atstyle")
            && scheme != QLatin1String("mailto")))
            return {};
        auto address = url.path(QUrl::FullyDecoded);
        if (address.startsWith('/'))
            address.remove(0, 1);
        if (address.isEmpty())
            address = url.authority();
        return address.contains('\r') || address.contains('\n') ? QString() : address;
    }

signals:
    void openURL(QString);

public:
    class Private;

private:
    Private *d;
};

#endif // URLOBJECT_H
