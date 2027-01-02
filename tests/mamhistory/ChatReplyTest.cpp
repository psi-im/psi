/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "chatreply.h"
#include "historymessageextras.h"
#include "messageforward.h"
#include "forwardbatch.h"
#include "mediadownloadpolicy.h"
#include <QtTest>
#include <iris/xmpp.h>
#include <iris/xmpp_clientstream.h>
#include <iris/xmpp_forwarding.h>
#include <iris/xmpp_message.h>
using namespace XMPP;

class ReplyConnector : public Connector {
public:
    void        setOptHostPort(const QString &, quint16) override { }
    void        connectToServer(const QString &) override { }
    ByteStream *stream() const override { return nullptr; }
    void        done() override { }
};

class ChatReplyTest : public QObject {
    Q_OBJECT
private slots:
    void forwardBatchRetriesOnlyUnsubmittedRecipients()
    {
        ForwardBatch<QString> batch;
        batch.add(0);
        batch.add(1);
        batch.add(0);
        batch.add(1);
        batch.published("first");
        batch.failPublication("upload failed");
        QCOMPARE(batch.destination(), 1);
        QCOMPARE(batch.nextFile(), 0);
        batch.published("other");
        batch.published("another");
        batch.finish();
        QCOMPARE(batch.publicationError(), QString("upload failed"));
        batch.finish(batch.publicationError());
        QCOMPARE(batch.uploads().value(1), QString("another"));
        batch.finish("offline");
        QVERIFY(batch.done());
        QCOMPARE(batch.errors().size(), 3);

        batch.retry();
        QCOMPARE(batch.destination(), 0);
        QVERIFY(batch.publicationError().isEmpty());
        QCOMPARE(batch.nextFile(), 1);
        QCOMPARE(batch.uploads().value(0), QString("first"));
        batch.published("second");
        batch.finish();
        QCOMPARE(batch.destination(), 2);
        QCOMPARE(batch.uploads().value(1), QString("second"));
        batch.finish("offline");
        QCOMPARE(batch.destination(), 3);
        QCOMPARE(batch.uploads().value(0), QString("other"));
        batch.finish();
        QVERIFY(batch.done());
        batch.retry();
        QCOMPARE(batch.destination(), 2);
        batch.finish();
        QVERIFY(batch.done());
        QVERIFY(batch.errors().isEmpty());
    }

    void forwardFilesRequireACompleteNewSet()
    {
        const auto upload = [](const QString &base, const QString &name) {
            MediaSharing media;
            media.file.setName(name);
            media.file.setMediaType("text/plain");
            media.file.setSize(3);
            media.file.addHash(Hash::from(Hash::Sha256, name.toUtf8()));
            media.sources.append(base + name);
            Reference ref(Reference::Data, base + name);
            ref.setMediaSharing(media);
            return ref;
        };
        const QString caption = QString::fromUtf8("🦊 documents");
        const QString old = "https://original.example/private/";
        const QString fresh = "https://upload.example/";
        const QMap<int, Reference> original { { 0, upload(old, "one") }, { 1, upload(old, "two") } };
        const auto source = MessageFileShares::composePlain(caption, original, {});
        const auto files = MessageForward::publicFiles(source, false, false);
        QVERIFY(files);
        QCOMPARE(files->items.size(), 2);
        QCOMPARE(files->caption, caption);
        const auto quote = MessageForward::compose(Jid("third@example.org"), Jid("alice@example.org"),
                                                   "src", files->caption, {}, true);
        QMap<int, Reference> copies { { 0, upload(fresh, "one") } };
        QVERIFY(MessageForward::withPublications(quote, *files, copies, {}).isNull());
        copies.insert(1, upload(fresh, "bad"));
        QVERIFY(MessageForward::withPublications(quote, *files, copies, {}).isNull());
        copies.insert(1, upload(fresh, "two"));
        const auto result = MessageForward::withPublications(quote, *files, copies, {});
        QCOMPARE(MessageFileShares::forDisplay(result).files.size(), 2);
        QCOMPARE(MessageForward::plainText(result).count(caption), 1);
        ReplyConnector connector;
        ClientStream stream(&connector);
        const auto wire = result.toStanza(&stream).toString();
        QVERIFY(!wire.contains("original.example"));
        QVERIFY(wire.contains(fresh + "one") && wire.contains(fresh + "two"));
        const auto extra = MessageFileShares::composePlain(caption + " " + old + "secret", original, {});
        QVERIFY(!MessageForward::publicFiles(extra, false, false));
    }

    void noCopySurvivesHistory()
    {
        Message source;
        source.setBody("private");
        source.setProcessingHints(Message::NoCopy);
        Message restored;
        HistoryMessageExtras::restore(HistoryMessageExtras::encode(source), restored);
        QVERIFY(restored.processingHints().testFlag(Message::NoCopy));
    }

