/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vcardfactory.h"
#include "vcardpublication.h"
#include "ownavatarpresence.h"
#include "iris/xmpp_vcard4.h"
#include "iris/xmpp_vcard.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_task.h"

#include <QtTest/QtTest>
#include <QDomDocument>

class VCardRequestMergeTest final : public QObject {
    Q_OBJECT
private slots:
    void profileWaitsForActualWrites()
    {
        class Write final : public XMPP::Task {
        public:
            explicit Write(XMPP::Client *client) : Task(client, true) { }
            using Task::setError;
            using Task::setSuccess;
        };
        XMPP::Client client;
        int completions = 0;
        QStringList errors;
        auto done = [&](const QStringList &result) {
            ++completions;
            errors = result;
        };

        Write legacyOnly(&client);
        VCardPublication::watchWrites(this, { &legacyOnly }, done);
        legacyOnly.setSuccess();
        QCOMPARE(completions, 1);
        QVERIFY(errors.isEmpty());

        Write profile(&client);
        auto avatar = std::make_unique<Write>(&client);
        VCardPublication::watchWrites(this, { &profile, avatar.get() }, done);
        avatar->setSuccess();
        avatar.reset();
        QCOMPARE(completions, 1);
        profile.setError(500, QStringLiteral("rejected"));
        QCOMPARE(completions, 2);
        QCOMPARE(errors, QStringList { QStringLiteral("rejected") });

        auto interrupted = std::make_unique<Write>(&client);
        VCardPublication::watchWrites(this, { nullptr, interrupted.get() }, done);
        QCOMPARE(completions, 2);
        interrupted.reset();
        QCOMPARE(completions, 3);
        QCOMPARE(errors.size(), 2);
    }

    void publicationTargets()
    {
        for (bool pep : { false, true }) {
            for (bool conversion : { false, true }) {
                const auto room = VCardPublication::targets(true, pep, conversion);
                QVERIFY(!room.pep && room.legacy);
            }
        }
        const auto oldServer = VCardPublication::targets(false, false, false);
        QVERIFY(!oldServer.pep && oldServer.legacy);
        const auto independent = VCardPublication::targets(false, true, false);
        QVERIFY(independent.pep && independent.legacy);
        const auto converted = VCardPublication::targets(false, true, true);
        QVERIFY(converted.pep && !converted.legacy);
    }

    void photoOnlyEditPreservesServerXml()
    {
        QDomDocument doc;
        const auto ns = QStringLiteral("vcard-temp");
        auto card = doc.createElementNS(ns, QStringLiteral("vCard"));
        doc.appendChild(card);
        card.setAttribute(QStringLiteral("version"), QStringLiteral("2.0"));
        for (const auto &addr : { QStringLiteral("a@example.org"), QStringLiteral("b@example.org") }) {
            auto email = doc.createElementNS(ns, QStringLiteral("EMAIL"));
            email.appendChild(doc.createTextNode(addr));
            card.appendChild(email);
        }
        auto extension = doc.createElementNS(QStringLiteral("urn:example:unknown"), QStringLiteral("ext:PHOTO"));
        extension.setAttribute(QStringLiteral("keep"), QStringLiteral("yes"));
        card.appendChild(extension);
        card.appendChild(doc.createElementNS(ns, QStringLiteral("PHOTO")));
        const QByteArray bytes("a\0b", 3);
        const auto saved = VCardPublication::withPhoto(card, bytes);
        QCOMPARE(saved.attribute(QStringLiteral("version")), QStringLiteral("2.0"));
        const auto emails = saved.elementsByTagNameNS(ns, QStringLiteral("EMAIL"));
        QCOMPARE(emails.size(), 2);
        QCOMPARE(emails.at(1).toElement().text(), QStringLiteral("b@example.org"));
        const auto photos = saved.elementsByTagNameNS(ns, QStringLiteral("PHOTO"));
        QCOMPARE(photos.size(), 1);
        const auto photo = photos.at(0).toElement();
        QCOMPARE(photo.firstChildElement(QStringLiteral("TYPE")).text(), QStringLiteral("image/png"));
        QCOMPARE(QByteArray::fromBase64(photo.firstChildElement(QStringLiteral("BINVAL")).text().toLatin1()), bytes);
        QCOMPARE(card.elementsByTagNameNS(ns, QStringLiteral("BINVAL")).count(), 0);

        const auto cleared = VCardPublication::withPhoto(saved, {});
        QCOMPARE(cleared.elementsByTagNameNS(ns, QStringLiteral("PHOTO")).count(), 0);
        QCOMPARE(cleared.elementsByTagNameNS(ns, QStringLiteral("EMAIL")).size(), 2);
        const auto unknown = cleared.elementsByTagNameNS(QStringLiteral("urn:example:unknown"), QStringLiteral("PHOTO"));
        QCOMPARE(unknown.at(0).toElement().attribute(QStringLiteral("keep")), QStringLiteral("yes"));
    }

