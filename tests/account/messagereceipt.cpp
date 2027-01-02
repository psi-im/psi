// SPDX-License-Identifier: GPL-2.0-or-later
#include "accountincomingmessage.h"
#include "accountoutgoingmessage.h"
#include "conferencebookmark.h"
#include "mucmanager.h"
#include "pluginmethodadapter.h"
#include "recordingstream.h"
#include "selfchatecho.h"

#include <QCryptographicHash>

#include <QHash>
#include <QPointer>
#include <QTest>
#include <QTimer>
#include <QtCrypto>
#include <iris/xmpp.h>
#include <iris/xmpp_client.h>
#include <iris/xmpp_clientstream.h>
#include <iris/xmpp_forwarding.h>
#include <iris/xmpp_task.h>
#include <iris/xmpp_reference.h>
#include <iris/xmpp_status.h>

using namespace XMPP;

class RecordingMethod final : public EncryptionMethod {
public:
    QString           methodId;
    bool              asynchronous = false;
    bool              fail         = false;
    int               starts       = 0;
    EncryptionContext lastContext;
    QDomElement       plaintext;
    Capabilities      methodCapabilities = XmppStanza;

    explicit RecordingMethod(const QString &id) : methodId(id) { }
    QString      id() const override { return methodId; }
    QString      name() const override { return methodId; }
    Capabilities capabilities() const override { return methodCapabilities; }
    Features     features() const override { return {}; }
    bool         canDecrypt(const QDomElement &) const override { return false; }

    class Session final : public EncryptedSession {
    public:
        Session(RecordingMethod *method, const EncryptionContext &context) :
            EncryptedSession(method->id(), context), method(method)
        {
        }
        EncryptionJob *doEncrypt(const QDomElement &stanza, const EncryptionContext &operation) override
        {
            method->lastContext = operation;
            method->plaintext = stanza.cloneNode(true).toElement();
            auto *job         = new EncryptionJob(this);
            auto  complete    = [job, stanza, fail = method->fail] {
                if (fail) {
                    job->fail(EncryptionJob::Error::NetworkError, "Controlled encryption failure");
                    return;
                }
                QDomDocument doc;
                auto         message = doc.createElement("message");
                message.setAttribute("to", stanza.attribute("to"));
                message.appendChild(doc.createElementNS("urn:psi:test:encryption", "encrypted"));
                job->complete(message);
            };
            if (method->asynchronous)
                QTimer::singleShot(0, job, complete);
            else
                complete();
            return job;
        }

    private:
        RecordingMethod *method;
    };

    EncryptedSession *startSession(Capabilities, const EncryptionContext &context) override
    {
        ++starts;
        lastContext = context;
        return new Session(this, context);
    }
};

// Test-only pre-shared-key AEAD provider, through the actual plugin adapter.
// The envelope is intentionally not an interoperable XMPP encryption profile.
class AeadPlugin : public EncryptionMethodProvider {
public:
    explicit AeadPlugin(const QCA::SymmetricKey &key, bool full) : key_(key), full_(full) { }
    QString id() const override { return full_ ? QStringLiteral("test-aead-full") : QStringLiteral("test-aead-body"); }
    QString name() const override { return id(); }
    Capabilities capabilities() const override { return XmppStanza | (full_ ? FullContent : TextBodyOnly); }
    QStringList features() const override { return {}; }
    bool canDecrypt(int, const QDomElement &stanza) const override { return !payload(stanza).isEmpty(); }
    bool fullContentAvailable(int account, const QString &peer) const override
    {
        return full_ && account == 7 && peer.endsWith(QStringLiteral("/device"));
    }
    QString stanzaFingerprint(int, const QDomElement &stanza) const override
    {
        const auto data = payload(stanza);
        return data.isEmpty() ? QString() : QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
    }
    bool lastRequired = false;
    int encryptions = 0;
    bool claimFull = false;

private:
    QString wireNamespace() const
    {
        return full_ ? QStringLiteral("urn:psi:test:aead:full") : QStringLiteral("urn:psi:test:aead:body");
    }
    QByteArray payload(const QDomElement &stanza) const
    {
        const auto encrypted = stanza.firstChildElement(QStringLiteral("encrypted"));
        if (encrypted.namespaceURI() != wireNamespace())
            return {};
        return QByteArray::fromBase64(encrypted.text().toLatin1());
    }
    class Session final : public EncryptionMethodProvider::Session {
    public:
        explicit Session(AeadPlugin *plugin) : plugin_(plugin) { }
        void encryptStanza(const QDomElement &stanza, const Context &operation, QObject *, Completion done) override
        {
            ++plugin_->encryptions;
            plugin_->lastRequired = operation.requireFullContent;
            Result result;
            if (operation.requireFullContent && !plugin_->full_) {
                result.error = Error::Unsupported;
                done(std::move(result));
                return;
            }
            QDomDocument doc;
            doc.appendChild(doc.importNode(stanza, plugin_->full_));
            if (!plugin_->full_) {
                const auto body = stanza.firstChildElement(QStringLiteral("body"));
                if (!body.isNull())
                    doc.documentElement().appendChild(doc.importNode(body, true));
            }
            const QCA::InitializationVector iv(12);
            QCA::Cipher cipher(QStringLiteral("aes256"), QCA::Cipher::GCM, QCA::Cipher::NoPadding, QCA::Encode,
                               plugin_->key_, iv, QCA::AuthTag(16));
            const auto ciphertext = cipher.process(QCA::SecureArray(doc.toByteArray(-1)));
            if (!cipher.ok()) {
                result.error = Error::CryptoError;
                done(std::move(result));
                return;
            }
            QDomDocument outer;
            auto message = outer.importNode(stanza, false).toElement();
            outer.appendChild(message);
            auto encrypted = outer.createElementNS(plugin_->wireNamespace(), QStringLiteral("encrypted"));
            encrypted.appendChild(outer.createTextNode(QString::fromLatin1(
                (iv.toByteArray() + ciphertext.toByteArray() + cipher.tag().toByteArray()).toBase64())));
            message.appendChild(encrypted);
            result.success = true;
            result.stanza = message;
            result.metadata.ciphertextFingerprint = plugin_->stanzaFingerprint(7, message);
            done(std::move(result));
        }
        void decryptStanza(const QDomElement &stanza, const Context &, QObject *, Completion done) override
        {
            Result result;
            const auto wire = plugin_->payload(stanza);
            if (wire.size() <= 28) {
                result.error = Error::InvalidInput;
                done(std::move(result));
                return;
            }
            QCA::Cipher cipher(QStringLiteral("aes256"), QCA::Cipher::GCM, QCA::Cipher::NoPadding, QCA::Decode,
                               plugin_->key_, QCA::InitializationVector(wire.left(12)), QCA::AuthTag(wire.right(16)));
            const auto plain = cipher.process(QCA::SecureArray(wire.mid(12, wire.size() - 28)));
            QDomDocument doc;
            if (!cipher.ok() || !doc.setContent(plain.toByteArray(), true)) {
                result.error = Error::AuthenticationFailed;
                done(std::move(result));
                return;
            }
            result.success = true;
            result.stanza = doc.documentElement();
            if (!plugin_->full_) {
                // Simulate a body-only provider retaining unrelated outer extensions.
                const auto outerRtt = stanza.firstChildElement(QStringLiteral("rtt"));
                if (!outerRtt.isNull())
                    result.stanza.appendChild(doc.importNode(outerRtt, true));
            }
            // Even an erroneous claim by a body-only provider must not grant
            // authentication to extension elements.
            result.metadata.fullContentAuthenticated = plugin_->full_ || plugin_->claimFull;
            result.metadata.ciphertextFingerprint = plugin_->stanzaFingerprint(7, stanza);
            result.metadata.sender = result.stanza.attribute(QStringLiteral("from"));
            done(std::move(result));
        }
    private:
        AeadPlugin *plugin_;
    };
    Session *startSession(int, const Context &) override { return new Session(this); }
    QCA::SymmetricKey key_;
    bool full_;
};

class RoutedPlugin final : public QObject, public AeadPlugin, public EncryptionRoutingProvider {
    Q_OBJECT
    Q_INTERFACES(EncryptionRoutingProvider)
public:
    explicit RoutedPlugin(const QCA::SymmetricKey &key) : AeadPlugin(key, true) { }
    Peer routedMessagePeer(int account, const QString &address, const QString &) const override
    {
        return account == 7 && address == QLatin1String("room@example.test/nick") ? Peer::Identity : Peer::Reject;
    }
    bool canCoalesceLiveMessage(int account, const QDomElement &xml) const override
    {
        return account == 7 && canDecrypt(account, xml);
    }
};