    void forwardingReplyKeepsOnlyTheIncludedExcerpt()
    {
        Message reply;
        const auto excerpt = QString::fromUtf8("🦊 e\u0301");
        const auto answer = QStringLiteral("> literal\nmy answer");
        reply.setBody(answer);
        applyMessageReply(reply, ChatReply { "private-reply-id", "peer@example.org", "Nick", excerpt });
        QCOMPARE(messageReplyBody(reply), answer);
        const auto text = MessageForward::sourceText(reply, false, false);
        QCOMPARE(text.count(excerpt), 1);
        QVERIFY(text.endsWith(answer));
        QVERIFY(!text.contains("private-reply-id"));
        const auto sent = MessageForward::compose(Jid("b@example.org"), Jid("a@example.org"), "outer", text, {}, true);
        QVERIFY(!sent.forwarded().message().reply().isValid());
        QVERIFY(sent.forwarded().message().fallbacks().isEmpty());
        QCOMPARE(MessageForward::plainText(sent).count(excerpt), 1);
        Message missing;
        missing.setBody(answer);
        missing.setReply(reply.reply());
        QCOMPARE(MessageForward::sourceText(missing, false, false), answer);
        missing.setFallbacks({ { "urn:xmpp:reply:0", { { 0, 10000 } }, {} } });
        QCOMPARE(MessageForward::sourceText(missing, false, false), answer);
    }

    void forwardFormattingSurvivesHistoryWithoutActiveMarkup()
    {
        const auto text = QString::fromUtf8("Hi 🦊");
        const auto styles = QByteArray::fromHex("0101000606");
        Message rich;
        rich.setBody(text);
        QVERIFY(Forwarding::setTextStyles(rich, styles));
        QCOMPARE(MessageForward::sourceText(rich, false, true), text);
        QVERIFY(MessageForward::sourceText(rich, true, true).isEmpty());
        const Jid to("bob@example.org"), author("alice@example.org");
        const auto sent = MessageForward::compose(to, author, "id", text, {}, true, false, styles);
        const auto saved = HistoryMessageExtras::encode(sent);
        QVERIFY(!saved.contains("<strong>"));
        Message restored;
        HistoryMessageExtras::restore(saved, restored);
        QCOMPARE(MessageForward::quote(restored).styles, styles);
        QCOMPARE(MessageForward::quote(restored).text, text);
        QVERIFY(!Forwarding::setTextStyles(rich, QByteArray::fromHex("0101000601")));
        QVERIFY(!Forwarding::setTextStyles(rich, QByteArray(text.size(), char(8))));
        for (bool structured : { true, false }) {
            const auto literal = MessageForward::compose(to, author, "id", "*literal*", {}, structured, true);
            QVERIFY(structured ? MessageForward::quote(literal).unstyled : literal.stylingDisabled());
            Message archived;
            HistoryMessageExtras::restore(HistoryMessageExtras::encode(literal), archived);
            QVERIFY(structured ? MessageForward::quote(archived).unstyled : archived.stylingDisabled());
            QVERIFY(MessageForward::plainText(literal).contains("*literal*"));
        }
    }

    void flattenNestedForwardOnce()
    {
        auto msg = MessageForward::compose(Jid("a@example.org"), Jid("room@example.org/" + QString(400, 'x')),
                                           "inner", "original", {}, true);
        msg.setBody("comment");
        const auto text = MessageForward::sourceText(msg, false, false);
        QCOMPARE(text.count("original"), 1);
        QVERIFY(text.endsWith("> original\ncomment"));
        QVERIFY(text.indexOf('\n') <= 256);
        const auto sent = MessageForward::compose(Jid("b@example.org"), Jid("a@example.org"), "outer", text, {}, true);
        QVERIFY(!MessageForward::hasQuote(sent.forwarded().message()));
    }

    void forwardOnlyApprovedText()
    {
        Message m;
        const auto text = QString::fromUtf8("  /me  🦊\n\nhttps://example.org/  ");
        m.setBody(text);
        m.setProcessingHints(Message::NoStore);
        QCOMPARE(MessageForward::sourceText(m, false, false), text);
        QVERIFY(MessageForward::sourceText(m, false, true).isNull());
        auto blocked = [](const QString &s) { return !s.isNull() && s.isEmpty(); };
        QVERIFY(blocked(MessageForward::sourceText(m, true, false)));
        m.setProcessingHints(Message::NoCopy);
        QVERIFY(blocked(MessageForward::sourceText(m, false, false)));
        Forwarding quote;
        quote.setType(Forwarding::ForwardedMessage);
        Message outer;
        outer.setBody("caption");
        for (const auto &key : { QString("AESGCM://files.example/key#secret"),
                                 QString("xmpp:peer@example.org?jingle;id=psi-omemo-secret") }) {
            Message inner;
            inner.setBody(key);
            quote.setMessage(inner);
            outer.setForwarded(quote);
            QVERIFY(blocked(MessageForward::sourceText(outer, false, false)));
            for (bool structured : { false, true })
                QVERIFY(MessageForward::compose(Jid("bob@example.org"), Jid("a@example.org"), "id",
                                                "caption " + key, {}, structured).isNull());
        }
    }