    void profileEditKeepsTheServerPhoto()
    {
        QDomDocument doc;
        const auto ns = QStringLiteral("vcard-temp");
        const auto empty = doc.createElementNS(ns, QStringLiteral("vCard"));
        const auto original = VCardPublication::withPhoto(empty, "authoritative");
        auto fields = doc.createElementNS(ns, QStringLiteral("vCard"));
        fields.appendChild(doc.createElementNS(ns, QStringLiteral("NICKNAME")));
        const auto edited = VCardPublication::withProfile(original, fields);
        QVERIFY(!edited.firstChildElement(QStringLiteral("NICKNAME")).isNull());
        const auto photo = VCardPublication::photoOf(edited);
        QCOMPARE(QByteArray::fromBase64(photo.firstChildElement(QStringLiteral("BINVAL")).text().toLatin1()),
                 QByteArray("authoritative"));
        QVERIFY(VCardPublication::withProfile({}, fields).isNull());
    }

    void photoOnlyEditRequiresAnActualLegacyCard()
    {
        QDomDocument doc;
        QVERIFY(VCardPublication::withPhoto({}, "new").isNull());
        const auto other = doc.createElementNS(QStringLiteral("urn:example:other"), QStringLiteral("vCard"));
        QVERIFY(VCardPublication::withPhoto(other, "new").isNull());
        const auto empty = doc.createElementNS(QStringLiteral("vcard-temp"), QStringLiteral("vCard"));
        QVERIFY(!VCardPublication::withPhoto(empty, "new").firstChildElement(QStringLiteral("PHOTO")).isNull());
    }

    void ownPhotoIsSessionScoped()
    {
        OwnAvatarPresence state;
        QVERIFY(!state.hash());
        const auto login = state.revision();
        QVERIFY(state.update(login, "abc"));
        QCOMPARE(state.hash()->toHex(), QByteArray("a9993e364706816aba3e25717850c26c9cd0d89d"));
        QVERIFY(!state.update(state.revision(), "abc"));
        QVERIFY(state.hash() && !state.hash()->isEmpty());
        const auto previous = state.revision();
        state.reset();
        QVERIFY(!state.update(previous, "old"));
        QVERIFY(!state.hash());
    }

    void outgoingStatusDoesNotContaminateReconnect()
    {
        OwnAvatarPresence state;
        XMPP::Status base;
        base.setPriority(50);
        QVERIFY(!state.forPresence(base).photoHash());
        QVERIFY(state.update(state.revision(), "photo"));
        const auto first = state.forPresence(base);
        QVERIFY(first.photoHash() && !first.photoHash()->isEmpty());
        QCOMPARE(first.priority(), 50);
        QVERIFY(!base.photoHash());
        base.setStatus(QStringLiteral("Away"));
        const auto next = state.forPresence(base);
        QVERIFY(next.photoHash() == first.photoHash());
        state.reset();
        QVERIFY(!state.forPresence(base).photoHash());
        QVERIFY(state.update(state.revision(), {}));
        const auto empty = state.forPresence(base);
        QVERIFY(empty.photoHash() && empty.photoHash()->isEmpty());
    }

    void lateLoginCannotUndoPublication()
    {
        OwnAvatarPresence state;
        const auto login = state.revision();
        QVERIFY(state.update(state.revision(), "new"));
        QVERIFY(!state.update(login, {}));
        QVERIFY(state.hash() && !state.hash()->isEmpty());
        QVERIFY(state.update(state.revision(), {}));
        QVERIFY(state.hash() && state.hash()->isEmpty());
    }

    void convertedAvatarDoesNotMutateOtherSnapshots()
    {
        XMPP::VCard4::VCard card;
        QVERIFY(!VCardFactory::replacePhoto(card, "partial"));
        card.setFullName(QStringLiteral("Keep"));
        card.setPhoto(XMPP::VCard4::UriValue(QByteArray("old"), QStringLiteral("image/jpeg")));
        const auto original = card;
        QVERIFY(VCardFactory::replacePhoto(card, "new"));
        QCOMPARE(QByteArray(original.photo()), QByteArray("old"));
        QCOMPARE(QByteArray(card.photo()), QByteArray("new"));
        QVERIFY(!VCardFactory::replacePhoto(card, "new"));
        const auto published = card;
        QVERIFY(VCardFactory::replacePhoto(card, {}));
        QVERIFY(card.photo().isEmpty());
        QVERIFY(!VCardFactory::replacePhoto(card, {}));
        QCOMPARE(QByteArray(published.photo()), QByteArray("new"));
        QCOMPARE(card.fullName().preferred().data, QStringLiteral("Keep"));
    }