struct Fixture {
    NoNetworkConnector connector;
    RecordingStream    stream { &connector };
    Client             client;
    QHash<QString, QPointer<EncryptedSession>> sessions;
    explicit Fixture(const QString &user = QStringLiteral("alice"))
    {
        client.start("example.test", user, {}, "device");
        client.setIncomingEncryptedStanzaHandler([this](const QDomElement &stanza, const QString &methodId,
                                                        const EncryptionContext         &operation,
                                                        Client::EncryptionSessionPurpose purpose) -> EncryptionJob * {
            const Jid from(stanza.attribute(QStringLiteral("from")));
            const Jid to(stanza.attribute(QStringLiteral("to")));
            const Jid peer
                = purpose == Client::EncryptionSessionPurpose::Carbon && from.bare() == client.jid().bare() ? to : from;
            if (!peer.isValid())
                return nullptr;
            const auto key     = methodId + QLatin1Char('\n') + peer.full();
            auto      *session = sessions.value(key).data();
            if (!session || session->isClosing()) {
                EncryptionContext context;
                context.recipients = { peer };
                session = client.encryptionManager()->startSession(methodId, EncryptionMethod::XmppStanza, context);
                if (!session)
                    return nullptr;
                sessions.insert(key, session);
            }
            return session->decrypt(stanza, operation);
        });
        client.connectToServer(&stream, Jid(user + QStringLiteral("@example.test/device")));
    }
    ~Fixture()
    {
        client.setIncomingEncryptedStanzaHandler({});
        for (auto session : std::as_const(sessions))
            if (session)
                session->close();
    }
    Message request() const
    {
        Message message(Jid("alice@example.test/device"));
        message.setFrom(Jid("bob@example.test/plain-client"));
        message.setId("original-id");
        message.setBody("SIMS attachment");
        message.setMessageReceipt(ReceiptRequest);
        return message;
    }
};

class MessageReceiptTest : public QObject {
    Q_OBJECT
private slots:
    void selfChatEchoRequiresKnownIdAndExactSendingResource()
    {
        QDomDocument doc;
        auto stanza = doc.createElement(QStringLiteral("message"));
        QVERIFY(SelfChatEcho::isDirectMessage(stanza));
        stanza.setAttribute(QStringLiteral("type"), QStringLiteral("chat"));
        QVERIFY(SelfChatEcho::isDirectMessage(stanza));
        stanza.setAttribute(QStringLiteral("type"), QStringLiteral("error"));
        QVERIFY(!SelfChatEcho::isDirectMessage(stanza));
        stanza.setAttribute(QStringLiteral("type"), QStringLiteral("groupchat"));
        QVERIFY(!SelfChatEcho::isDirectMessage(stanza));
        QVERIFY(!SelfChatEcho::isDirectMessage(doc.createElement(QStringLiteral("iq"))));

        SelfChatEcho echoes;
        const Jid desktop("me@example.org/desktop"), phone("me@example.org/phone"), self("me@example.org");
        const Jid peer("peer@example.org");
        const auto id = QStringLiteral("local-id");
        echoes.remember(desktop, peer, id);
        QVERIFY(!echoes.matches(desktop, self, id));
        echoes.remember(desktop, self, {});
        QVERIFY(!echoes.matches(desktop, self, {}));
        echoes.remember(desktop, self, id);
        QVERIFY(echoes.matches(desktop, self, id));
        QVERIFY(echoes.matches(desktop, desktop, id));
        QVERIFY(!echoes.matches(phone, self, id));
        QVERIFY(!echoes.matches(self, self, id));
        QVERIFY(!echoes.matches(desktop, peer, id));
        QVERIFY(!echoes.matches(desktop, self, QStringLiteral("other-id")));
    }

    void siblingSelfChatIdentityAndDelivery()
    {
        const Jid desktop("me@example.org/desktop"), phone("me@example.org/phone"), self("me@example.org");
        QVERIFY(SelfChatEcho::sibling(desktop, phone, self, false));
        QVERIFY(SelfChatEcho::sibling(desktop, phone, {}, true));
        QVERIFY(!SelfChatEcho::sibling(desktop, phone, {}, false));
        QVERIFY(!SelfChatEcho::sibling(desktop, phone, Jid("other@example.org"), false));
        QVERIFY(!SelfChatEcho::sibling(desktop, desktop, self, true));
        QVERIFY(!SelfChatEcho::sibling(desktop, self, self, true));
        SelfChatEcho echoes;
        const auto id = QStringLiteral("client-id");
        const auto origin = QStringLiteral("origin");
        const auto key = SelfChatEcho::siblingKey(phone, origin, id);
        echoes.noteEnvelope(key);
        QVERIFY(!echoes.seen(key));
        QVERIFY(echoes.consumeEnvelope(key));
        QVERIFY(!echoes.consumeEnvelope(key));
        echoes.rememberSibling(key, id);
        QVERIFY(echoes.seen(SelfChatEcho::siblingKey(phone, origin, QStringLiteral("rewritten"))));
        QVERIFY(!echoes.seen(SelfChatEcho::siblingKey(desktop, origin, id)));
        QVERIFY(!echoes.seen(SelfChatEcho::siblingKey(phone, {}, id)));
        QCOMPARE(echoes.takeDelivery(key), id);
        QVERIFY(echoes.takeDelivery(key).isEmpty());
        QVERIFY(echoes.seen(key));
        echoes.rememberSibling(SelfChatEcho::siblingKey(phone, {}, {}), {});
        QVERIFY(!echoes.seen({}));
    }

    void selfChatEchoWithOmittedRecipient()
    {
        SelfChatEcho echoes;
        const Jid desktop("me@example.org/Psi"), phone("me@example.org/Jiddy");
        const auto id = QStringLiteral("encrypted-marker");
        echoes.remember(desktop, Jid("me@example.org"), id);

        QDomDocument doc;
        auto message = doc.createElement(QStringLiteral("message"));
        message.setAttribute(QStringLiteral("type"), QStringLiteral("chat"));
        message.setAttribute(QStringLiteral("from"), desktop.full());
        message.setAttribute(QStringLiteral("id"), id);
        message.appendChild(doc.createElementNS(QStringLiteral("urn:xmpp:omemo:2"), QStringLiteral("encrypted")));
        QVERIFY(SelfChatEcho::isDirectMessage(message));
        const Jid to(message.attribute(QStringLiteral("to")));
        QVERIFY(echoes.matches(Jid(message.attribute(QStringLiteral("from"))), to, message.attribute(QStringLiteral("id"))));
        QVERIFY(!echoes.matches(phone, to, id));
        QVERIFY(!echoes.matches(desktop, to, QStringLiteral("unknown")));
        QVERIFY(!echoes.matches(desktop, Jid("other@example.org"), id));
    }

    void selfChatEchoConfirmsDeliveryOnceInEitherOrder()
    {
        using Event = SelfChatEcho::Event;
        const Jid desktop("me@example.org/desktop"), self("me@example.org");
        const auto id = QStringLiteral("outgoing");
        SelfChatEcho echoes;
        QVERIFY(!echoes.confirm(id, Event::Received));
        echoes.remember(desktop, self, id);
        QVERIFY(!echoes.confirm(id, Event::ReceiptRequested));
        QVERIFY(echoes.confirm(id, Event::Received));
        QVERIFY(!echoes.confirm(id, Event::Received));
        QVERIFY(echoes.matches(desktop, self, id));

        const auto early = QStringLiteral("early");
        echoes.remember(desktop, self, early);
        QVERIFY(!echoes.confirm(early, Event::Received));
        QVERIFY(!echoes.confirm(early, Event::Received));
        QVERIFY(echoes.confirm(early, Event::ReceiptRequested));
        QVERIFY(!echoes.confirm(early, Event::ReceiptRequested));
    }

    void privateRoomChatUsesInnerCarbonAndFullReceiptAddress()
    {
        Fixture f;
        auto stanza = f.stream.createStanza(Stanza::Kind::Message, f.client.jid(), QStringLiteral("chat"));
        auto element = stanza.element();
        const QString occupant = QStringLiteral("room@conference.example/Participant");
        element.setAttribute(QStringLiteral("from"), occupant);
        element.setAttribute(QStringLiteral("id"), QStringLiteral("private-id"));
        auto doc = element.ownerDocument();
        auto body = doc.createElementNS(element.namespaceURI(), QStringLiteral("body"));
        body.appendChild(doc.createTextNode(QStringLiteral("private")));
        element.appendChild(body);
        element.appendChild(doc.createElementNS(QStringLiteral("urn:xmpp:receipts"), QStringLiteral("request")));
        element.appendChild(doc.createElementNS(QStringLiteral("http://jabber.org/protocol/muc#user"),
                                                QStringLiteral("x")));
        Message pm;
        QVERIFY(pm.fromStanza(stanza));
        AccountIncomingMessage direct(pm);
        QVERIFY(direct.isMarkedRoomPrivate(pm));
        direct.sendReceipt(&f.client);
        QTRY_COMPARE(f.stream.written.size(), 1);
        QCOMPARE(f.stream.written.first().attribute(QStringLiteral("to")), occupant);

        Message outer(f.client.jid());
        outer.setFrom(Jid(f.client.jid().bare()));
        pm.setTo(Jid(f.client.jid().bare() + QStringLiteral("/other-device")));
        pm.setId(QStringLiteral("second-private-id"));
        Forwarding carbon;
        carbon.setType(Forwarding::ForwardedCarbonsReceived);
        carbon.setMessage(pm);
        outer.setForwarded(carbon);
        QVERIFY(!outer.hasMUCUser());
        AccountIncomingMessage copy(outer);
        QVERIFY(copy.content().normal);
        QCOMPARE(copy.message.displayJid().full(), occupant);
        QCOMPARE(copy.message.displayMessage().id(), QStringLiteral("second-private-id"));
        copy.sendReceipt(&f.client);
        QCoreApplication::processEvents();
        QCOMPARE(f.stream.written.size(), 1);
        pm.setTo(Jid(occupant));
        pm.setFrom(f.client.jid());
        carbon.setMessage(pm);
        carbon.setType(Forwarding::ForwardedCarbonsSent);
        outer.setForwarded(carbon);
        QVERIFY(AccountIncomingMessage::isMarkedRoomPrivate(outer));
        AccountIncomingMessage(outer).sendReceipt(&f.client);
        QCoreApplication::processEvents();
        QCOMPARE(f.stream.written.size(), 1);
    }