    void identicalTextDoesNotIdentifyTheAuthorOrDestination()
    {
        const Jid a("room@example.org/Alice"), b("room@example.org/Bob");
        const Jid first("one@example.org"), second("two@example.org");
        const auto stamp = QDateTime::fromMSecsSinceEpoch(10000);
        auto one = MessageForward::compose(first, a, "same", "hello", stamp, true);
        auto two = MessageForward::compose(second, b, "same", "hello", stamp.addSecs(5), true);
        one.setId("out-1");
        two.setId("out-2");
        QCOMPARE(one.id(), QString("out-1"));
        QCOMPARE(one.to().full(), first.full());
        QCOMPARE(two.to().full(), second.full());
        QCOMPARE(one.forwarded().message().from().full(), a.full());
        QCOMPARE(two.forwarded().message().from().full(), b.full());
        QCOMPARE(two.forwarded().timeStamp(), stamp.addSecs(5));
        QVERIFY(!MessageForward::quote(two).hasReference());
    }

    void composeForwardUsesEitherStructuredQuoteOrPlainText()
    {
        const Jid recipient("peer@example.org");
        const Jid author("room@example.org/Alice");
        const auto time = QDateTime::fromString("2026-01-02T03:04:05.678Z", Qt::ISODateWithMs);
        const auto text = QStringLiteral("one\ntwo");
        const auto structured = MessageForward::compose(recipient, author, "source", text, time, true);
        QVERIFY(MessageForward::hasQuote(structured));
        QVERIFY(structured.requiresFullContentEncryption());
        QCOMPARE(structured.to().full(), recipient.full());
        QVERIFY(structured.id().isEmpty());
        QVERIFY(structured.body().isEmpty());
        QCOMPARE(structured.forwarded().message().id(), QStringLiteral("source"));
        QCOMPARE(structured.forwarded().message().from().full(), author.full());
        QCOMPARE(structured.forwarded().timeStamp(), time);
        const auto quote = MessageForward::quote(structured);
        QCOMPARE(quote.text, text);
        QVERIFY(!quote.hasReference());

        const auto fallback = MessageForward::compose(recipient, author, "source", text, time, false);
        QVERIFY(!MessageForward::hasQuote(fallback));
        QVERIFY(!fallback.requiresFullContentEncryption());
        QCOMPARE(fallback.body(), MessageForward::plainText(structured));
        QVERIFY(fallback.body().contains(author.full()));
        QVERIFY(fallback.body().endsWith(QStringLiteral("\n> one\n> two")));
        ReplyConnector connector;
        ClientStream   stream(&connector);
        QVERIFY(fallback.toStanza(&stream).element().firstChildElement("forwarded").isNull());
    }

    void forwardFileSizeDoesNotRequireCacheAdmission()
    {
        const auto half = MediaDownloadPolicy::TemporaryLimit;
        for (quint64 size : { half, half + 1, quint64(std::numeric_limits<qint64>::max()) + 1 }) {
            const QString url = "https://original.example/file";
            MediaSharing media;
            media.file.setName("large.bin");
            media.file.setMediaType("application/octet-stream");
            media.file.setSize(size);
            media.file.addHash(Hash::from(Hash::Sha256, QByteArray("test")));
            media.sources.append(url);
            Reference ref(Reference::Data, url);
            ref.setMediaSharing(media);
            const auto source = MessageFileShares::composePlain({}, { { 0, ref } }, {});
            const auto file = MessageForward::publicFiles(source, false, false);
            if (size > quint64(std::numeric_limits<qint64>::max())) {
                QVERIFY(!file);
                continue;
            }
            QVERIFY(file);
            QCOMPARE(file->items.first().size, size);
            QCOMPARE(MediaDownloadPolicy::needsDestination(file->items.first().size), size > half);
        }
    }

    void forwardPublicFileUsesOnlyTheNewPublication()
    {
        const QString oldUrl = "https://original.example/private?token=secret";
        const QString newUrl = "https://destination.example/new";
        const auto hash = Hash::from(Hash::Sha256, QByteArray("abc"));
        const auto upload = [&](const QString &url) {
            MediaSharing media;
            media.file.setName("test.txt");
            media.file.setMediaType("text/plain");
            media.file.setSize(3);
            media.file.addHash(hash);
            media.sources.append(url);
            Reference ref(Reference::Data, url);
            ref.setMediaSharing(media);
            return ref;
        };
        const QString caption = QString::fromUtf8("🦊 document");
        auto source = MessageFileShares::composePlain(caption, { { 0, upload(oldUrl) } }, {});
        const auto selected = MessageForward::publicFiles(source, false, false);
        QVERIFY(selected);
        QCOMPARE(selected->caption, caption);
        QCOMPARE(selected->items.first().sha256, hash.data());
        QVERIFY(!MessageForward::publicFiles(source, true, false));
        QVERIFY(!MessageForward::publicFiles(source, false, true));
        ReplyConnector connector;
        ClientStream stream(&connector);
        for (bool structured : { false, true }) {
            const auto quote = MessageForward::compose(Jid("third@example.org"), Jid("alice@example.org"),
                                                       "src", selected->caption, {}, structured);
            const auto result = MessageForward::withPublications(quote, *selected, { { 0, upload(newUrl) } }, {});
            QVERIFY(!result.isNull());
            QCOMPARE(result.to().bare(), QString("third@example.org"));
            QCOMPARE(MessageForward::hasQuote(result), structured);
            QCOMPARE(MessageForward::plainText(result).count(caption), 1);
            const auto wire = result.toStanza(&stream).toString();
            QVERIFY(!wire.contains("original.example") && !wire.contains("secret"));
            QVERIFY(wire.contains(newUrl));
            QCOMPARE(MessageFileShares::forDisplay(result).files.size(), 1);
            QVERIFY(MessageForward::withPublications(quote, *selected, { { 0, upload("http://unsafe.example/file") } }, {}).isNull());
        }
        source.setProcessingHints(Message::NoCopy);
        QVERIFY(!MessageForward::publicFiles(source, false, false));
        source.setProcessingHints({});
        source.setWasEncrypted(true);
        QVERIFY(!MessageForward::publicFiles(source, false, false));
    }

