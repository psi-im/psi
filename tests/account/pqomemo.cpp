// SPDX-License-Identifier: GPL-2.0-or-later
#include "pqomemovault.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QtCrypto>

using namespace XMPP;
class PqTest : public QObject {
    Q_OBJECT
private slots:
    void firstSendReview()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const Jid alice("alice@example.org"), bob("bob@example.org");
        const QByteArray sibling(64, 'a'), phone(64, 'b'), replacement(64, 'c');
        const PqOmemoVault::DeviceKeys reviewed { { alice.bare(), { { 1, sibling } } },
                                                  { bob.bare(), { { 2, phone } } } };
        QMap<QString, QVariantMap> current { { alice.bare(), { { "1", sibling } } },
                                             { bob.bare(), { { "2", replacement } } } };
        {
            PqOmemoVault a(dir.path(), "a", alice);
            QVERIFY(a.open(true));
            QVERIFY(!a.approveReviewed(reviewed, current));
            QVERIFY(a.verifiedKeys(alice.bare()).isEmpty());
            QVERIFY(a.verifiedKeys(bob.bare()).isEmpty());
            current[bob.bare()] = { { "3", phone } };
            QVERIFY(!a.approveReviewed(reviewed, current));
            current[bob.bare()] = { { "2", phone } };
            QVERIFY(a.approveReviewed(reviewed, current));
        }
        PqOmemoVault restored(dir.path(), "a", alice);
        QVERIFY(restored.open(false));
        QCOMPARE(restored.verifiedKeys(alice.bare()), QList<QByteArray> { sibling });
        QCOMPARE(restored.verifiedKeys(bob.bare()), QList<QByteArray> { phone });
    }

    void profileProtection()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const Jid  alice("alice@example.org");
        const auto files = [&] { return QDir(dir.path()).entryInfoList({ "pqomemo-*" }, QDir::Files); };
        QVERIFY(!PqOmemoVault(dir.path(), "a", alice).open(false));
        QVERIFY(files().isEmpty());
        QVERIFY(PqOmemoVault(dir.path(), "a", alice).open(true));
        QCOMPARE(files().size(), 1);
        const auto path = files().first().filePath();
#ifdef Q_OS_UNIX
        const auto owner = QFile::ReadOwner | QFile::WriteOwner;
        const auto other = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther | QFile::WriteOther
            | QFile::ExeOther;
        QCOMPARE(QFile::permissions(path) & (owner | other | QFile::ExeOwner), owner);
        QVERIFY(QFile::setPermissions(path, owner | QFile::ReadGroup));
        QVERIFY(!PqOmemoVault(dir.path(), "a", alice).open(false));
        QVERIFY(QFile::setPermissions(path, owner));
        QVERIFY(PqOmemoVault(dir.path(), "a", alice).open(false));
        const auto target = dir.filePath("target");
        QVERIFY(QFile::rename(path, target));
        QVERIFY(QFile::link(target, path));
        QVERIFY(!PqOmemoVault(dir.path(), "a", alice).open(false));
        QVERIFY(QFile::remove(path));
        QVERIFY(QFile::rename(target, path));