    void directQuoteIsVisibleButCannotTriggerProtocolActions_data()
    {
        QTest::addColumn<bool>("attachment");
        QTest::newRow("text") << false;
        QTest::newRow("captionless-file") << true;
    }

    void directQuoteIsVisibleButCannotTriggerProtocolActions()
    {
        QFETCH(bool, attachment);
        Fixture f;
        auto original = f.request();
        if (attachment) {
            original.setBody(QStringLiteral(""));
            Forwarding::Attachment file;
            file.name = "document.pdf";
            Forwarding::setAttachments(original, { file });
        } else {
            original.setBody("quoted");
        }
        Forwarding quote;
        quote.setType(Forwarding::ForwardedMessage);
        quote.setMessage(original);
        Message outer(f.client.jid());
        outer.setType(Message::Type::Chat);
        outer.setFrom(Jid("bob@example.test/laptop"));
        outer.setBody(QStringLiteral(""));
        outer.setForwarded(quote);
        AccountIncomingMessage incoming(outer);
        QVERIFY(incoming.content().normal);
        QVERIFY(!incoming.content().liveRtt);
        QVERIFY(!incoming.isRelayableText());
        QVERIFY(!incoming.directReplyMethod(true, f.client.jid()));
        incoming.sendReceipt(&f.client);
        QCoreApplication::processEvents();
        QVERIFY(f.stream.written.isEmpty());
    }

    void onlyOriginalDeliveryGetsAReceipt()
    {
        Fixture f;
        auto request = f.request();
        request.setType(Message::Type::Chat);
        const Jid other("alice@example.test/phone");
        for (auto type : { Forwarding::ForwardedCarbonsReceived, Forwarding::ForwardedCarbonsSent,
                           Forwarding::ForwardedMessage }) {
            auto inner = request;
            inner.setTo(other);
            if (type == Forwarding::ForwardedCarbonsSent) {
                inner.setFrom(other);
                inner.setTo(request.from());
            }
            Forwarding copy;
            copy.setType(type);
            copy.setMessage(inner);
            Message outer(f.client.jid());
            outer.setFrom(Jid(f.client.jid().bare()));
            outer.setForwarded(copy);
            AccountIncomingMessage(outer).sendReceipt(&f.client);
            QCoreApplication::processEvents();
            QVERIFY(f.stream.written.isEmpty());
        }

        request.setTo(Jid(f.client.jid().bare()));
        AccountIncomingMessage(request).sendReceipt(&f.client);
        QTRY_COMPARE(f.stream.written.size(), 1);
        QCOMPARE(f.stream.written.first().attribute("to"), request.from().full());
    }

    void bodylessInvitationDeclineComesFromRoom()
    {
        Fixture f;
        auto stanza = f.stream.createStanza(Stanza::Kind::Message, {}, QString());
        auto element = stanza.element();
        element.removeAttribute(QStringLiteral("type"));
        element.setAttribute(QStringLiteral("from"), QStringLiteral("room@conference.example"));
        auto doc = element.ownerDocument();
        const auto ns = QStringLiteral("http://jabber.org/protocol/muc#user");
        auto x = doc.createElementNS(ns, QStringLiteral("x"));
        auto decline = doc.createElementNS(ns, QStringLiteral("decline"));
        decline.setAttribute(QStringLiteral("from"), QStringLiteral("guest@example/phone"));
        x.appendChild(decline);
        element.appendChild(x);
        Message bare;
        QVERIFY(bare.fromStanza(stanza));
        QVERIFY(AccountIncomingMessage(bare).content().normal);
        QVERIFY(AccountIncomingMessage(bare).isRoomDecline());

        auto reason = doc.createElementNS(ns, QStringLiteral("reason"));
        reason.appendChild(doc.createTextNode(QStringLiteral("Unavailable")));
        decline.appendChild(reason);
        Message message;
        QVERIFY(message.fromStanza(stanza));
        QVERIFY(AccountIncomingMessage(message).isRoomDecline());
        QCOMPARE(message.mucDecline().reason(), QStringLiteral("Unavailable"));
        Message outer(f.client.jid());
        Forwarding forwarded;
        forwarded.setType(Forwarding::ForwardedCarbonsReceived);
        forwarded.setMessage(message);
        outer.setForwarded(forwarded);
        QVERIFY(!AccountIncomingMessage(outer).isRoomDecline());
        message.setSpooled(true);
        QVERIFY(!AccountIncomingMessage(message).isRoomDecline());
        message.setSpooled(false);
        message.setFrom(XMPP::Jid(QStringLiteral("room@conference.example/nick")));
        QVERIFY(!AccountIncomingMessage(message).isRoomDecline());
    }

    void unconfirmedMessagesExcludeStreamNoise()
    {
        QDomDocument doc;
        QVERIFY(doc.setContent(QStringLiteral(
            "<queue><presence to='presence'/><iq to='server'><body/></iq>"
            "<message to='typing'><composing/></message><message to='peer'><body>hi</body></message>"
            "<message to='receipt'><received/></message><message to='peer'><body>again</body></message>"
            "<message to='peer2'><encrypted xmlns='urn:xmpp:omemo:2'/></message>"
            "<message to='room' type='groupchat'><file-sharing xmlns='urn:xmpp:sfs:0'/></message></queue>")));
        QList<QDomElement> stanzas;
        for (auto e = doc.documentElement().firstChildElement(); !e.isNull(); e = e.nextSiblingElement())
            stanzas.append(e);
        const QSet<QString> expected { QStringLiteral("peer"), QStringLiteral("peer2"), QStringLiteral("room") };
        QCOMPARE(unconfirmedMessageRecipients(stanzas), expected);
        QVERIFY(unconfirmedMessageRecipients({}).isEmpty());
    }

    void optionalPluginRouting()
    {
        using PsiPluginEncryption::PluginMethodAdapter;
        const QCA::SymmetricKey key(32);
        RoutedPlugin routed(key);
        AeadPlugin original(key, true);
        PluginMethodAdapter adapter(7, &routed), plain(7, &original);
        const Jid address("room@example.test/nick"), identity("peer@example.test/device");
        EncryptionContext operation;
        operation.requireFullContent = true;
        QCOMPARE(plain.prepareRoutedMessage(address, identity, operation).full(), address.full());
        QVERIFY(operation.recipients.isEmpty());
        QVERIFY(!adapter.prepareRoutedMessage(address, {}, operation).isValid());
        QVERIFY(!adapter.prepareRoutedMessage(identity, address, operation).isValid());
        QCOMPARE(adapter.prepareRoutedMessage(address, identity, operation).full(), identity.full());
        QVERIFY(operation.requireFullContent && operation.recipients == QList<Jid> { identity });

        QDomDocument doc;
        auto xml = doc.createElement(QStringLiteral("message"));
        auto payload = doc.createElementNS(QStringLiteral("urn:psi:test:aead:full"), QStringLiteral("encrypted"));
        payload.appendChild(doc.createTextNode(QStringLiteral("YWJj")));
        xml.appendChild(payload);
        QVERIFY(!plain.stanzaFingerprint(xml).isEmpty());
        QVERIFY(plain.liveMessageKey(xml).isEmpty());
        QCOMPARE(adapter.liveMessageKey(xml), plain.stanzaFingerprint(xml));
        adapter.detachProvider();
        QVERIFY(adapter.liveMessageKey(xml).isEmpty());
        QVERIFY(!adapter.prepareRoutedMessage(address, identity, operation).isValid());
    }