    void passiveGallerySurvivesHistoryWithoutBecomingFileShares()
    {
        Forwarding::Attachment document, voice, video;
        document.name = "report.pdf";
        document.size = 9007199254740993ULL;
        voice.name = "voice.ogg";
        voice.description = "spoken reply";
        voice.amplitudes = QByteArray::fromHex("0005ff");
        voice.durationMs = 64000;
        video.mediaType = "video/mp4";
        video.width = 1920;
        video.height = 1080;
        Message inner;
        Forwarding::setAttachments(inner, { document, voice, video });
        Forwarding forward;
        forward.setType(Forwarding::ForwardedMessage);
        forward.setMessage(inner);
        Message outer;
        outer.setForwarded(forward);
        const auto saved = HistoryMessageExtras::encode(outer);
        Message restored;
        HistoryMessageExtras::restore(saved, restored);
        QVERIFY(MessageForward::hasQuote(restored));
        const auto source = restored.forwarded().message();
        QVERIFY(!MessageFileShares::hasFileShares(source));
        QVERIFY(MessageFileShares::forDisplay(source).files.isEmpty());
        QVERIFY(MessageFileShares::forDisplay(restored).files.isEmpty());
        QVERIFY(MessageForward::sourceText(restored, false, false).isEmpty());
        const auto files = Forwarding::attachments(source);
        QCOMPARE(files.size(), 3);
        QVERIFY(files.first().size == document.size);
        QCOMPARE(files.at(1).amplitudes, voice.amplitudes);
        const auto preview = MessageForward::quote(restored);
        QCOMPARE(preview.contentFingerprint, MessageForward::quote(outer).contentFingerprint);
        QVERIFY(preview.unstyled);
        const auto lines = preview.text.split('\n');
        QCOMPARE(lines.size(), 3);
        QVERIFY(lines.first().contains("report.pdf") && lines.first().contains("download unavailable"));
        QVERIFY(lines.at(1).contains("1:04") && lines.at(1).contains("spoken reply"));
        QVERIFY(lines.last().contains("1920 × 1080"));
        QVERIFY(MessageForward::plainText(restored).contains("video/mp4"));
    }

    void corruptAttachmentHistoryCannotIntroduceSources()
    {
        const QJsonObject file { { "name", "/private/path" }, { "type", "text/plain" },
                                 { "url", "https://example.org/private" }, { "samples", QString(4096, 'A') } };
        Message source;
        source.setBody("caption");
        QJsonArray items { file };
        MessageForward::restoreAttachments(source, items);
        const auto restored = Forwarding::attachments(source);
        QCOMPARE(restored.size(), 1);
        QVERIFY(restored.first().name.isEmpty() && restored.first().amplitudes.isEmpty());
        QVERIFY(!MessageFileShares::hasFileShares(source));
        while (items.size() <= Forwarding::MaxAttachments)
            items.append(file);
        Message clean;
        clean.setBody("keep");
        MessageForward::restoreAttachments(clean, items);
        QVERIFY(Forwarding::attachments(clean).isEmpty());
        QCOMPARE(clean.body(), QString("keep"));
    }

