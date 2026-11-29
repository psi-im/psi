// SPDX-License-Identifier: GPL-2.0-or-later
// Exercise real SQLite persistence and Double Ratchet sessions over Iris's
// in-memory PEP fixture. No real account or network service is used.
#include "psiomemostorage.h"
#define main fixture_main
#include "../../iris/tests/jingle/omemoelement.cpp"
#undef main
#include <QTemporaryDir>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCA::Initializer qca;
    QTemporaryDir    dir;
    auto             storage = std::make_unique<PsiOmemoStorage>(dir.path(), QStringLiteral("alice"));
    Endpoint         alice(QStringLiteral("alice")), bob(QStringLiteral("bob"));
    delete alice.omemo;
    alice.omemo          = new OmemoEncryption(&alice.client, storage.get(), storage.get());
    const auto configure = [&] {
        alice.omemo->setNewIdentityTrustLevel(EncryptionTrustLevel::Undecided);
        alice.omemo->setAcceptedSessionBuildingTrustLevels(EncryptionTrustLevel::ManuallyTrusted);
    };
    const auto reopen = [&] {
        delete alice.omemo;
        storage.reset();
        storage     = std::make_unique<PsiOmemoStorage>(dir.path(), QStringLiteral("alice"));
        alice.omemo = new OmemoEncryption(&alice.client, storage.get(), storage.get());
        configure();
    };
    configure();
    const auto ownBare = alice.jid.bare();
    replyOverride      = [&ownBare](const QDomElement &iq, const Jid &) {
        const auto items = iq.firstChildElement(QStringLiteral("pubsub")).firstChildElement(QStringLiteral("items"));
        return iq.attribute(QStringLiteral("to")) == ownBare && !items.isNull()
                 ? error(iq, QStringLiteral("remote-server-timeout"))
                 : QDomElement();
    };
    check(!wait(alice.omemo->setUp(QStringLiteral("Psi")), alice, bob)->success(),
          "first registration unexpectedly succeeded");
    const auto local = storage->allData().ownDevice;
    check(local.has_value(), "registration failure did not preserve the local key material");
    reopen();
    const auto restored = storage->allData().ownDevice;
    check(restored && restored->id == local->id && !restored->registeredProtocols && !restored->registrationAttempts,
          "SQLite treated the first failed registration as an existing announcement");
    replyOverride  = {};
    auto collision = pepDocument.createElementNS(OmemoEncryption::namespaceUri(), QStringLiteral("devices"));
    auto other     = pepDocument.createElementNS(OmemoEncryption::namespaceUri(), QStringLiteral("device"));
    other.setAttribute(QStringLiteral("id"), QString::number(restored->id));
    collision.appendChild(other);
    const auto node = OmemoEncryption::devicesNode();
    const auto item = QStringLiteral("current");
    putPepItem(ownBare, node, item, collision);
    emit alice.client.pubSubManager()->itemPublished(Jid(ownBare), node, PubSubItem(item, collision));
    for (auto endpoint : { &alice, &bob })
        check(wait(endpoint->omemo->setUp(QStringLiteral("Psi")), alice, bob)->success(), "setup failed");
    check(alice.omemo->ownDeviceId() != restored->id
              && storage->allData().ownDevice->publicIdentityKey == local->publicIdentityKey,
          "SQLite restart bypassed collision detection or replaced the identity");
    check(wait(alice.omemo->refreshDevices(bob.jid, false), alice, bob)->success(), "discovery failed");
    for (const auto &d : alice.omemo->devices(bob.jid))
        check(wait(alice.omemo->refreshBundle(bob.jid, d.id, d.protocol, false), alice, bob)->success(),
              "bundle discovery failed");
    for (const auto &d : alice.omemo->devices(bob.jid))
        if (!d.identityKey.isEmpty())
            check(alice.omemo->setTrustLevel(bob.jid, d.identityKey, EncryptionTrustLevel::ManuallyTrusted),
                  "trust write failed");
    QDomDocument doc;
    auto         payload = fingerprint(doc);
    for (int iteration = 0; iteration < 10; ++iteration) {
        for (auto protocol : { OmemoProtocol::Omemo2, OmemoProtocol::Legacy }) {
            if (!alice.omemo->supportedProtocols().testFlag(protocol))
                continue;
            auto outbound = wait(alice.omemo->encryptElement(bob.jid, protocol, payload, { bob.omemo->ownDeviceId() }),
                                 alice, bob);
            check(outbound->success(), "send failed");
            auto read = wait(bob.omemo->decryptElement(alice.jid, outbound->stanza()), alice, bob);
            check(read->success(), "receive failed");
            auto inbound = wait(bob.omemo->encryptElement(alice.jid, protocol, payload, { alice.omemo->ownDeviceId() }),
                                alice, bob);
            check(inbound->success(), "answer failed");
            auto answer = wait(alice.omemo->decryptElement(bob.jid, inbound->stanza()), alice, bob);
            check(answer->success(), "answer receive failed");
        }
        reopen();
        check(storage->allData().ownDevice->registeredProtocols == alice.omemo->supportedProtocols(),
              "successful registration was not persisted per profile");
        check(wait(alice.omemo->setUp(), alice, bob)->success(), "restarted publication failed");
        check(wait(alice.omemo->refreshDevices(bob.jid, false), alice, bob)->success(), "rediscovery failed");
        for (const auto &d : alice.omemo->devices(bob.jid))
            check(d.trust == EncryptionTrustLevel::ManuallyTrusted && d.hasSession, "restart lost trust or session");
    }
    qInfo("Ten SQLite/Iris restart cycles with bidirectional OMEMO 2 and legacy encryption passed");
    pep.clear();
}