    void pluginRttRoundTrip()
    {
        if (!QCA::isSupported(QStringList { QCA::Cipher::withAlgorithms(QStringLiteral("aes256"),
                                                                       QCA::Cipher::GCM, QCA::Cipher::NoPadding) }))
            QSKIP("An AES-GCM provider is required for the plugin encryption integration");
        const QCA::SymmetricKey key(32);
        AeadPlugin aliceFull(key, true), bobFull(key, true), aliceBody(key, false), bobBody(key, false);
        Fixture alice, bob(QStringLiteral("bob"));
        using PsiPluginEncryption::PluginMethodAdapter;
        auto registerProvider = [](Fixture &fixture, AeadPlugin &plugin) {
            auto *adapter = new PluginMethodAdapter(7, &plugin, &fixture.client);
            return fixture.client.encryptionManager()->registerMethod(adapter) ? adapter : nullptr;
        };
        auto *a = registerProvider(alice, aliceFull);
        auto *b = registerProvider(bob, bobFull);
        auto *bodyA = registerProvider(alice, aliceBody);
        auto *bodyB = registerProvider(bob, bobBody);
        QVERIFY(a && b && bodyA && bodyB);
        QVERIFY(a->fullContentAvailable(bob.client.jid()));
        QVERIFY(!a->fullContentAvailable(Jid("bob@example.test/other")));
        QVERIFY(!bodyA->fullContentAvailable(bob.client.jid()));

        const auto exercise = [&](Fixture &sender, Fixture &recipient, AeadPlugin &plugin,
                                  PluginMethodAdapter *method) {
            EncryptionContext context;
            context.recipients = { recipient.client.jid() };
            // Even with a supplied body fallback, full content must not be discarded.
            context.setBodyOnlyFallback();
            Message draft(recipient.client.jid());
            draft.setFrom(sender.client.jid());
            draft.setType(Message::Type::Chat);
            draft.setRtt(Rtt::Event::New, 7, { { Rtt::Kind::Insert, U"private draft \U0001f600", {}, 1 } });
            auto *job = sender.client.sendMessageEncrypted(draft, method->id(), context);
            QTRY_VERIFY(job->isFinished());
            QVERIFY(job->success());
            QVERIFY(plugin.lastRequired);
            QCOMPARE(sender.stream.written.size(), 1);
            const auto wire = sender.stream.written.takeLast();
            QVERIFY(wire.elementsByTagNameNS(QStringLiteral("urn:xmpp:rtt:0"), QStringLiteral("rtt")).isEmpty());
            QVERIFY(!job->metadata().ciphertextFingerprint.isEmpty());
            QCOMPARE(method->stanzaFingerprint(wire), job->metadata().ciphertextFingerprint);
            const auto expectedFingerprint = job->metadata().ciphertextFingerprint;

            QObject observer;
            int received = 0;
            int failed = 0;
            connect(&recipient.client, &Client::stanzaDecryptionFailed, &observer, [&] { ++failed; });
            connect(&recipient.client, &Client::messageReceived, &observer, [&](const Message &m) {
                const auto *metadata = recipient.client.currentEncryptionMetadata();
                if (!metadata)
                    return;
                QCOMPARE(metadata->methodId, method->id());
                QCOMPARE(metadata->ciphertextFingerprint, expectedFingerprint);
                QVERIFY(metadata->fullContentAuthenticated);
                QCOMPARE(AccountIncomingMessage(m, metadata).rttDelivery(), RttDelivery::Protected);
                QVERIFY(m.rtt());
                QCOMPARE(m.rtt()->sequence, std::uint32_t(7));
                QVERIFY(m.rtt()->actions.front().text == U"private draft \U0001f600");
                ++received;
            });
            // The provider restores only authenticated XML, never outer RTT.
            QDomDocument hostile;
            auto outer = hostile.importNode(wire, true).toElement();
            hostile.appendChild(outer);
            auto forged = hostile.createElementNS(QStringLiteral("urn:xmpp:rtt:0"), QStringLiteral("rtt"));
            forged.setAttribute(QStringLiteral("seq"), QStringLiteral("999"));
            outer.appendChild(forged);
            recipient.stream.inject(outer);
            QTRY_COMPARE(received, 1);

            // Corrupted AEAD tag cannot reach the authenticated message path.
            auto encrypted = outer.firstChildElement(QStringLiteral("encrypted"));
            auto data = QByteArray::fromBase64(encrypted.text().toLatin1());
            data[data.size() - 1] = char(data.at(data.size() - 1) ^ 1);
            encrypted.firstChild().setNodeValue(QString::fromLatin1(data.toBase64()));
            recipient.stream.inject(outer);
            QTRY_COMPARE(failed, 1);
            QCOMPARE(received, 1);
            job->deleteLater();
        };
        exercise(alice, bob, aliceFull, a);
        exercise(bob, alice, bobFull, b);

        EncryptionContext context;
        context.recipients = { bob.client.jid() };
        Message draft(bob.client.jid());
        draft.setFrom(alice.client.jid());
        draft.setType(Message::Type::Chat);
        draft.setRtt(Rtt::Event::New, 8, { { Rtt::Kind::Insert, U"must not leak", {}, 1 } });
        auto *rejected = alice.client.sendMessageEncrypted(draft, bodyA->id(), context);
        QTRY_VERIFY(rejected->isFinished());
        QVERIFY(!rejected->success());
        QCOMPARE(rejected->error(), EncryptionJob::Error::Unsupported);
        QCOMPARE(aliceBody.encryptions, 0);
        QVERIFY(alice.stream.written.isEmpty());
        rejected->deleteLater();

        Message final(bob.client.jid());
        final.setFrom(alice.client.jid());
        final.setType(Message::Type::Chat);
        final.setBody(QStringLiteral("ordinary body"));
        auto *sent = alice.client.sendMessageEncrypted(final, bodyA->id(), context);
        QTRY_VERIFY(sent->isFinished());
        QVERIFY(sent->success());
        QCOMPARE(alice.stream.written.size(), 1);
        const auto wire = alice.stream.written.takeLast();
        bobBody.claimFull = true;
        bool received = false;
        QObject observer;
        connect(&bob.client, &Client::messageReceived, &observer, [&](const Message &m) {
            const auto *metadata = bob.client.currentEncryptionMetadata();
            if (!metadata)
                return;
            QCOMPARE(m.body(), final.body());
            QVERIFY(!m.rtt());
            QVERIFY(!metadata->fullContentAuthenticated);
            QCOMPARE(AccountIncomingMessage(m, metadata).rttDelivery(), RttDelivery::Final);
            received = true;
        });
        QDomDocument hostile;
        auto outer = hostile.importNode(wire, true).toElement();
        hostile.appendChild(outer);
        const auto forged = draft.toStanza(&alice.stream);
        outer.appendChild(hostile.importNode(forged.element().firstChildElement(QStringLiteral("rtt")), true));
        bob.stream.inject(outer);
        QTRY_VERIFY(received);
        sent->deleteLater();
    }

    void liveRttDoesNotSwallowMessageExtensions()
    {
        Message draft;
        draft.setType(Message::Type::Chat);
        draft.setRtt(Rtt::Event::New, 8, { { Rtt::Kind::Insert, U"Typing", {}, 1 } });
        const auto classify = [](const Message &message) {
            return AccountIncomingMessage(message).content();
        };
        const AccountIncomingMessage incoming(draft);
        QVERIFY(incoming.content().liveRtt);
        QVERIFY(!incoming.content().normal);

        draft.setMessageReceipt(ReceiptReceived);
        // The original classification travels with queued copies even when
        // the explicitly shared Message is changed by subsequent processing.
        const auto queued = incoming;
        QVERIFY(queued.content().liveRtt);
        QVERIFY(!queued.content().normal);
        QCOMPARE(queued.rttDelivery(), RttDelivery::Plain);
        draft.setType(Message::Type::Normal);
        QCOMPARE(queued.rttDelivery(), RttDelivery::Plain);
        QCOMPARE(AccountIncomingMessage(draft).rttDelivery(), RttDelivery::None);
        draft.setType(Message::Type::Chat);
        QVERIFY(classify(draft).liveRtt);
        QVERIFY(classify(draft).normal);

        AccountIncomingMessage mixedDraft(draft);
        const auto liveDraft = mixedDraft.takeTransientRtt();
        QVERIFY(liveDraft);
        QVERIFY(liveDraft->content().liveRtt);
        QVERIFY(!liveDraft->content().normal);
        QCOMPARE(liveDraft->rttDelivery(), RttDelivery::Plain);
        QVERIFY(liveDraft->message.rtt());
        QCOMPARE(liveDraft->message.messageReceipt(), ReceiptNone);
        QCOMPARE(mixedDraft.rttDelivery(), RttDelivery::None);
        QVERIFY(!mixedDraft.takeTransientRtt());
        QVERIFY(!mixedDraft.message.rtt());
        QCOMPARE(mixedDraft.message.messageReceipt(), ReceiptReceived);
        // The Message value is explicitly shared. Restore the fixture's RTT.
        draft.setRtt(Rtt::Event::New, 8, { { Rtt::Kind::Insert, U"Typing", {}, 1 } });

        draft.setMessageReceipt(ReceiptNone);
        draft.setRetraction(QStringLiteral("other-message"));
        QVERIFY(classify(draft).liveRtt);
        QVERIFY(classify(draft).normal);

        draft.setRetraction({});
        draft.setReactions({ QStringLiteral("other-message"), { QStringLiteral("+1") } });
        QVERIFY(classify(draft).liveRtt);
        QVERIFY(classify(draft).normal);
        draft.setReactions({});
        draft.setReferences({ Reference(Reference::Data, QStringLiteral("https://example.test/attachment")) });
        QVERIFY(classify(draft).liveRtt);
        QVERIFY(classify(draft).normal);
        draft.setReferences({});
        draft.clearRtt();
        QVERIFY(!classify(draft).liveRtt);
        draft.setBody(QStringLiteral(""));
        QVERIFY(classify(draft).liveRtt);
        QVERIFY(!classify(draft).normal);
        draft.setSubject(QStringLiteral("A subject"));
        QVERIFY(classify(draft).liveRtt);
        QVERIFY(classify(draft).normal);
        draft.setBody(QStringLiteral("Final message"));
        QVERIFY(!classify(draft).liveRtt);
        QVERIFY(classify(draft).normal);
    }