    void multilingualQuoteSurvivesHistory()
    {
        Message inner;
        inner.setLang("de");
        inner.setBody("");
        inner.setBody("hello", "en");
        inner.setBody("bonjour", "fr");
        inner.setBody("salut", "fr-CA");
        inner.setSubject("Sujet", "fr");
        inner.setStylingDisabled(true);
        Forwarding quote;
        quote.setType(Forwarding::ForwardedMessage);
        quote.setMessage(inner);
        Message outer;
        outer.setBody("comment");
        outer.setForwarded(quote);
        const auto json = HistoryMessageExtras::encode(outer);
        Message copy;
        HistoryMessageExtras::restore(json, copy);
        const auto restored = copy.forwarded().message();
        QCOMPARE(restored.bodyMap(), inner.bodyMap());
        QCOMPARE(restored.subjectMap(), inner.subjectMap());
        QCOMPARE(restored.lang(), inner.lang());
        QVERIFY(restored.stylingDisabled());
        QVERIFY(!copy.forwarded().timeStamp().isValid());
        const auto exact = MessageForward::quote(copy, "fr_CA");
        QCOMPARE(exact.text, QString("Sujet\nsalut"));
        QCOMPARE(MessageForward::quote(outer, "fr_CA").contentFingerprint, exact.contentFingerprint);
        QCOMPARE(MessageForward::quote(copy, "fr-BE").text, QString("Sujet\nbonjour"));
        QCOMPARE(MessageForward::selectText(restored.bodyMap(), "it"), QString("hello"));
        QCOMPARE(MessageForward::quote(copy, "en").contentFingerprint, exact.contentFingerprint);
        QVERIFY(MessageForward::plainText(copy, "fr-CA").contains("> Sujet\n> salut"));
        inner.setBody("AESGCM://private", "ru");
        QVERIFY(MessageForward::restricted(inner));
        QVERIFY(MessageForward::quote(outer, "fr_CA").contentFingerprint != exact.contentFingerprint);
    }

    void storedQuoteUsesXmppTimestampRules()
    {
        const auto restore = [](const QString &stamp) {
            const QJsonObject quote { { "body", "quoted" }, { "stamp", stamp } };
            const QJsonObject extra { { "psi:decoded", true }, { "urn:xmpp:forward:0", quote } };
            Message message;
            message.setBody("comment");
            HistoryMessageExtras::restore(QString::fromUtf8(QJsonDocument(extra).toJson()), message);
            return message;
        };
        const auto valid = restore("2026-01-01T02:30:00.125+02:30");
        QCOMPARE(valid.forwarded().timeStamp().toUTC().toString(Qt::ISODateWithMs), QString("2026-01-01T00:00:00.125Z"));
        const auto invalid = restore("2026-01-01T02:30Z");
        QVERIFY(!MessageForward::hasQuote(invalid));
        QCOMPARE(invalid.body(), QString("comment"));
    }

    void subjectOnlyAndLegacyQuotes()
    {
        Message outer;
        Message inner;
        inner.setSubject("topic");
        Forwarding forward;
        forward.setType(Forwarding::ForwardedMessage);
        forward.setMessage(inner);
        outer.setForwarded(forward);
        Message copy;
        const auto json = HistoryMessageExtras::encode(outer);
        HistoryMessageExtras::restore(json, copy);
        QCOMPARE(MessageForward::quote(copy).text, QString("topic"));
        auto extra = QJsonDocument::fromJson(json.toUtf8()).object();
        QCOMPARE(extra.value("urn:xmpp:forward:0").toObject().value("body").toString(), QString("topic"));
        extra.insert("urn:xmpp:forward:0", QJsonObject { { "body", "old" }, { "unknown", true } });
        HistoryMessageExtras::restore(QString::fromUtf8(QJsonDocument(extra).toJson()), copy);
        QCOMPARE(MessageForward::quote(copy).text, QString("old"));
        extra.insert("urn:xmpp:forward:0", QJsonObject { { "version", 2 }, { "bodies", QJsonObject{{"bad tag", "secret"}} } });
        HistoryMessageExtras::restore(QString::fromUtf8(QJsonDocument(extra).toJson()), copy);
        QVERIFY(!MessageForward::hasQuote(copy));
    }

    void encryptedForwardWithoutCommentRestoresOnlyQuotedTextAndProvenance()
    {
        Message inner;
        inner.setFrom(Jid("room@example.org/Alice"));
        inner.setId("quoted");
        inner.setBody(QString::fromUtf8("Первая строка 🦊\n<second>"));
        inner.setRetraction("unrelated");
        inner.setMarkable(true);
        Forwarding quote;
        quote.setType(Forwarding::ForwardedMessage);
        quote.setMessage(inner);
        quote.setTimeStamp(QDateTime::fromString("2026-01-02T03:04:05.678Z", Qt::ISODateWithMs));

        Message outer(Jid("me@example.org"));
        outer.setFrom(Jid("peer@example.org/mobile"));
        outer.setId("outer");
        outer.setWasEncrypted(true);
        outer.setForwarded(quote);
        Message restored;
        HistoryMessageExtras::restore(HistoryMessageExtras::encode(outer), restored);
        QVERIFY(restored.wasEncrypted());
        QCOMPARE(restored.id(), outer.id());
        QCOMPARE(restored.from().full(), outer.from().full());
        QVERIFY(restored.body().isEmpty());
        QVERIFY(!restored.reply().isValid());
        QVERIFY(restored.retraction().isEmpty());
        QCOMPARE(restored.forwarded().type(), Forwarding::ForwardedMessage);
        QCOMPARE(restored.forwarded().timeStamp(), quote.timeStamp());
        const auto text = restored.forwarded().message();
        QCOMPARE(text.from().full(), inner.from().full());
        QCOMPARE(text.id(), inner.id());
        QCOMPARE(text.body(), inner.body());
        QVERIFY(text.originId().isEmpty());
        QVERIFY(text.retraction().isEmpty());
        QVERIFY(!text.isMarkable());
    }

