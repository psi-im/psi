/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vcardfactory.h"
#include "ownavatarpresence.h"
#include "iris/xmpp_vcard4.h"
#include "iris/xmpp_vcard.h"

#include <QtTest/QtTest>
#include <QDomDocument>

class VCardRequestMergeTest final : public QObject {
    Q_OBJECT
private slots:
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