    void pubSubNotificationsAreNotUserMessages()
    {
        Fixture f;
        const auto eventNs = QStringLiteral("http://jabber.org/protocol/pubsub#event");
        for (const auto &type : { QStringLiteral("headline"), QString() }) {
            auto stanza = f.stream.createStanza(Stanza::Kind::Message, {}, type);
            auto element = stanza.element();
            if (type.isEmpty())
                element.removeAttribute(QStringLiteral("type"));
            element.setAttribute(QStringLiteral("from"), QStringLiteral("bob@example.test"));
            auto doc = element.ownerDocument();
            auto event = doc.createElementNS(eventNs, QStringLiteral("event"));
            auto items = doc.createElementNS(eventNs, QStringLiteral("items"));
            items.setAttribute(QStringLiteral("node"), QStringLiteral("urn:xmpp:avatar:metadata"));
            auto item = doc.createElementNS(eventNs, QStringLiteral("item"));
            item.setAttribute(QStringLiteral("id"), QStringLiteral("current"));
            item.appendChild(doc.createElementNS(QStringLiteral("urn:xmpp:avatar:metadata"),
                                                 QStringLiteral("metadata")));
            items.appendChild(item);
            event.appendChild(items);
            element.appendChild(event);

            Message message;
            QVERIFY(message.fromStanza(stanza));
            QVERIFY(!message.pubSubEvents().isEmpty());
            QVERIFY(!AccountIncomingMessage(message).content().normal);
            QVERIFY(!AccountIncomingMessage(message).content().liveRtt);

            // PubSub payload must not suppress independently displayable content.
            message.setBody(QStringLiteral("User message"));
            QVERIFY(AccountIncomingMessage(message).content().normal);
        }
    }

    void authenticatedEmptyFinalBodyFinishesOnlyItsLiveDraft()
    {
        Fixture f;
        const Jid desktop("bob@example.test/desktop");
        const Jid phone("bob@example.test/phone");
        QHash<QString, Rtt::Receiver> drafts;
        const auto route = [&drafts](const Message &message, const EncryptionMetadata *metadata) {
            AccountIncomingMessage incoming(message, metadata);
            const auto delivery = incoming.rttDelivery();
            if (delivery == RttDelivery::Final)
                drafts[message.from().full()].finish();
            else if (delivery == RttDelivery::Protected && message.rtt())
                drafts[message.from().full()].receive(*message.rtt());
        };
        EncryptionMetadata full;
        full.methodId = QStringLiteral("omemo");
        full.fullContentAuthenticated = true;
        Message draft;
        draft.setType(Message::Type::Chat);
        draft.setWasEncrypted(true);
        draft.setRtt(Rtt::Event::New, 8, { { Rtt::Kind::Insert, U"Typing", {}, 1 } });
        draft.setFrom(desktop);
        route(draft, &full);
        draft.setFrom(phone);
        route(draft, &full);
        QVERIFY(drafts[desktop.full()].text() == U"Typing");
        QVERIFY(drafts[phone.full()].text() == U"Typing");

        auto bodyOnly = full;
        bodyOnly.fullContentAuthenticated = false;
        auto finalStanza = f.stream.createStanza(Stanza::Kind::Message, {}, QStringLiteral("chat"));
        auto element = finalStanza.element();
        element.setAttribute(QStringLiteral("from"), desktop.full());
        element.appendChild(element.ownerDocument().createElementNS(finalStanza.baseNS(), QStringLiteral("body")));
        Message final;
        QVERIFY(final.fromStanza(finalStanza));
        final.setWasEncrypted(true);
        route(final, nullptr);
        QVERIFY(drafts[desktop.full()].text() == U"Typing");

        final.setType(Message::Type::Normal);
        final.setMessageReceipt(ReceiptReceived);
        const auto mixed = AccountIncomingMessage(final, &bodyOnly).content();
        QVERIFY(mixed.normal);
        QVERIFY(mixed.liveRtt);
        AccountIncomingMessage queuedFinal(final, &bodyOnly);
        const auto liveFinal = queuedFinal.takeTransientRtt();
        QVERIFY(liveFinal);
        QCOMPARE(liveFinal->rttDelivery(), RttDelivery::Final);
        QVERIFY(liveFinal->message.body().isNull());
        QCOMPARE(queuedFinal.rttDelivery(), RttDelivery::None);
        QCOMPARE(queuedFinal.message.messageReceipt(), ReceiptReceived);
        route(final, &bodyOnly);
        QVERIFY(drafts[desktop.full()].text().empty());
        QVERIFY(drafts[phone.full()].text() == U"Typing");

        draft.setFrom(desktop);
        route(draft, &full);
        draft.setRtt(Rtt::Event::Cancel, 9, {});
        route(draft, &bodyOnly);
        QVERIFY(drafts[desktop.full()].text() == U"Typing");
    }

    void encryptedRttRechecksAuthorizationAfterKeyLookup()
    {
        Fixture f;
        RecordingMethod method(QStringLiteral("full-stanza"));
        method.asynchronous = true;
        method.methodCapabilities |= EncryptionMethod::FullContent;
        auto *manager = f.client.encryptionManager();
        QVERIFY(manager->registerMethod(&method));
        const Jid peer("bob@example.test/desktop");
        EncryptionContext operation;
        operation.recipients = { peer };
        auto *session = manager->startSession(method.id(), EncryptionMethod::XmppStanza, operation);
        QVERIFY(session);
        operation.requireFullContent = true;

        for (const bool revoke : { true, false }) {
            bool allowed = true;
            Message draft(peer);
            draft.setType(Message::Type::Chat);
            draft.setRtt(Rtt::Event::New, 8, { { Rtt::Kind::Insert, U"Private draft", {}, 1 } });
            const auto stanza = draft.toStanza(&f.stream);
            QVERIFY(!stanza.isNull());
            auto *job = session->encrypt(stanza.element(), operation);
            QVERIFY(!job->isFinished());
            QVERIFY(method.lastContext.requireFullContent);
            allowed = !revoke;
            QTRY_VERIFY(job->isFinished());
            QVERIFY(job->success());
            QVERIFY(f.stream.written.isEmpty());
            QCOMPARE(allowed && f.client.sendStanza(job->stanza()), !revoke);
            QCOMPARE(f.stream.written.size(), revoke ? 0 : 1);
            job->deleteLater();
        }
        QCOMPARE(f.stream.written.first().elementsByTagNameNS(QStringLiteral("urn:xmpp:rtt:0"),
                                                               QStringLiteral("rtt")).size(), 0);
        session->close();
    }

    void mucMembershipUsesFreshBatchesAndRejectsStaleReplies()
    {
        Fixture f;
        const Jid room("room@conference.example.test");
        MUCManager manager(&f.client, room);
        manager.setMemberDiscoveryEnabled(true);
        int invalidations = 0;
        connect(&manager, &MUCManager::memberSnapshotInvalidated, this, [&] { ++invalidations; });
        int completed = 0;
        bool success = false;
        QList<Jid> recipients;
        auto request = [&] {
            manager.requestMemberJids(this, [&](bool ok, const QList<Jid> &members, const QString &) {
                ++completed;
                success = ok;
                recipients = members;
            });
        };
        auto reply = [&](const QDomElement &iq, bool includeMember, bool valid = true) {
            QDomDocument doc;
            auto result = doc.createElementNS("jabber:client", "iq");
            result.setAttribute("type", "result");
            result.setAttribute("from", room.bare());
            result.setAttribute("id", iq.attribute("id"));
            if (valid) {
                auto query = doc.createElementNS("http://jabber.org/protocol/muc#admin", "query");
                const auto affiliation = iq.firstChildElement("query").firstChildElement("item").attribute("affiliation");
                if (affiliation == QLatin1String("member") && includeMember) {
                    auto item = doc.createElementNS("http://jabber.org/protocol/muc#admin", "item");
                    item.setAttribute("affiliation", affiliation);
                    item.setAttribute("jid", "bob@example.test");
                    query.appendChild(item);
                }
                result.appendChild(query);
            }
            return f.client.rootTask()->take(result);
        };
        auto taskFor = [&](const QDomElement &iq) -> QPointer<Task> {
            for (auto *child : f.client.rootTask()->children()) {
                if (auto *task = qobject_cast<Task *>(child); task && task->id() == iq.attribute("id"))
                    return task;
            }
            return {};
        };
        f.stream.written.clear();
        request();
        request(); // concurrent sends share exactly one batch
        QTRY_COMPARE(f.stream.written.size(), 3);
        const auto first = f.stream.written;
        for (const auto &iq : first)
            reply(iq, true);
        QTRY_COMPARE(completed, 2);
        QVERIFY(success);
        QCOMPARE(recipients.size(), 1);
        QCOMPARE(recipients.first().bare(), QStringLiteral("bob@example.test"));

        f.stream.written.clear();
        request();
        QTRY_COMPARE(f.stream.written.size(), 3); // no reuse after batch completion
        const auto second = f.stream.written;
        for (const auto &iq : second)
            reply(iq, false);
        QTRY_COMPARE(completed, 3);
        QVERIFY(success);
        QVERIFY(recipients.isEmpty()); // offline member was revoked
        QCOMPARE(invalidations, 1); // previous pending encryptions must be cancelled

        f.stream.written.clear();
        request();
        QTRY_COMPARE(f.stream.written.size(), 3);
        const auto third = f.stream.written;
        QList<QPointer<Task>> cancelled;
        QPointer<Task> shared;
        QDomElement sharedIq;
        for (const auto &iq : third) {
            auto task = taskFor(iq);
            QVERIFY(task);
            if (iq.firstChildElement("query").firstChildElement("item").attribute("affiliation") == QLatin1String("member")) {
                shared = task;
                sharedIq = iq;
            } else {
                cancelled.append(task);
            }
        }
        QVERIFY(shared);
        int uiReplies = 0;
        connect(&manager, &MUCManager::getItemsByAffiliation_success, this,
                [&](MUCItem::Affiliation affiliation, const QList<MUCItem> &) {
                    QCOMPARE(affiliation, MUCItem::Member);
                    ++uiReplies;
                });
        manager.getItemsByAffiliation(MUCItem::Member);
        QCOMPARE(f.stream.written.size(), 3); // shared administrative request
        Status status;
        status.addMUCStatus(321);
        emit f.client.groupChatPresence(Jid(room.bare() + "/Bob"), status);
        QTRY_COMPARE(completed, 4);
        QVERIFY(!success);
        QCOMPARE(invalidations, 2);
        for (const auto &task : cancelled)
            QTRY_VERIFY(task.isNull()); // cancellation actually destroys the Task
        QVERIFY(shared);
        for (const auto &iq : third) {
            if (iq != sharedIq)
                QVERIFY(!taskFor(iq));
        }
        QVERIFY(reply(sharedIq, true));
        QTRY_COMPARE(uiReplies, 1);
        QTRY_VERIFY(shared.isNull());
        QCOMPARE(completed, 4); // administrative reply cannot revive encryption

        f.stream.written.clear();
        request();
        QTRY_COMPARE(f.stream.written.size(), 3);
        const auto fourth = f.stream.written;
        QList<QPointer<Task>> failedBatch;
        for (const auto &iq : fourth) {
            auto task = taskFor(iq);
            QVERIFY(task);
            failedBatch.append(task);
        }
        QVERIFY(reply(fourth.first(), false, false));
        QTRY_COMPARE(completed, 5);
        QVERIFY(!success); // missing query cannot be accepted as an empty list
        for (const auto &task : failedBatch)
            QTRY_VERIFY(task.isNull());
        for (int i = 1; i < fourth.size(); ++i)
            QVERIFY(!taskFor(fourth.at(i)));
        QCOMPARE(completed, 5);
    }