    void carbonsAndFailedDecryptionAreNotArchivedAsQuotes()
    {
        Message inner;
        inner.setBody("untrusted");
        Forwarding forwarding;
        forwarding.setType(Forwarding::ForwardedCarbonsReceived);
        forwarding.setMessage(inner);
        Message outer(Jid("me@example.org"));
        outer.setForwarded(forwarding);
        QVERIFY(!HistoryMessageExtras::encode(outer).contains(inner.body()));

        forwarding.setType(Forwarding::ForwardedMessage);
        outer.setForwarded(forwarding);
        outer.setDecryptionFailure(Message::DecryptionFailure::Failed);
        QVERIFY(!HistoryMessageExtras::encode(outer).contains(inner.body()));
    }

    void explicitReplyUsesTargetThread()
    {
        ReplyConnector connector;
        ClientStream stream(&connector);
        Message message(Jid("peer@example.org"));
        message.setType(Message::Type::Chat);
        message.setBody(QStringLiteral("answer"));
        message.setThread(QStringLiteral("newer"), true);
        ChatReply reply { "target", "peer@example.org", "Peer", "question" };
        reply.thread = QStringLiteral("original");
        applyMessageReply(message, reply);
        Message received;
        QVERIFY(received.fromStanza(message.toStanza(&stream)));
        QCOMPARE(received.thread(), reply.thread);
        Message restored;
        restored.setBody(received.body());
        HistoryMessageExtras::restore(HistoryMessageExtras::encode(received), restored);
        QCOMPARE(restored.thread(), reply.thread);

        reply.thread.clear();
        applyMessageReply(message, reply);
        QVERIFY(message.thread().isEmpty());
    }

    void wireAndLocalHistoryRetainReplyAndUnicodeFallback()
    {
        ReplyConnector connector;
        ClientStream   stream(&connector);
        Message        outgoing(Jid("room@example.org"));
        outgoing.setType(Message::Type::Groupchat);
        outgoing.setId("new-message");
        outgoing.setBody(QString::fromUtf8("Ответ 🦊"));
        ChatReply reply { "room-stanza-id", "room@example.org/Алиса", "Алиса", QString::fromUtf8("Цитата 🦊\nстрока") };
        applyMessageReply(outgoing, reply);
        const auto stanza = outgoing.toStanza(&stream);
        Message    received;
        QVERIFY(received.fromStanza(stanza));
        QCOMPARE(received.reply().id, reply.id);
        QCOMPARE(received.reply().to.full(), reply.to);
        QCOMPARE(messageReplyBody(received), QString::fromUtf8("Ответ 🦊"));
        QVERIFY(messageReply(received).text.contains(reply.text));
        QVERIFY(received.body().startsWith(QLatin1Char('>')));
        const auto range = received.bodyFallbacks("urn:xmpp:reply:0").first();
        int        from, to;
        QVERIFY(range.toUtf16(received.body(), from, to));
        QCOMPARE(received.body().mid(to), QString::fromUtf8("Ответ 🦊"));
        QVERIFY(to > range.end); // Non-BMP characters occupy two UTF-16 units.

        Message restored;
        restored.setBody(received.body());
        HistoryMessageExtras::restore(HistoryMessageExtras::encode(received), restored);
        QCOMPARE(restored.reply().id, reply.id);
        QCOMPARE(restored.reply().to.full(), reply.to);
        QCOMPARE(messageReplyBody(restored), QString::fromUtf8("Ответ 🦊"));
        Message oldHistory;
        oldHistory.setBody("Old history");
        HistoryMessageExtras::restore("{\"jabber:x:oob\":[[\"https://example.org/file\"]]}", oldHistory);
        QVERIFY(!oldHistory.reply().isValid());
        QCOMPARE(oldHistory.body(), QString("Old history"));
        QCOMPARE(oldHistory.urlList().size(), 1);
    }