#endif
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray invalid("unknown format");
        QCOMPARE(file.write(invalid), qint64(invalid.size()));
        file.close();
        QVERIFY(!PqOmemoVault(dir.path(), "a", alice).open(false));
        QVERIFY(!PqOmemoVault(dir.path(), "a", alice).open(true));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), invalid);
    }

    void revokeOneDevice()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const Jid        alice("alice@example.org"), bob("bob@example.org");
        const auto       method = PqOmemoEncryption::namespaceUri();
        const QByteArray desktop(64, 'a'), phone(64, 'b');
        {
            PqOmemoVault vault(dir.path(), "a", alice);
            QVERIFY(vault.open(true));
            QVERIFY(vault.setTrustLevel(method, bob, desktop, EncryptionTrustLevel::Authenticated));
            QVERIFY(vault.setTrustLevel(method, bob, phone, EncryptionTrustLevel::Authenticated));
            QCOMPARE(vault.verifiedKeys(bob.bare()).size(), 2);
            QVERIFY(vault.removeTrust(method, bob, desktop));
        }
        PqOmemoVault restored(dir.path(), "a", alice);
        QVERIFY(restored.open(false));
        QCOMPARE(restored.verifiedKeys(bob.bare()), QList<QByteArray> { phone });
        QVERIFY(restored.verifiedKeys(alice.bare()).isEmpty());
    }

    void persistence()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const Jid    alice("alice@example.org"), bob("bob@example.org");
        PqOmemoVault a(dir.path(), "a", alice);
        QVERIFY(a.open(true));
        QVERIFY(!PqOmemoVault(dir.path(), "a", alice).open(false));
        QVERIFY(!PqOmemoVault(dir.path(), "b", alice).exists());
        QVERIFY(!PqOmemoVault(dir.path(), "a", bob).exists());
        const auto   caps = EncryptionMethod::XmppStanza | EncryptionMethod::FullContent;
        QDomDocument doc;
        auto         msg = doc.createElementNS("jabber:client", "message");
        doc.appendChild(msg);
        msg.setAttribute("type", "chat");
        msg.setAttribute("from", alice.bare());
        msg.setAttribute("to", bob.bare());
        auto body = doc.createElementNS("jabber:client", "body");
        body.appendChild(doc.createTextNode("secret"));
        msg.appendChild(body);
        QByteArray        fingerprint;
        quint32           id = 0;
        EncryptionManager sender, receiver;
        QVERIFY(sender.registerMethod(a.method()));
        EncryptedSession *tx = nullptr;
        QDomElement       first;
        {
            PqOmemoVault b(dir.path(), "b", bob);
            QVERIFY(b.open(true));
            id          = b.method()->deviceId();
            fingerprint = b.method()->fingerprint();
            QVERIFY(!a.method()->setBundles(bob, { { id, b.method()->bundle() } }));
            QVERIFY(a.approveReviewed({ { bob.bare(), { { id, fingerprint } } } },
                                      { { bob.bare(), { { QString::number(id), fingerprint } } } }));
            QVERIFY(b.approve(alice, { a.method()->fingerprint() }));
            QVERIFY(a.method()->setBundles(bob, { { id, b.method()->bundle() } }));
            QVERIFY(b.method()->setBundles(alice, { { a.method()->deviceId(), a.method()->bundle() } }));
            QCOMPARE(a.method()->availability(Jid(bob.bare() + "/monocles chat.jImG")),
                     EncryptionMethod::Availability::Available);
            QVERIFY(receiver.registerMethod(b.method()));
            tx       = sender.startSession(a.method()->id(), caps, { });
            auto *rx = receiver.startSession(b.method()->id(), caps, { });
            QVERIFY(tx && rx);
            auto *sent = tx->encrypt(msg);
            QVERIFY(sent->success());
            QVERIFY(!sent->stanza().text().contains("secret"));
            first = sent->stanza();
            QVERIFY(receiver.methodForStanza(first) == b.method());
            auto *opened = rx->decrypt(first);
            QVERIFY2(opened->success(), qPrintable(opened->errorString()));
            QCOMPARE(opened->stanza().firstChildElement("body").text(), QString("secret"));
            QVERIFY(opened->metadata().details.value("bundleChanged").toBool());
            receiver.unregisterMethod(b.method());
            QVERIFY(!receiver.methodForStanza(first));
        }
        QVERIFY(!PqOmemoVault(dir.path(), "b", bob).open(true));
        {
            PqOmemoVault b(dir.path(), "b", bob);
            QVERIFY(b.open(false));
            QCOMPARE(b.method()->deviceId(), id);
            QCOMPARE(b.method()->fingerprint(), fingerprint);
            QCOMPARE(b.trustLevel(b.method()->id(), alice, a.method()->fingerprint()),
                     EncryptionTrustLevel::Authenticated);
            QVERIFY(receiver.registerMethod(b.method()));
            auto *rx = receiver.startSession(b.method()->id(), caps, { });
            QVERIFY(rx);
            QVERIFY(!rx->decrypt(first)->success());
            auto reply = msg.cloneNode(true).toElement();
            reply.setAttribute("from", bob.bare());
            reply.setAttribute("to", alice.bare());
            auto *response = rx->encrypt(reply);
            QVERIFY(response->success());
            QVERIFY(tx->decrypt(response->stanza())->success());
            auto *sent = tx->encrypt(msg);
            QVERIFY(sent->success());
            QVERIFY(rx->decrypt(sent->stanza())->success());
            QVERIFY(b.approve(alice, { }));
            QCOMPARE(b.method()->availability(alice), EncryptionMethod::Availability::Unavailable);
        }
        for (const auto &file : QDir(dir.path()).entryInfoList({ "pqomemo-*" }, QDir::Files)) {
            if (file.fileName().endsWith(".lock"))
                continue;
            QFile f(file.filePath());
            QVERIFY(f.open(QIODevice::ReadWrite));
            auto data             = f.readAll();
            data[data.size() - 1] = char(data.at(data.size() - 1) ^ 1);
            QVERIFY(f.seek(0));
            QCOMPARE(f.write(data), qint64(data.size()));
        }
        QVERIFY(!PqOmemoVault(dir.path(), "b", bob).open(false));
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCA::Initializer qca;
    PqTest           test;
    return QTest::qExec(&test, argc, argv);
}
#include "pqomemo.moc"
