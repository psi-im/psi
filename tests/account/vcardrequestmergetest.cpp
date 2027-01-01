/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vcardfactory.h"
#include "contactnickname.h"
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
    void contactPepNickIsOnlyADisplayFallback()
    {
        using namespace XMPP;
        using Type = PubSubEvent::Type;
        const QString node = QStringLiteral("http://jabber.org/protocol/nick");
        const QString jid = QStringLiteral("alice@example.org");
        QDomDocument doc;
        ContactNickname contact;
        auto apply = [&](const QString &id, const QString &nick) {
            const PubSubItem item(id, VCardPublication::nickPayload(doc, nick));
            return contact.apply(PubSubEvent(Type::Items, node, { item }, {}, {}));
        };
        QCOMPARE(contact.displayName({}, jid), jid);
        QVERIFY(apply("one", "  Alice  "));
        QCOMPARE(contact.displayName({}, jid), QStringLiteral("Alice"));
        QVERIFY(!apply("one", "Alice"));
        QVERIFY(apply("two", "Ally"));
        QCOMPARE(contact.displayName("Local alias", jid), QStringLiteral("Local alias"));
        QCOMPARE(contact.displayName({}, jid), QStringLiteral("Ally"));
        QVERIFY(!contact.apply(PubSubEvent(Type::Items, node, {}, { PubSubRetraction("one") }, {})));
        QCOMPARE(contact.displayName({}, jid), QStringLiteral("Ally"));

        const PubSubItem replacement("three", VCardPublication::nickPayload(doc, "A & B"));
        QVERIFY(contact.apply(PubSubEvent(Type::Items, node, { replacement }, { PubSubRetraction("two") }, {})));
        QCOMPARE(contact.displayName({}, jid), QStringLiteral("A & B"));
        QVERIFY(contact.apply(PubSubEvent(Type::Items, node, {}, { PubSubRetraction("three") }, {})));
        QCOMPARE(contact.displayName({}, jid), jid);
        QCOMPARE(contact.displayName("Local alias", jid), QStringLiteral("Local alias"));

        for (auto type : { Type::Purge, Type::Delete }) {
            QVERIFY(apply("current", "Alice"));
            QVERIFY(contact.apply(PubSubEvent(type, node, {}, {}, {})));
            QCOMPARE(contact.displayName({}, jid), jid);
        }
        QVERIFY(apply("current", "Alice"));
        QVERIFY(apply("current", "   "));
        QCOMPARE(contact.displayName({}, jid), jid);
    }

    void contactPepNickIgnoresMalformedUpdates()
    {
        using namespace XMPP;
        const QString node = QStringLiteral("http://jabber.org/protocol/nick");
        QDomDocument doc;
        ContactNickname contact;
        const auto apply = [&](const QString &name, const QDomElement &payload) {
            return contact.apply(PubSubEvent(PubSubEvent::Type::Items, name,
                                             { PubSubItem("current", payload) }, {}, {}));
        };
        QVERIFY(apply(node, VCardPublication::nickPayload(doc, "Alice")));
        QVERIFY(!apply("urn:test", VCardPublication::nickPayload(doc, "Other")));
        QVERIFY(!apply(node, doc.createElementNS("urn:test", "nick")));
        QVERIFY(!apply(node, doc.createElementNS(node, "other")));
        auto nested = doc.createElementNS(node, "nick");
        nested.appendChild(VCardPublication::nickPayload(doc, "Other"));
        QVERIFY(!apply(node, nested));
        QCOMPARE(contact.displayName({}, {}), QStringLiteral("Alice"));
    }

    void nickChangesPropagateWithoutWritingBackToTheOrigin()
    {
        using namespace VCardPublication;
        const auto editor = nickPlan(NickSource::Editor);
        QVERIFY(!editor.verifyEvent && editor.publishPep && editor.publishCard);
        const auto profile = nickPlan(NickSource::Profile);
        QVERIFY(!profile.verifyEvent && profile.publishPep && !profile.publishCard);
        const auto pep = nickPlan(NickSource::Pep);
        QVERIFY(pep.verifyEvent && !pep.publishPep && pep.publishCard);
        const auto card = nickPlan(NickSource::VCard4);
        QVERIFY(card.verifyEvent && card.publishPep && !card.publishCard);
    }

    void nickPublicationPreservesOtherProfileFields()
    {
        QDomDocument doc;
        const auto nick = QStringLiteral("A & B <3");
        const auto payload = VCardPublication::nickPayload(doc, nick);
        QCOMPARE(payload.namespaceURI(), QStringLiteral("http://jabber.org/protocol/nick"));
        QCOMPARE(payload.localName(), QStringLiteral("nick"));
        QCOMPARE(payload.text(), nick);

        const auto ns = QStringLiteral("vcard-temp");
        auto card = doc.createElementNS(ns, QStringLiteral("vCard"));
        for (const auto &name : { "FN", "PHOTO", "EMAIL" }) {
            auto field = doc.createElementNS(ns, QString::fromLatin1(name));
            field.appendChild(doc.createTextNode(QStringLiteral("unchanged")));
            card.appendChild(field);
        }
        auto extra = doc.createElementNS(QStringLiteral("urn:test"), QStringLiteral("NICKNAME"));
        extra.appendChild(doc.createTextNode(QStringLiteral("private")));
        card.appendChild(extra);
        const auto added = VCardPublication::withNickname(card, nick);
        QCOMPARE(card.childNodes().count(), 4);
        QCOMPARE(added.childNodes().count(), 5);
        QCOMPARE(added.lastChildElement().text(), nick);
        QVERIFY(VCardPublication::withNickname(added, nick) == added);
        const auto changed = VCardPublication::withNickname(added, QStringLiteral("New"));
        QCOMPARE(changed.childNodes().count(), 5);
        QCOMPARE(changed.lastChildElement().text(), QStringLiteral("New"));
        QCOMPARE(changed.childNodes().at(3).toElement().text(), QStringLiteral("private"));
        QCOMPARE(changed.firstChildElement(QStringLiteral("PHOTO")).text(), QStringLiteral("unchanged"));
        QCOMPARE(added.lastChildElement().text(), nick);
        QVERIFY(VCardPublication::withNickname(extra, nick).isNull());
        const auto cleared = VCardPublication::withNickname(changed, {});
        QCOMPARE(cleared.childNodes().count(), 4);
        QVERIFY(VCardPublication::withNickname(cleared, {}) == cleared);
    }

    void modernNicknamePreservesAliasesAndExtensions()
    {
        QDomDocument doc;
        const auto ns = QStringLiteral("urn:ietf:params:xml:ns:vcard-4.0");
        auto card = doc.createElementNS(ns, QStringLiteral("vcard"));
        const auto empty = VCardPublication::withModernNickname(card, {});
        QVERIFY(empty == card);
        auto alias = VCardPublication::withModernNickname(card, QStringLiteral("Alias"));
        auto field = alias.firstChildElement();
        QCOMPARE(field.localName(), QStringLiteral("nickname"));
        QCOMPARE(field.firstChildElement().text(), QStringLiteral("Alias"));
        auto parameters = doc.createElementNS(ns, QStringLiteral("parameters"));
        auto pref = doc.createElementNS(ns, QStringLiteral("pref"));
        pref.appendChild(doc.createTextNode(QStringLiteral("5")));
        parameters.appendChild(pref);
        field.insertBefore(parameters, field.firstChild());
        auto primary = field.cloneNode(true).toElement();
        primary.firstChildElement().firstChildElement().firstChild().setNodeValue(QStringLiteral("1"));
        alias.appendChild(primary);
        auto extra = doc.createElementNS(QStringLiteral("urn:test"), QStringLiteral("nickname"));
        extra.appendChild(doc.createTextNode(QStringLiteral("Private")));
        alias.appendChild(extra);
        const auto nick = QStringLiteral("A & B <3");
        const auto updated = VCardPublication::withModernNickname(alias, nick);
        QCOMPARE(updated.firstChildElement().lastChildElement().text(), QStringLiteral("Alias"));
        QCOMPARE(updated.firstChildElement().nextSiblingElement().lastChildElement().text(), nick);
        QCOMPARE(updated.firstChildElement().nextSiblingElement().firstChildElement().text(), QStringLiteral("1"));
        QCOMPARE(updated.lastChildElement().text(), QStringLiteral("Private"));
        QCOMPARE(primary.lastChildElement().text(), QStringLiteral("Alias"));
        QVERIFY(VCardPublication::withModernNickname(updated, nick) == updated);
        const auto cleared = VCardPublication::withModernNickname(updated, {});
        QCOMPARE(cleared.childNodes().count(), 1);
        QCOMPARE(cleared.firstChildElement().text(), QStringLiteral("Private"));
        QVERIFY(VCardPublication::withModernNickname(extra, nick).isNull());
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
