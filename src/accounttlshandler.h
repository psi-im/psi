// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <iris/xmpp.h>
#include <memory>

#if defined(IRIS_HAS_XMPP_TLS_IDENTITY) && QCA_VERSION >= QCA_VERSION_CHECK(3, 5, 4)
// Both a new ClientStream and an in-place SM reconnect enter startClient().
// Keep only the latest ticket, scoped to this account's current settings.
class AccountTLSHandler final : public XMPP::QCATLSHandler {
public:
    explicit AccountTLSHandler(QCA::TLS *client, const std::shared_ptr<QCA::TLSSession> &session) :
        QCATLSHandler(client), ticket(session)
    {
        connect(client, &QCA::TLS::sessionTicketReceived, this, [this] {
            // A user-approved certificate exception is not a verified identity.
            if (auto saved = ticket.lock(); saved && peerIdentityValid())
                *saved = tls()->session();
        });
    }

    void startClient(const QString &host) override
    {
        // QCA checks the service name, ALPN and current trust store again.
        // Consume the offer even if the server chooses a full handshake.
        if (auto saved = ticket.lock(); saved && !saved->isNull()) {
            tls()->setSession(*saved);
            *saved = QCA::TLSSession();
        }
        QCATLSHandler::startClient(host);
    }

private:
    std::weak_ptr<QCA::TLSSession> ticket;
};
#endif
