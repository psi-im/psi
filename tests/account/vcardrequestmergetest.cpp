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
    void publicationChecksBothStoresBeforeOverwriting()
    {
        using namespace VCardPublication;
        using Card = XMPP::VCard4::VCard;
        const auto dual = targets(false, true, false);
        const auto pepOnly = targets(false, true, true);
        auto initial = profileWithName(QStringLiteral("Alice"));
        initial.setNickName(QStringList { QStringLiteral("Desktop") });
        const Snapshot opened { initial, Card {} };
        auto current = opened;
        auto check = [&](Targets stores) {
            auto merged = current.pep.value_or(Card {});
            VCardFactory::supplementFromLegacy(merged, current.legacy.value_or(Card {}));
            return checkPublication(stores, opened, current, initial, merged);
        };
        QVERIFY(check(dual) == Check::Ready);

        // A second device modifies just the legacy nickname. The PEP nickname
        // still wins in the form, but publishing both would erase the change.
        current.legacy = profileWithName(QStringLiteral("Alice"));
        current.legacy->setNickName(QStringList { QStringLiteral("Mobile") });
        QVERIFY(check(dual) == Check::Changed);
        QVERIFY(check(pepOnly) == Check::Ready);

        // A successful fallback can show exactly the old card after a read
        // error. Never treat that as permission to replace the unread store.
        current.legacy = initial;
        current.pep.reset();
        QVERIFY(check(dual) == Check::Unavailable);
        current = opened;
        current.legacy.reset();
        QVERIFY(check(dual) == Check::Unavailable);
        QVERIFY(check(pepOnly) == Check::Ready);
        QVERIFY(checkPublication(dual, current, opened, initial, initial) == Check::Unavailable);

        current = opened;
        current.pep->detach();
        current.pep->setNickName(QStringList { QStringLiteral("Mobile") });
        QVERIFY(check(pepOnly) == Check::Changed);
        current.pep.emplace(); // Another device removed the entire card.
        QVERIFY(check(pepOnly) == Check::Changed);
        const Snapshot empty { Card {}, Card {} };
        QVERIFY(checkPublication(dual, empty, empty, profileWithName(QString()), {}) == Check::Ready);
    }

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

    void clearingLastProfileFieldPublishesAnEmptyCard()
    {
        QDomDocument doc;
        const auto named = VCardPublication::profileWithName(QStringLiteral("Alice"));
        const auto fn = named.toXmlElement(doc).firstChildElement(QStringLiteral("fn"));
        QCOMPARE(fn.firstChildElement(QStringLiteral("text")).text(), QStringLiteral("Alice"));

        const auto cleared = VCardPublication::profileWithName(QString());
        QVERIFY(cleared && cleared.isEmpty());
        const auto payload = cleared.toXmlElement(doc);
        QCOMPARE(payload.localName(), QStringLiteral("vcard"));
        QCOMPARE(payload.namespaceURI(), QStringLiteral("urn:ietf:params:xml:ns:vcard-4.0"));
        QVERIFY(!payload.hasChildNodes());
        const auto legacy = cleared.toVCardTemp();
        QVERIFY(!legacy.isNull());
        QVERIFY(legacy.fullName().isEmpty());
    }

    void confirmedLegacyWritesShareOneCachePolicy()
    {
        XMPP::VCard4::VCard card;
        card.setFullName(QStringLiteral("Edited"));
        auto server = XMPP::VCard::makeEmpty();
        server.setFullName(QStringLiteral("Legacy"));
        server.setPhoto("server-photo");
        QVERIFY(VCardFactory::applyPublishedCard(card, server, false));
        QCOMPARE(card.fullName().preferred().data, QStringLiteral("Edited"));
        QCOMPARE(QByteArray(card.photo()), QByteArray("server-photo"));
        QVERIFY(!VCardFactory::applyPublishedCard(card, server, true));
        const auto snapshot = card;
        server.setPhoto({});
        QVERIFY(VCardFactory::applyPublishedCard(card, server, true));
        QVERIFY(card.photo().isEmpty());
        QCOMPARE(QByteArray(snapshot.photo()), QByteArray("server-photo"));
        QCOMPARE(card.fullName().preferred().data, QStringLiteral("Edited"));
        server.setPhotoURI(QStringLiteral("https://example.org/avatar"));
        QVERIFY(VCardFactory::applyPublishedCard(card, server, false));
        QCOMPARE(card.photo().first().data.url, QUrl(QStringLiteral("https://example.org/avatar")));
        XMPP::VCard4::VCard cold;
        QVERIFY(VCardFactory::applyPublishedCard(cold, server, true));
        QCOMPARE(cold.fullName().preferred().data, QStringLiteral("Legacy"));
        QVERIFY(!VCardFactory::applyPublishedCard(cold, {}, true));
    }

    void profileReplyPreservesAnAlreadyConvertedPhoto()
    {
        XMPP::VCard4::VCard fields;
        fields.setFullName(QStringLiteral("New name"));
        const auto original = fields;
        XMPP::VCard4::VCard cached;
        cached.setFullName(QStringLiteral("Old name"));
        cached.setPhoto(XMPP::VCard4::UriValue(QByteArray("converted"), QStringLiteral("image/png")));
        QVERIFY(VCardFactory::applyLegacyPhoto(fields, cached));
        QCOMPARE(QByteArray(fields.photo()), QByteArray("converted"));
        QCOMPARE(fields.fullName().preferred().data, QStringLiteral("New name"));
        QVERIFY(original.photo().isEmpty());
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