    void remoteBookmarkPushUsesOnlyCurrentLocalJoinPolicy()
    {
        const Jid room("room@conference.example.test");
        QList<ConferenceBookmark> model {
            ConferenceBookmark("Other", Jid("other@conference.example.test"), ConferenceBookmark::Always)
        };
        QStringList joins;
        int reads = 0;
        QObject context;
        auto push = [&](bool enabled, bool removed = false) {
            scheduleBookmarkAutoJoin(&context, room, enabled, removed, [&] { ++reads; return model; },
                                     [&](const ConferenceBookmark &b) { joins << b.jid().bare(); });
        };
        // Model changes arrive after the notification. An unrelated autojoin
        // bookmark must not reopen a room the user has already closed.
        push(true);
        model.append(ConferenceBookmark("Room", room, ConferenceBookmark::Always));
        QVERIFY(joins.isEmpty());
        QTRY_COMPARE(reads, 1);
        QCOMPARE(joins, QStringList { room.bare() });

        // A local override, a later retraction and a disabled bookmark must
        // leave the active session alone, even with a stale join queued.
        push(true);
        model.last().setAutoJoin(ConferenceBookmark::ExceptThisComputer);
        QTRY_COMPARE(reads, 2);
        model.last().setAutoJoin(ConferenceBookmark::Always);
        push(false);
        push(false, true);
        QCoreApplication::processEvents();
        QCOMPARE(reads, 2);
        push(true);
        model.removeLast();
        QTRY_COMPARE(reads, 3);
        QCOMPARE(joins.size(), 1);
    }

    void roomPresenceIsLocalAndIndependentOfAutoJoin()
    {
        ConferenceBookmark bookmark("Room", Jid("room@conference.example.test"), ConferenceBookmark::Never);
        auto pinned = bookmark;
        pinned.setKeepOnline(true);
        QVERIFY(!(pinned == bookmark));
        QVERIFY(!pinned.needJoin());
        QDomDocument document;
        const auto xml = pinned.toXml(document);
        QVERIFY(ConferenceBookmark(xml) == bookmark);
        pinned.fromXml(xml);
        QVERIFY(!pinned.keepOnline());
    }

    void bookmarkHistoryIsLocalAndOffByDefault()
    {
        ConferenceBookmark bookmark(QStringLiteral("Room"), Jid("room@conference.example.test"),
                                    ConferenceBookmark::Never);
        QVERIFY(!bookmark.storeHistory());
        auto enabled = bookmark;
        enabled.setStoreHistory(true);
        QVERIFY(!(bookmark == enabled));
        QDomDocument document;
        const auto xml = enabled.toXml(document);
        const ConferenceBookmark restored(xml);
        QVERIFY(!restored.storeHistory());
        QVERIFY(restored == bookmark);
    }

    void mediatedMucInvitationBypassesContactEncryption()
    {
        Message invite(Jid("room@conference.example.test"));
        invite.addMUCInvite(MUCInvite(Jid("bob@example.test")));
        invite.setMUCPassword(QStringLiteral("room-password"));
        QVERIFY(!usesAutomaticContactEncryption(invite));

        Message direct(Jid("bob@example.test"));
        direct.setType(Message::Type::Chat);
        direct.setBody(QStringLiteral("Private message"));
        QVERIFY(usesAutomaticContactEncryption(direct));

        Message groupchat(invite.to());
        groupchat.setType(Message::Type::Groupchat);
        groupchat.setBody(QStringLiteral("Room message"));
        QVERIFY(!usesAutomaticContactEncryption(groupchat));
    }

    void selfChatFollowsOnlyLiveTextFromAnotherResource()
    {
        const Jid local("alice@example.test/Psi"), phone("alice@example.test/Jiddy");
        Message message;
        message.setType(Message::Type::Chat);
        message.setFrom(phone);
        message.setBody(QStringLiteral("Hello"));
        message.setMarkable(true);
        const auto method = AccountIncomingMessage(message).directReplyMethod(true, local);
        QVERIFY(method && method->isEmpty());
        QVERIFY(!AccountIncomingMessage(message).directReplyMethod(false, local));

        EncryptionMetadata metadata;
        metadata.methodId = QStringLiteral("omemo");
        metadata.sender = phone;
        const auto encrypted = AccountIncomingMessage(message, &metadata).directReplyMethod(true, local);
        QVERIFY(encrypted && *encrypted == metadata.methodId);

        message.setFrom(local);
        QVERIFY(!AccountIncomingMessage(message).directReplyMethod(true, local));
        message.setFrom(Jid(local.bare()));
        QVERIFY(!AccountIncomingMessage(message).directReplyMethod(true, local));
        message.setFrom(phone);
        message.setSpooled(true);
        QVERIFY(!AccountIncomingMessage(message).directReplyMethod(true, local));
        message.setSpooled(false);
        message.setBody(QString());
        message.setDisplayedMarkerId(QStringLiteral("previous"));
        QVERIFY(!AccountIncomingMessage(message).directReplyMethod(true, local));
    }

    void directReplyEncryptionPreference()
    {
        Fixture f;
        auto message = f.request();
        message.setType(Message::Type::Chat);
        const AccountIncomingMessage plain(message);
        QVERIFY(!plain.directReplyMethod(false, f.client.jid()));
        const auto disable = plain.directReplyMethod(true, f.client.jid());
        QVERIFY(disable && disable->isEmpty());

        EncryptionMetadata metadata;
        metadata.methodId = QStringLiteral("omemo");
        metadata.sender   = message.from();
        const AccountIncomingMessage encrypted(message, &metadata);
        QVERIFY(!encrypted.directReplyMethod(false, f.client.jid()));
        QVERIFY(encrypted.liveEncryption());
        const auto enable = encrypted.directReplyMethod(true, f.client.jid());
        QVERIFY(enable && *enable == metadata.methodId);

        metadata.details.insert(QStringLiteral("archiveReplay"), true);
        QVERIFY(!AccountIncomingMessage(message, &metadata).directReplyMethod(true, f.client.jid()));
        message.setSpooled(true);
        QVERIFY(!AccountIncomingMessage(message).directReplyMethod(true, f.client.jid()));
        message.setSpooled(false);
        message.setType(Message::Type::Groupchat);
        QVERIFY(!AccountIncomingMessage(message).directReplyMethod(true, f.client.jid()));
    }

    void fileFallbackDoesNotDisableEncryptedReplies()
    {
        Fixture f;
        auto message = f.request();
        message.setType(Message::Type::Chat);
        const auto url = QStringLiteral("https://example.test/file.png");
        message.setBody(url);
        message.urlAdd(Url(url));
        QVERIFY(!AccountIncomingMessage(message).directReplyMethod(true, f.client.jid()));

        Message outer(f.client.jid());
        Forwarding carbon;
        carbon.setType(Forwarding::ForwardedCarbonsReceived);
        carbon.setMessage(message);
        outer.setForwarded(carbon);
        QVERIFY(!AccountIncomingMessage(outer).directReplyMethod(true, f.client.jid()));

        message.setUrlList({});
        message.setReferences({ Reference(Reference::Data, url) });
        QVERIFY(!AccountIncomingMessage(message).directReplyMethod(true, f.client.jid()));
        EncryptionMetadata metadata;
        metadata.methodId = QStringLiteral("omemo");
        metadata.sender   = message.from();
        const AccountIncomingMessage encrypted(message, &metadata);
        const auto method = encrypted.directReplyMethod(true, f.client.jid());
        QVERIFY(method && *method == metadata.methodId);
        QVERIFY(!encrypted.directReplyMethod(false, f.client.jid()));

        message.setReferences({});
        Jingle::FileTransfer::File file;
        file.setName(QStringLiteral("file.png"));
        file.setMediaType(QStringLiteral("image/png"));
        file.setSize(42);
        StatelessFileSharing::Sources sources;
        sources.add(StatelessFileSharing::Source::fromUrl(QUrl(url)));
        StatelessFileSharing::FileSharing share;
        share.setFile(file);
        share.setSources(sources);
        message.addFileSharing(share);
        QVERIFY(!AccountIncomingMessage(message).directReplyMethod(true, f.client.jid()));

        message.setFileSharings({});
        message.setBody(QStringLiteral("Ordinary chat"));
        const auto plain = AccountIncomingMessage(message).directReplyMethod(true, f.client.jid());
        QVERIFY(plain && plain->isEmpty());
    }