    void fullAndPhotoOnlyRequestModes()
    {
        using F = VCardFactory;
        QVERIFY(F::shouldFetchModern({}));
        QVERIFY(F::shouldFetchModern(F::Cache));
        QVERIFY(F::shouldFetchModern(F::Silent));
        QVERIFY(!F::shouldFetchModern(F::PhotoOnly));
        QVERIFY(!F::shouldFetchModern(F::ForceVCardTemp));
        QVERIFY(!F::shouldFetchModern(F::MucRoom));
        QVERIFY(!F::shouldFetchModern(F::MucUser));
        QVERIFY(!F::shouldFetchModern(F::PhotoOnly | F::Silent));
    }
    void modernFieldsWinAndLegacyFillsGaps()
    {
        XMPP::VCard4::VCard modern;
        modern.setFullName(QStringLiteral("Modern"));
        XMPP::VCard4::VCard legacy;
        legacy.setFullName(QStringLiteral("Old name"));
        legacy.setNickName(QStringList { QStringLiteral("Old nickname") });
        legacy.setEmails(QStringLiteral("old@example.org"));
        legacy.setPhoto(XMPP::VCard4::UriValue(QByteArray("photo-pixels"), QStringLiteral("image/png")));

        const auto original = modern;
        VCardFactory::supplementFromLegacy(modern, legacy);
        QCOMPARE(modern.fullName().preferred().data, QStringLiteral("Modern"));
        QCOMPARE(modern.nickName().preferred().data.value(0), QStringLiteral("Old nickname"));
        QCOMPARE(modern.emails().preferred().data, QStringLiteral("old@example.org"));
        QCOMPARE(QByteArray(modern.photo()), QByteArray("photo-pixels"));
        QVERIFY(original.nickName().isEmpty()); // Copy-on-write preserved the original.
    }

    void legacyIsUsedIfPepHasNoCard()
    {
        XMPP::VCard4::VCard modern;
        XMPP::VCard4::VCard legacy;
        legacy.setFullName(QStringLiteral("Legacy only"));
        VCardFactory::supplementFromLegacy(modern, legacy);
        QCOMPARE(modern.fullName().preferred().data, QStringLiteral("Legacy only"));
    }

    void embeddedLegacyPhotoWinsOverModernUriOnlyPhoto()
    {
        XMPP::VCard4::VCard modern;
        modern.setFullName(QStringLiteral("Modern"));
        modern.setPhoto(XMPP::VCard4::UriValue(QStringLiteral("https://example.org/photo")));
        XMPP::VCard4::VCard legacy;
        legacy.setPhoto(XMPP::VCard4::UriValue(QByteArray("embedded"), QStringLiteral("image/jpeg")));
        VCardFactory::supplementFromLegacy(modern, legacy);
        QCOMPARE(modern.fullName().preferred().data, QStringLiteral("Modern"));
        QCOMPARE(QByteArray(modern.photo()), QByteArray("embedded"));
    }

    void avatarRefreshRetainsAllExistingFields()
    {
        XMPP::VCard4::VCard cached;
        cached.setFullName(QStringLiteral("Still modern"));
        cached.setNickName(QStringList { QStringLiteral("Nick") });
        cached.setPhoto(XMPP::VCard4::UriValue(QByteArray("old-photo"), QStringLiteral("image/jpeg")));

        // XMPP::VCard's default constructor creates a null card; its setters
        // require initialized data. Parse the same legacy XML as a real IQ.
        QDomDocument doc;
        const QDomElement root = doc.createElementNS(QStringLiteral("vcard-temp"), QStringLiteral("vCard"));
        doc.appendChild(root);
        XMPP::VCard temp = XMPP::VCard::fromXml(root);
        QVERIFY(!temp.isNull());
        temp.setFullName(QStringLiteral("Stale old name"));
        temp.setPhoto(QByteArray("new-photo"));
        XMPP::VCard4::VCard incoming;
        incoming.fromVCardTemp(temp);

        QVERIFY(VCardFactory::applyLegacyPhoto(cached, incoming));
        QCOMPARE(cached.fullName().preferred().data, QStringLiteral("Still modern"));
        QCOMPARE(cached.nickName().preferred().data.value(0), QStringLiteral("Nick"));
        QCOMPARE(QByteArray(cached.photo()), QByteArray("new-photo"));
    }

    void missingPhotoDoesNotEraseCachedPhotoOrOtherData()
    {
        XMPP::VCard4::VCard cached;
        cached.setFullName(QStringLiteral("Modern"));
        cached.setPhoto(XMPP::VCard4::UriValue(QByteArray("original"), QStringLiteral("image/jpeg")));
        XMPP::VCard4::VCard legacy;
        legacy.setFullName(QStringLiteral("Legacy no photo"));
        QVERIFY(!VCardFactory::applyLegacyPhoto(cached, legacy));
        QCOMPARE(cached.fullName().preferred().data, QStringLiteral("Modern"));
        QCOMPARE(QByteArray(cached.photo()), QByteArray("original"));
    }
};

QTEST_GUILESS_MAIN(VCardRequestMergeTest)
#include "vcardrequestmergetest.moc"
