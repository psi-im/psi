#ifndef PSI_MUCROOMADDRESS_H
#define PSI_MUCROOMADDRESS_H

#include "iris/xmpp_jid.h"
#include <QUrl>
#include <QUrlQuery>

struct MucRoomAddress {
    XMPP::Jid jid;
    QString   password;

    static MucRoomAddress parse(const QString &input)
    {
        QString address = input.trimmed();
        QString password;
        if (address.startsWith(QLatin1String("xmpp:"), Qt::CaseInsensitive)) {
            const QUrl uri(address, QUrl::StrictMode);
            // The dialog already has an explicit sending identity.
            if (!uri.isValid() || !uri.authority().isEmpty() || uri.hasFragment())
                return {};
            QUrlQuery query;
            query.setQueryDelimiters('=', ';');
            query.setQuery(uri.query(QUrl::FullyEncoded));
            if (uri.hasQuery() && query.queryItems().value(0).first != QLatin1String("join"))
                return {};
            password = query.queryItemValue(QStringLiteral("password"), QUrl::FullyDecoded);
            address  = uri.path(QUrl::FullyDecoded);
        }
        const XMPP::Jid jid(address);
        if (!jid.isValid() || jid.node().isEmpty() || jid.domain().isEmpty()
            || jid.domain().contains(' ') || jid.domain().contains('@') || jid.domain().contains('?') || jid.domain().contains('#'))
            return {};
        return { jid, password };
    }
};

#endif