    void returnedMessageError()
    {
        Fixture f;
        auto message = f.request();
        message.setType(Message::Type::Error);
        message.setError(Stanza::Error(Stanza::Error::ErrorType::Cancel,
                                       Stanza::Error::ErrorCond::RecipientUnavailable, "Device disconnected"));
        message.setBody({});
        const AccountIncomingMessage incoming(message);
        QVERIFY(incoming.content().normal);
        const auto notice = incoming.errorNotice();
        QCOMPARE(notice.from().full(), message.from().full());
        QVERIFY(notice.type() == Message::Type::Error);
        QVERIFY(notice.body().contains("Device disconnected"));
        QVERIFY(!notice.body().contains("------"));
        QVERIFY(notice.id().isEmpty());

        message.setBody("Returned text");
        message.setMessageReceipt(ReceiptReceived);
        message.setDisplayedMarkerId("original-id");
        message.setRetraction("earlier-message");
        message.setReplaceId("earlier-message");
        message.setProcessingHints(Message::NoStore);
        const auto returned = AccountIncomingMessage(message).errorNotice();
        QVERIFY(returned.body().endsWith("Returned text"));
        QVERIFY(returned.messageReceipt() == ReceiptNone);
        QVERIFY(returned.displayedMarkerId().isEmpty());
        QVERIFY(returned.retraction().isEmpty());
        QVERIFY(returned.replaceId().isEmpty());
        QVERIFY(returned.processingHints().testFlag(Message::NoStore));
        QCOMPARE(message.id(), QStringLiteral("original-id"));
    }

    void incomingPlaintextDirectMessages()
    {
        Fixture f;
        auto message = f.request();
        message.setType(Message::Type::Chat);
        QVERIFY(AccountIncomingMessage(message).isPlaintextDirectMessage());
        message.setType(Message::Type::Normal);
        QVERIFY(AccountIncomingMessage(message).isPlaintextDirectMessage());

        message.setBody({});
        QVERIFY(!AccountIncomingMessage(message).isPlaintextDirectMessage());
        message.setBody(QStringLiteral("Hello"));
        message.setType(Message::Type::Groupchat);
        QVERIFY(!AccountIncomingMessage(message).isPlaintextDirectMessage());
        message.setType(Message::Type::Error);
        QVERIFY(!AccountIncomingMessage(message).isPlaintextDirectMessage());
    }

    void protocolObservationRequiresLivePlaintext()
    {
        Fixture f;
        auto message = f.request();
        message.setType(Message::Type::Chat);
        auto eligible = [&] { return AccountIncomingMessage(message).isLivePlaintextProtocolMessage(); };
        QVERIFY(eligible());
        message.setType(Message::Type::Normal);
        QVERIFY(eligible());
        message.setSpooled(true);
        QVERIFY(!eligible());
        message.setSpooled(false);
        message.setWasEncrypted(true);
        QVERIFY(!eligible());
        message.setWasEncrypted(false);
        message.setEncryptionProtocol(QStringLiteral("OMEMO"));
        QVERIFY(!eligible());
        message.setEncryptionProtocol({});
        message.setDecryptionFailure(Message::DecryptionFailure::Failed);
        QVERIFY(!eligible());
        message.setDecryptionFailure(Message::DecryptionFailure::None);
        message.setXEncrypted(QStringLiteral("ciphertext"));
        QVERIFY(!eligible());
        message.setXEncrypted({});
        message.setReplaceId(QStringLiteral("previous-message"));
        QVERIFY(!eligible());
        message.setReplaceId({});
        EncryptionMetadata metadata;
        metadata.methodId = QStringLiteral("omemo");
        QVERIFY(!AccountIncomingMessage(message, &metadata).isLivePlaintextProtocolMessage());
        message.setType(Message::Type::Groupchat);
        QVERIFY(!eligible());
        message.setType(Message::Type::Chat);
        QVERIFY(eligible());

        // A received carbon is a normal chat delivery, but not a fresh
        // protocol observation on this resource.
        Message outer(f.client.jid());
        outer.setFrom(Jid(f.client.jid().bare()));
        Forwarding forwarded;
        forwarded.setType(Forwarding::ForwardedCarbonsReceived);
        forwarded.setMessage(message);
        outer.setForwarded(forwarded);
        const AccountIncomingMessage carbon(outer);
        QVERIFY(carbon.isPlaintextDirectMessage());
        QVERIFY(!carbon.isLivePlaintextProtocolMessage());
    }

    void relayObservesOnlyLiveText()
    {
        Fixture f;
        auto message = f.request();
        message.setType(Message::Type::Chat);
        auto eligible = [&] { return AccountIncomingMessage(message).isRelayableText(); };
        QVERIFY(eligible());
        message.setSpooled(true);
        QVERIFY(!eligible());
        message.setSpooled(false);
        message.setProcessingHints(Message::NoCopy);
        QVERIFY(!eligible());
        message.setProcessingHints(Message::NoStore);
        QVERIFY(!eligible());
        message.setProcessingHints({});
        message.setReplaceId(QStringLiteral("older"));
        QVERIFY(!eligible());
        message.setReplaceId({});
        message.setWasEncrypted(true);
        QVERIFY(!eligible());
        EncryptionMetadata metadata;
        metadata.methodId = QStringLiteral("omemo");
        QVERIFY(AccountIncomingMessage(message, &metadata).isRelayableText());
        metadata.protocolOnly = true;
        QVERIFY(!AccountIncomingMessage(message, &metadata).isRelayableText());
        metadata.protocolOnly = false;
        metadata.details.insert(QStringLiteral("archiveReplay"), true);
        QVERIFY(!AccountIncomingMessage(message, &metadata).isRelayableText());
        message.setWasEncrypted(false);
        message.setDecryptionFailure(Message::DecryptionFailure::Failed);
        QVERIFY(!eligible());
        message.setDecryptionFailure(Message::DecryptionFailure::None);
        message.setType(Message::Type::Groupchat);
        QVERIFY(!eligible());
        message.setType(Message::Type::Chat);
        QVERIFY(eligible());

        Message outer(f.client.jid());
        Forwarding forwarded;
        forwarded.setType(Forwarding::ForwardedCarbonsReceived);
        forwarded.setMessage(message);
        outer.setForwarded(forwarded);
        QVERIFY(!AccountIncomingMessage(outer).isRelayableText());
    }

    void encryptedAndSpooledMessagesDoNotDowngrade()
    {
        Fixture f;
        auto message = f.request();
        message.setType(Message::Type::Chat);
        message.setWasEncrypted(true);
        QVERIFY(!AccountIncomingMessage(message).isPlaintextDirectMessage());
        QVERIFY(!AccountIncomingMessage(message).liveEncryption());
        message.setWasEncrypted(false);

        EncryptionMetadata metadata;
        metadata.methodId = QStringLiteral("omemo");
        metadata.sender = message.from();
        const AccountIncomingMessage authenticated(message, &metadata);
        QVERIFY(!authenticated.isPlaintextDirectMessage());
        QVERIFY(authenticated.isLiveDirectMessage());
        QVERIFY(authenticated.liveEncryption());

        metadata.details.insert(QStringLiteral("archiveReplay"), true);
        QVERIFY(!AccountIncomingMessage(message, &metadata).liveEncryption());

        message.setSpooled(true);
        QVERIFY(!AccountIncomingMessage(message).isPlaintextDirectMessage());
        QVERIFY(!AccountIncomingMessage(message).isLiveDirectMessage());
    }