    void imageOnlyReplyKeepsSafeFallbackAndHistory()
    {
        ReplyConnector connector;
        ClientStream   stream(&connector);

        const auto attachment = Reference(Reference::Data, QStringLiteral("https://example.org/photo.png"));
        const ChatReply quote { QStringLiteral("quoted-stanza"), QStringLiteral("peer@example.org"),
                                QStringLiteral("Peer"), QStringLiteral("Quoted text") };

        Message outgoing(Jid(QStringLiteral("peer@example.org")));
        outgoing.setType(Message::Type::Chat);
        outgoing.setId(QStringLiteral("photo-reply"));
        outgoing.setBody(QStringLiteral("")); // A single image, no caption.
        outgoing.setReferences({ attachment });
        applyMessageReply(outgoing, quote);

        QCOMPARE(outgoing.reply().id, quote.id);
        QVERIFY(outgoing.body().startsWith(QStringLiteral("> Peer:\n> Quoted text\n")));
        QCOMPARE(messageReplyBody(outgoing), QStringLiteral(""));
        QCOMPARE(outgoing.references().size(), 1);
        QCOMPARE(outgoing.references().first().begin(), -1); // Still unpositioned.
        QCOMPARE(outgoing.bodyFallbacks(QStringLiteral("urn:xmpp:reply:0")).size(), 1);

        Message wire;
        QVERIFY(wire.fromStanza(outgoing.toStanza(&stream)));
        QCOMPARE(wire.reply().id, quote.id);
        QCOMPARE(wire.references().size(), 1);
        QCOMPARE(messageReplyBody(wire), QStringLiteral(""));
        QCOMPARE(messageReply(wire).id, quote.id);

        Message archived;
        archived.setBody(wire.body());
        HistoryMessageExtras::restore(HistoryMessageExtras::encode(wire), archived);
        QCOMPARE(archived.reply().id, quote.id);
        QCOMPARE(archived.references().size(), 1);
        QCOMPARE(messageReplyBody(archived), QStringLiteral(""));
        QCOMPARE(messageReply(archived).id, quote.id);

        // A room without stanza IDs cannot use <reply/>. Its media-only
        // message still needs a plain-text quote; the attachment supplies
        // the answer that follows it, even when the body has no caption.
        Message legacy(Jid(QStringLiteral("room@example.org")));
        legacy.setType(Message::Type::Groupchat);
        legacy.setReferences({ attachment });
        applyMessageReply(legacy, { {}, {}, QStringLiteral("Peer"), QStringLiteral("Quoted text") });
        QVERIFY(!legacy.reply().isValid());
        QCOMPARE(legacy.references().size(), 1);
        QVERIFY(legacy.body().startsWith(QStringLiteral("> Peer:\n> Quoted text\n")));
        ChatReply parsed;
        QVERIFY(plainQuotePrefix(legacy.body(), &parsed, true) > 0);
        QCOMPARE(parsed.author, QStringLiteral("Peer"));
        QCOMPARE(parsed.text, QStringLiteral("Quoted text"));
        QCOMPARE(plainQuotePrefix(legacy.body(), &parsed), 0);

        Message legacyWire;
        QVERIFY(legacyWire.fromStanza(legacy.toStanza(&stream)));
        QVERIFY(!legacyWire.reply().isValid());
        QVERIFY(plainQuotePrefix(legacyWire.body(), &parsed, !legacyWire.references().isEmpty()) > 0);
        QCOMPARE(legacyWire.references().size(), 1);

        Message legacyHistory;
        legacyHistory.setBody(legacyWire.body());
        HistoryMessageExtras::restore(HistoryMessageExtras::encode(legacyWire), legacyHistory);
        QCOMPARE(legacyHistory.references().size(), 1);
        QVERIFY(plainQuotePrefix(legacyHistory.body(), &parsed, true) > 0);
        QCOMPARE(parsed.text, QStringLiteral("Quoted text"));

        // A media reference actually anchored to body characters cannot be
        // moved just to prepend a quote. Preserve its original offsets.
        Message positioned;
        positioned.setBody(QStringLiteral("photo"));
        Reference anchored(Reference::Data, QStringLiteral("https://example.org/photo.png"));
        anchored.setRange(0, 4);
        positioned.setReferences({ anchored });
        applyMessageReply(positioned, quote);
        QCOMPARE(positioned.body(), QStringLiteral("photo"));
        QCOMPARE(positioned.references().first().begin(), 0);
        QCOMPARE(positioned.references().first().end(), 4);
        QVERIFY(positioned.bodyFallbacks(QStringLiteral("urn:xmpp:reply:0")).isEmpty());
        QCOMPARE(positioned.reply().id, quote.id);
    }

    void quoteWithoutRoomStanzaIdIsPlainBodyText()
    {
        // Rooms without XEP-0359 stanza-ids give nothing to reference: send the
        // name and quote in the body only, with neither <reply/> nor <fallback/>.
        ReplyConnector connector;
        ClientStream   stream(&connector);
        Message        outgoing(Jid("room@example.org"));
        outgoing.setType(Message::Type::Groupchat);
        outgoing.setId("new-message");
        outgoing.setBody("Answer");
        const ChatReply quote { {}, "room@example.org/Peer", "Peer", "first\nsecond" };
        QVERIFY(quote.isValid());
        QVERIFY(!quote.hasReference());
        applyMessageReply(outgoing, quote);
        QCOMPARE(outgoing.body(), QString("> Peer:\n> first\n> second\nAnswer"));

        Message received;
        QVERIFY(received.fromStanza(outgoing.toStanza(&stream)));
        QVERIFY(!received.reply().isValid());
        QVERIFY(received.fallbacks().isEmpty());
        QCOMPARE(received.body(), outgoing.body());
        QVERIFY(!messageReply(received).isValid());
        QCOMPARE(messageReplyBody(received), outgoing.body());

        // Existing ranges of another feature must not be shifted.
        Message media;
        media.setBody("media description");
        media.setFallbacks({ { "urn:example:media", { { 0, 5 } }, {} } });
        applyMessageReply(media, quote);
        QCOMPARE(media.body(), QString("media description"));
        QVERIFY(!media.reply().isValid());

        QVERIFY(!ChatReply {}.isValid());
    }

