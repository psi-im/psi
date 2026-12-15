// SPDX-License-Identifier: GPL-2.0-or-later
// Independent OTR v3 oracle: no QCA-OTR encoder, decoder or session state.
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QTimer>
#include <iris/xmpp_client.h>
#include <iris/xmpp_message.h>
#include <qca-otr/negotiation.h>
#include <memory>
extern "C" {
#include <libotr/auth.h>
#include <libotr/context.h>
#include <libotr/privkey.h>
#include <libotr/proto.h>
#include <libotr/tlv.h>
#include <libotr/instag.h>
#include <libotr/message.h>
#include <libotr/userstate.h>
}

namespace {
constexpr const char *Account = "user02@localhost";
constexpr const char *Remote = "user01@localhost";
constexpr const char *Protocol = "xmpp";
// Legacy OTR transports authenticated HTML, not XEP-0364 literal text.
constexpr const char *Response = "OTR response &lt;b&gt;literal&lt;/b&gt; <b>legacy formatted</b>";

class Peer {
public:
    XMPP::Client &client;
    QCoreApplication &app;
    QTemporaryDir directory;
    OtrlUserState state = otrl_userstate_create();
    OtrlMessageAppOps ops {};
    XMPP::Jid destination;
    bool secure = false;
    bool incoming = qEnvironmentVariableIsSet("PSI_UI_OTR_INCOMING_TEST");
    bool initiated = false;
    bool firstReply = false;
    int received = 0;

    Peer(XMPP::Client &c, QCoreApplication &a) : client(c), app(a)
    {
        ops.policy = [](void *, ConnContext *) -> OtrlPolicy { return OTRL_POLICY_ALLOW_V3; };
        ops.is_logged_in = [](void *, const char *, const char *, const char *) { return 1; };
        ops.inject_message = [](void *data, const char *, const char *, const char *, const char *body) {
            static_cast<Peer *>(data)->send(body);
        };
        ops.gone_secure = [](void *data, ConnContext *) { static_cast<Peer *>(data)->secure = true; };
        ops.handle_msg_event = [](void *data, OtrlMessageEvent event, ConnContext *, const char *, gcry_error_t error) {
            if (event == OTRL_MSGEVENT_RCVDMSG_UNREADABLE || event == OTRL_MSGEVENT_RCVDMSG_MALFORMED
                || event == OTRL_MSGEVENT_RCVDMSG_NOT_IN_PRIVATE) {
                qCritical("LIBOTR-PEER: message event=%d error=%d", int(event), int(error));
                static_cast<Peer *>(data)->fail("libotr rejected an OTR message");
            }
        };
    }
    ~Peer() { if (state) otrl_userstate_free(state); }

    bool initialize()
    {
        if (!state || !directory.isValid())
            return false;
        const auto key = QFile::encodeName(directory.filePath("private.key"));
        const auto tag = QFile::encodeName(directory.filePath("instance.tag"));
        return !otrl_privkey_generate(state, key.constData(), Account, Protocol)
            && !otrl_instag_generate(state, tag.constData(), Account, Protocol);
    }
    void fail(const char *why)
    {
        qCritical("LIBOTR-PEER: %s", why);
        app.exit(3);
    }
    void send(const char *body)
    {
        if (!body || destination.isEmpty()) {
            fail("Missing outbound body or recipient");
            return;
        }
        XMPP::Message message(destination);
        message.setType(XMPP::Message::Type::Chat);
        message.setId(client.genUniqueId());
        message.setBody(QString::fromUtf8(body));
        client.sendMessage(message);
    }
    void reply(const char *body)
    {
        char *encrypted = nullptr;
        ConnContext *context = nullptr;
        const auto error = otrl_message_sending(state, &ops, this, Account, Protocol, Remote,
                                                OTRL_INSTAG_BEST, body, nullptr, &encrypted,
                                                OTRL_FRAGMENT_SEND_SKIP, &context, nullptr, nullptr);
        if (error || !encrypted || !context || context->msgstate != OTRL_MSGSTATE_ENCRYPTED
            || !QByteArray(encrypted).startsWith("?OTR:")) {
            if (encrypted)
                otrl_message_free(encrypted);
            fail("Could not encrypt reply");
            return;
        }
        send(encrypted);
        otrl_message_free(encrypted);
    }
    void receive(const XMPP::Message &message)
    {
        if (message.rtt()) {
            fail("Unencrypted RTT reached the libotr peer");
            return;
        }
        if (message.body().isEmpty())
            return;
        if (message.from().bare() != QString::fromLatin1(Remote))
            return;
        destination = message.from();
        const auto wire = message.body().toUtf8();
        if (incoming && !initiated && wire.startsWith("serverless-otr-start")) {
            if (qEnvironmentVariableIsSet("PSI_UI_TEST_OTR_DISCOVERY")) {
                if (!QcaOtr::Negotiation::whitespaceBestVersion(wire)) {
                    fail("Legacy peer did not receive the OTR discovery indication");
                    return;
                }
                qInfo("PEER-OTR-DISCOVERY-OK");
            }
            initiated = true;
            send("?OTRv3?");
            return;
        }
        char *plain = nullptr;
        OtrlTLV *tlvs = nullptr;
        ConnContext *context = nullptr;
        const int internal = otrl_message_receiving(state, &ops, this, Account, Protocol, Remote,
                                                    wire.constData(), &plain, &tlvs, &context, nullptr, nullptr);
        const QByteArray decoded = plain ? QByteArray(plain) : QByteArray();
        if (plain)
            otrl_message_free(plain);
        if (tlvs)
            otrl_tlv_free(tlvs);
        if (incoming && secure && !firstReply) {
            firstReply = true;
            qInfo("PEER-OTR-AUTHENTICATED: libotr initiated the session");
            reply(Response);
        }
        if (internal)
            return;
        if (!secure || !context || context->msgstate != OTRL_MSGSTATE_ENCRYPTED
            || !wire.startsWith("?OTR:") || wire.contains("serverless-ui-test")) {
            fail("Received unprotected or unreadable OTR payload");
            return;
        }
        const auto expected = received == 0 ? QByteArray("serverless-ui-test")
                                             : QByteArray("serverless-ui-test-queued");
        const int count = incoming ? 1 : 2;
        if (decoded != expected || received >= count) {
            fail("Unexpected decrypted message or duplicate");
            return;
        }
        if (++received == count) {
            reply(incoming ? "OTR reply accepted" : Response);
            qInfo("PEER-OTR-MESSAGE-OK");
        }
    }
};
}

bool setupLibotrPeer(XMPP::Client &client, QCoreApplication &app)
{
    OTRL_INIT;
    auto peer = std::make_shared<Peer>(client, app);
    if (!peer->initialize())
        return false;
    QObject::connect(&client, &XMPP::Client::messageReceived, &app,
                     [peer](const XMPP::Message &message) { peer->receive(message); });
    return true;
}