    void plaintextWithEncryptionAvailable_data()
    {
        QTest::addColumn<bool>("claimedEncryption");
        QTest::newRow("plaintext") << false;
        QTest::newRow("unauthenticated-eme-label") << true;
    }
    void plaintextWithEncryptionAvailable()
    {
        QFETCH(bool, claimedEncryption);
        Fixture         f;
        RecordingMethod method("omemo");
        QVERIFY(f.client.encryptionManager()->registerMethod(&method));
        auto request = f.request();
        request.setWasEncrypted(claimedEncryption);
        request.setEncryptionProtocol(claimedEncryption ? "OMEMO" : "");
        AccountIncomingMessage(request).sendReceipt(&f.client);
        QTRY_COMPARE(f.stream.written.size(), 1);
        QCOMPARE(method.starts, 0);
        const auto wire = f.stream.written.first();
        QVERIFY(wire.firstChildElement("encrypted").isNull());
        QCOMPARE(wire.attribute("to"), request.from().full());
        QCOMPARE(wire.firstChildElement("received").namespaceURI(), QString("urn:xmpp:receipts"));
        QCOMPARE(wire.firstChildElement("received").attribute("id"), request.id());
        QVERIFY(wire.firstChildElement("request").isNull());
        QVERIFY(wire.firstChildElement("body").isNull());
    }
    void notificationPolicies()
    {
        Fixture f;
        RecordingMethod textOnly("text-only"), fullStanza("full-stanza");
        textOnly.methodCapabilities |= EncryptionMethod::TextBodyOnly;
        auto *manager = f.client.encryptionManager();
        QVERIFY(manager->registerMethod(&textOnly));
        QVERIFY(manager->registerMethod(&fullStanza));
        using Notification = EncryptionManager::Notification;
        using Policy = EncryptionManager::NotificationPolicy;
        for (const auto kind : { Notification::ChatState, Notification::DisplayedMarker, Notification::DeliveryReceipt }) {
            QCOMPARE(manager->notificationPolicy(textOnly.id(), kind), Policy::Suppress);
            QCOMPARE(manager->notificationPolicy(fullStanza.id(), kind), Policy::Encrypt);
            QCOMPARE(manager->notificationPolicy(QString(), kind), Policy::Plaintext);
            QCOMPARE(manager->notificationPolicy(QStringLiteral("missing-method"), kind), Policy::Encrypt);
        }
        textOnly.methodCapabilities |= EncryptionMethod::PlaintextDeliveryReceipts;
        QCOMPARE(manager->notificationPolicy(textOnly.id(), Notification::DeliveryReceipt), Policy::Plaintext);
        QCOMPARE(manager->notificationPolicy(textOnly.id(), Notification::ChatState), Policy::Suppress);
        QCOMPARE(manager->notificationPolicy(textOnly.id(), Notification::DisplayedMarker), Policy::Suppress);
    }

    void suppressedProtocolReceipt()
    {
        Fixture f;
        RecordingMethod method("text-only-without-receipts");
        method.methodCapabilities |= EncryptionMethod::TextBodyOnly;
        QVERIFY(f.client.encryptionManager()->registerMethod(&method));
        auto request = f.request();
        request.setType(Message::Type::Chat);
        request.setWasEncrypted(true);
        EncryptionMetadata metadata;
        metadata.methodId = method.id();
        metadata.sender = request.from();
        AccountIncomingMessage(request, &metadata).sendReceipt(&f.client);
        QCoreApplication::processEvents();
        QCOMPARE(method.starts, 0);
        QVERIFY(f.stream.written.isEmpty());
    }

    void plaintextProtocolReceipt_data()
    {
        QTest::addColumn<bool>("archiveReplay");
        QTest::newRow("live") << false;
        QTest::newRow("archive") << true;
    }
    void plaintextProtocolReceipt()
    {
        QFETCH(bool, archiveReplay);
        Fixture f;
        RecordingMethod method("text-only-with-receipts");
        method.methodCapabilities |= EncryptionMethod::TextBodyOnly | EncryptionMethod::PlaintextDeliveryReceipts;
        QVERIFY(f.client.encryptionManager()->registerMethod(&method));
        auto request = f.request();
        request.setType(Message::Type::Chat);
        request.setWasEncrypted(true);
        EncryptionMetadata metadata;
        metadata.methodId = method.id();
        metadata.sender = request.from();
        metadata.details.insert(QStringLiteral("archiveReplay"), archiveReplay);
        AccountIncomingMessage(request, &metadata).sendReceipt(&f.client);
        QCoreApplication::processEvents();
        QCOMPARE(method.starts, 0);
        if (archiveReplay) {
            QVERIFY(f.stream.written.isEmpty());
            return;
        }
        QTRY_COMPARE(f.stream.written.size(), 1);
        const auto wire = f.stream.written.first();
        QCOMPARE(wire.attribute(QStringLiteral("to")), request.from().full());
        QCOMPARE(wire.firstChildElement(QStringLiteral("received")).attribute(QStringLiteral("id")), request.id());
        QVERIFY(wire.firstChildElement(QStringLiteral("body")).isNull());
        QVERIFY(wire.firstChildElement(QStringLiteral("encrypted")).isNull());
        QCOMPARE(wire.firstChildElement(QStringLiteral("private")).namespaceURI(), QStringLiteral("urn:xmpp:carbons:2"));
        QCOMPARE(wire.firstChildElement(QStringLiteral("no-copy")).namespaceURI(), QStringLiteral("urn:xmpp:hints"));
        QCOMPARE(wire.firstChildElement(QStringLiteral("no-permanent-store")).namespaceURI(),
                 QStringLiteral("urn:xmpp:hints"));
    }

    void encrypted_data()
    {
        QTest::addColumn<bool>("asynchronous");
        QTest::newRow("synchronous") << false;
        QTest::newRow("asynchronous") << true;
    }
    void encrypted()
    {
        QFETCH(bool, asynchronous);
        Fixture         f;
        RecordingMethod original("original-method"), other("other-preference");
        original.asynchronous = asynchronous;
        QVERIFY(f.client.encryptionManager()->registerMethod(&original));
        QVERIFY(f.client.encryptionManager()->registerMethod(&other));
        EncryptionMetadata metadata;
        metadata.methodId       = original.id();
        metadata.sender         = Jid("bob@example.test");
        metadata.senderDeviceId = 123;
        metadata.senderKey      = "authenticated-key";
        metadata.details.insert("omemo-profile", "urn:xmpp:omemo:2");
        const auto                   request = f.request();
        const AccountIncomingMessage incoming(request, &metadata);
        // Simulate delivery after a queued message outlives its decryption job.
        metadata.methodId       = other.id();
        metadata.senderDeviceId = 456;
        metadata.details.clear();
        int receiptCallbacks = 0;
        Message sentReceipt;
        incoming.sendReceipt(&f.client, [&](const Message &sent, const QString &) {
            ++receiptCallbacks;
            sentReceipt = sent;
        });
        QTRY_COMPARE(f.stream.written.size(), 1);
        QTRY_COMPARE(receiptCallbacks, 1);
        QVERIFY(sentReceipt.wasEncrypted());
        QCOMPARE(sentReceipt.encryptionProtocol(), original.id());
        QCOMPARE(sentReceipt.messageReceipt(), ReceiptReceived);
        QCOMPARE(sentReceipt.messageReceiptId(), request.id());
        QVERIFY(!sentReceipt.id().isEmpty());
        QCOMPARE(sentReceipt.to().full(), request.from().full());
        QCOMPARE(original.starts, 1);
        QCOMPARE(other.starts, 0);
        QVERIFY(original.lastContext.replyTo);
        QCOMPARE(original.lastContext.replyTo->senderDeviceId, quint32(123));
        QCOMPARE(original.lastContext.replyTo->senderKey, QByteArray("authenticated-key"));
        QCOMPARE(original.lastContext.replyTo->details.value("omemo-profile").toString(), QString("urn:xmpp:omemo:2"));
        QCOMPARE(original.lastContext.recipients.size(), 1);
        QCOMPARE(original.lastContext.recipients.first().full(), QString("bob@example.test"));
        QCOMPARE(original.plaintext.firstChildElement("received").attribute("id"), request.id());
        QCOMPARE(original.plaintext.attribute("to"), request.from().full());
        const auto wire = f.stream.written.first();
        QVERIFY(!wire.firstChildElement("encrypted").isNull());
        QVERIFY(wire.firstChildElement("received").isNull());

        // The next plaintext request must not inherit the previous request's encryption.
        AccountIncomingMessage(request).sendReceipt(&f.client);
        QTRY_COMPARE(f.stream.written.size(), 2);
        QVERIFY(!f.stream.written.last().firstChildElement("received").isNull());
        QCOMPARE(original.starts, 1);
    }
    void encryptionFailure_data() { encrypted_data(); }
    void encryptionFailure()
    {
        QFETCH(bool, asynchronous);
        Fixture         f;
        RecordingMethod method("failing-method");
        method.asynchronous = asynchronous;
        method.fail         = true;
        QVERIFY(f.client.encryptionManager()->registerMethod(&method));
        EncryptionMetadata metadata;
        metadata.methodId = method.id();
        metadata.sender   = f.request().from();
        int receiptCallbacks = 0;
        AccountIncomingMessage(f.request(), &metadata).sendReceipt(&f.client, [&](const Message &, const QString &) {
            ++receiptCallbacks;
        });
        QCoreApplication::processEvents();
        QCOMPARE(receiptCallbacks, 0);
        QCOMPARE(method.starts, 1);
        QVERIFY(f.stream.written.isEmpty()); // No plaintext retry on an encryption error.
    }
    void unavailableMethod()
    {
        Fixture            f;
        EncryptionMetadata metadata;
        metadata.methodId = "unloaded-method";
        metadata.sender   = f.request().from();
        AccountIncomingMessage(f.request(), &metadata).sendReceipt(&f.client);
        QCoreApplication::processEvents();
        QVERIFY(f.stream.written.isEmpty());
    }
    void noRequestOrId()
    {
        Fixture f;
        auto    request = f.request();
        request.setMessageReceipt(ReceiptReceived);
        AccountIncomingMessage(request).sendReceipt(&f.client);
        request.setMessageReceipt(ReceiptRequest);
        request.setId({});
        AccountIncomingMessage(request).sendReceipt(&f.client);
        QVERIFY(f.stream.written.isEmpty());
    }
};

int main(int argc, char **argv)
{
    QCoreApplication   app(argc, argv);
    QCA::Initializer   qca;
    MessageReceiptTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "messagereceipt.moc"