    void leadingPlainTextQuoteIsRecognized()
    {
        // Exactly what applyMessageReply() sends without a reference id.
        const QString sent = QString::fromUtf8("> Vitozz:\n> У меня сейчас света нет\nа ещё вернул реакции");
        ChatReply     quote;
        const int     end = plainQuotePrefix(sent, &quote);
        QCOMPARE(sent.mid(end), QString::fromUtf8("а ещё вернул реакции"));
        QVERIFY(quote.isValid());
        QVERIFY(!quote.hasReference());
        QCOMPARE(quote.author, QString("Vitozz"));
        QCOMPARE(quote.text, QString::fromUtf8("У меня сейчас света нет"));

        // Several lines, no author line, CRLF and missing space after '>'.
        const QString multi = QStringLiteral(">first\r\n> second\nanswer");
        QCOMPARE(multi.mid(plainQuotePrefix(multi, &quote)), QString("answer"));
        QVERIFY(quote.author.isEmpty());
        QCOMPARE(quote.text, QString("first\nsecond"));

        // A lone "> Nick:" line is the quoted text itself, not an author.
        const QString single = QStringLiteral("> Note:\nanswer");
        QVERIFY(plainQuotePrefix(single, &quote) > 0);
        QVERIFY(quote.author.isEmpty());
        QCOMPARE(quote.text, QString("Note:"));

        // Not a reply: no answer after the quote, a quote not at the start,
        // or ordinary text.
        QCOMPARE(plainQuotePrefix(QStringLiteral("> only a quote")), 0);
        QCOMPARE(plainQuotePrefix(QStringLiteral("> Nick:\n> quote\n  \n")), 0);
        QCOMPARE(plainQuotePrefix(QStringLiteral("> Nick:\n> quote\n"), nullptr, true),
                 QStringLiteral("> Nick:\n> quote\n").size());
        QCOMPARE(plainQuotePrefix(QStringLiteral("text\n> later quote\nmore")), 0);
        QCOMPARE(plainQuotePrefix(QStringLiteral("a > b\nc")), 0);

        // Round trip through applyMessageReply().
        Message outgoing;
        outgoing.setBody("Answer");
        applyMessageReply(outgoing, { {}, {}, "Peer", "first\nsecond" });
        const int prefix = plainQuotePrefix(outgoing.body(), &quote);
        QCOMPARE(outgoing.body().mid(prefix), QString("Answer"));
        QCOMPARE(quote.author, QString("Peer"));
        QCOMPARE(quote.text, QString("first\nsecond"));
    }

    void adjacentReplyRangesUseTheSameUnicodeOffsetsForQuoteAndAnswer()
    {
        Message message;
        message.setBody(QString::fromUtf8("> 🦊\nanswer"));
        message.setReply({ {}, "target" });
        message.setFallbacks({ { "urn:xmpp:reply:0", { { 2, 4 }, { 0, 2 }, { 0, 999 } }, {} } });
        const auto parsed = parseMessageReply(message);
        QCOMPARE(parsed.ranges.size(), 1);
        QCOMPARE(parsed.ranges.first(), qMakePair(0, 5));
        QCOMPARE(parsed.quote.text, QString::fromUtf8("🦊"));
        QCOMPARE(parsed.bodyWithoutQuote(message.body()), QString("answer"));
        QCOMPARE(MessageForward::sourceText(message, false, false), message.body());
    }

    void invalidFallbackDoesNotEraseMessageAndOverlapsAreMerged()
    {
        Message message;
        message.setBody("quote\nanswer");
        message.setReply({ {}, "target" });
        message.setFallbacks({ { "urn:xmpp:reply:0", { { 0, 200 } }, {} } });
        QCOMPARE(messageReplyBody(message), message.body());
        message.setFallbacks({ { "urn:xmpp:reply:0", { { 0, 3 }, { 1, 6 } }, {} } });
        QCOMPARE(messageReplyBody(message), QString("answer"));
        message.setReply({});
        QCOMPARE(messageReplyBody(message), message.body());
    }

    void anotherFeaturesFallbackRangesAreNotShiftedByReply()
    {
        Message message;
        message.setBody("media description");
        message.setFallbacks({ { "urn:example:media", { { 0, 5 } }, {} } });
        applyMessageReply(message, { "target", "peer@example.org", "Peer", "quoted text" });
        QCOMPARE(message.body(), QString("media description"));
        QCOMPARE(message.reply().id, QString("target"));
        QCOMPARE(message.bodyFallbacks("urn:example:media").first().end, 5);
        QVERIFY(message.bodyFallbacks("urn:xmpp:reply:0").isEmpty());
    }
};
QTEST_GUILESS_MAIN(ChatReplyTest)
#include "ChatReplyTest.moc"
