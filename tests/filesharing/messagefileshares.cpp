/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "messagefileshares.h"
#include "aesgcmurl.h"

#include "iris/jingle-pub.h"
#include "iris/xmpp.h"
#include "iris/xmpp_clientstream.h"
#include "iris/xmpp_forwarding.h"
#include "iris/xmpp_hash.h"
#include "iris/xmpp_message.h"
#include "iris/xmpp_reference.h"
#include "iris/xmpp_url.h"

#include <QCryptographicHash>
#include <QtTest>

using namespace XMPP;

class MessageFileSharesTest : public QObject {
    Q_OBJECT

    Reference share(const QString &source, const QByteArray &payload = "payload")
    {
        MediaSharing media;
        media.file.setName("photo.png");
        media.file.setMediaType("image/png");
        media.file.setSize(7);
        media.file.addHash(Hash(Hash::Sha256, QCryptographicHash::hash(payload, QCryptographicHash::Sha256)));
        media.sources.append(source);
        Reference reference(Reference::Data, source);
        reference.setMediaSharing(media);
        return reference;
    }

    StatelessFileSharing::FileSharing sharing(const QStringList &urls, bool hashed = true)
    {
        Jingle::FileTransfer::File file;
        file.setName("photo.png");
        file.setMediaType("image/png");
        file.setSize(5);
        file.setDescription("A photo");
        if (hashed)
            file.addHash(Hash::from(Hash::Sha256, QByteArrayLiteral("sharing")));
        StatelessFileSharing::Sources sources;
        for (const auto &url : urls)
            sources.add(StatelessFileSharing::Source::fromUrl(QUrl(url)));
        StatelessFileSharing::FileSharing result;
        result.setFile(file);
        result.setSources(sources);
        return result;
    }

private slots:
    void inlineRoundTrip()
    {
        class ConnectorStub : public Connector {
        public:
            void        setOptHostPort(const QString &, quint16) override { }
            void        connectToServer(const QString &) override { }
            ByteStream *stream() const override { return nullptr; }
            void        done() override { }
        } connector;
        ClientStream  stream(&connector);
        const QString a = "https://e.org/a", b = "https://e.org/b";
        auto          first = share(a);
        auto          media = first.mediaSharing();
        media.sources.append("https://e.org/mirror");
        first.setMediaSharing(media);
        const QString prefix   = QString::fromUtf8("  🌍é ");
        const int     pos      = prefix.size();
        const auto    caption  = prefix + " B  end " + a;
        const auto    expected = prefix + a + " B " + b + a + " end " + a;
        for (bool sfsOnly : { true, false }) {
            auto sent = MessageFileShares::composePlain(caption, { { 1, first }, { 0, share(b, "another") } },
                                                        { { pos, 1 }, { pos + 3, 0 }, { pos + 3, 1 } },
                                                        sfsOnly ? Features(StatelessFileSharing::NS) : Features());
            sent.setType(sfsOnly ? Message::Type::Chat : Message::Type::Groupchat);
            Message    received;
            const auto wire = sent.toStanza(&stream);
            QVERIFY(received.fromStanza(wire));
            QCOMPARE(received.body(), expected);
            QCOMPARE(received.references().size(), sfsOnly ? 0 : 2);
            QCOMPARE(received.urlList().size(), 3);
            const auto files = received.fileSharings();
            QCOMPARE(files.size(), 2);
            QVERIFY(!files.first().id().isEmpty() && files.first().id() != files.last().id());
            QCOMPARE(files.last().sources().items().size(), 2);
            QCOMPARE(files.last().disposition(), StatelessFileSharing::Disposition::Inline);
            const auto ranges = received.bodyFallbacks(StatelessFileSharing::NS);
            QCOMPARE(ranges.size(), 3);
            const auto offsets = received.bodyFallbackRangesUtf16(StatelessFileSharing::NS);
            QCOMPARE(offsets.size(), 3);
            QCOMPARE(offsets.at(1).second, offsets.at(2).first);
            QCOMPARE(expected.mid(offsets.at(1).first, offsets.at(1).second - offsets.at(1).first), b);
            QCOMPARE(expected.mid(offsets.at(2).first, offsets.at(2).second - offsets.at(2).first), a);
            QCOMPARE(ranges.first().start, pos - 1);
            QCOMPARE(ranges.first().end, pos - 1 + a.size());
            QCOMPARE(ranges.last().start, ranges.at(1).end);
            const auto display = MessageFileShares::forDisplay(received);
            QCOMPARE(display.files.size(), 2);
            const auto &image = display.files.at(sfsOnly ? 1 : 0);
            QCOMPARE(image.reference.begin(), pos);
            QCOMPARE(image.reference.end(), pos + a.size() - 1);
            QCOMPARE(image.repeats.size(), 1);
            QCOMPARE(image.repeats.first().first, pos + a.size() + 3 + b.size());
            QCOMPARE(display.files.at(sfsOnly ? 0 : 1).reference.begin(), pos + a.size() + 3);
            QCOMPARE(MessageFileShares::collect(received).files.size(), 2);
            QCOMPARE(received.body(), expected);
            for (const auto type : { Forwarding::ForwardedCarbonsSent, Forwarding::ForwardedCarbonsReceived }) {
                Forwarding carbon;
                carbon.setType(type);
                carbon.setMessage(received);
                Message outer;
                outer.setForwarded(carbon);
                const auto copy = MessageFileShares::forDisplay(outer.displayMessage());
                QCOMPARE(copy.files.size(), 2);
                QCOMPARE(copy.files.at(sfsOnly ? 1 : 0).repeats, image.repeats);
            }
        }
    }

    void preferSfsWithoutLosingSources()
    {
        const QString  url    = "https://example.org/photo.png";
        const QString  jingle = "xmpp:room@conference.example.org/nick?jingle-ft";
        const Features dual(QStringList { StatelessFileSharing::NS, "urn:xmpp:sims:1" });
        auto           upload = share(url);
        auto           media  = upload.mediaSharing();
        media.sources.append(jingle);
        upload.setMediaSharing(media);
        const auto sent = MessageFileShares::composePlain({ }, { { 0, upload } }, { }, dual);
        QVERIFY(sent.references().isEmpty());
        QCOMPARE(sent.fileSharings().size(), 1);
        QDomDocument                            doc;
        const StatelessFileSharing::FileSharing parsed(sent.fileSharings().first().toXml(&doc));
        const auto                              sources = parsed.sources().items();
        QCOMPARE(sources.size(), 2);
        QCOMPARE(sources.first().url(), QUrl(url));
        QCOMPARE(sources.last().jinglePub().from().full(), QString("room@conference.example.org/nick"));
        QCOMPARE(sources.last().jinglePub().id(), "psi-file-" + media.file.computedHashes().first().toString());
        const auto files = MessageFileShares::forDisplay(sent).files;
        QCOMPARE(files.size(), 1);
        QCOMPARE(files.first().reference.mediaSharing().sources, media.sources);

        const auto legacy
            = MessageFileShares::composePlain({ }, { { 0, upload } }, { }, Features(QStringLiteral("urn:xmpp:sims:1")));
        QCOMPARE(legacy.references().size(), 1);
        QCOMPARE(legacy.fileSharings().size(), 1);
        QCOMPARE(MessageFileShares::collect(legacy).files.size(), 1);

        const auto mixed
            = MessageFileShares::composePlain({ }, { { 0, upload }, { 1, share(jingle, "another") } }, { }, dual);
        QCOMPARE(mixed.fileSharings().size(), 2);
        QCOMPARE(mixed.references().size(), 1);
        QCOMPARE(mixed.references().first().uri(), jingle);
        QCOMPARE(mixed.bodyFallbacks(StatelessFileSharing::NS).size(), 1);
        QCOMPARE(MessageFileShares::forDisplay(mixed).files.size(), 2);

        media.sources.append("cid:thumbnail@example.org");
        upload.setMediaSharing(media);
        const auto extra = MessageFileShares::composePlain({ }, { { 0, upload } }, { }, dual);
        QCOMPARE(extra.references().size(), 1);
        QCOMPARE(extra.references().first().mediaSharing().sources, media.sources);
    }

    void resolveOnlyUnambiguousSourceRanges()
    {
        const QString url = "https://e.org/a";
        const int     end = url.size();
        Message       message;
        message.setBody(url + " " + url);
        const auto ns = StatelessFileSharing::NS;
        message.setFallbacks({ { ns, { { 0, end } }, { } } });
        const auto pending = sharing({ });
        message.addFileSharing(pending);
        const auto begin = [&] { return MessageFileShares::forDisplay(message).files.first().reference.begin(); };
        QCOMPARE(begin(), -1);
        auto file = sharing({ "https://e.org/mirror", url, url });
        message.setFileSharings({ file });
        QCOMPARE(begin(), 0);
        message.addFileSharing(sharing({ url }, false));
        QCOMPARE(begin(), -1);
        file.setDisposition(StatelessFileSharing::Disposition::Attachment);
        message.setFileSharings({ file });
        QCOMPARE(begin(), -1);
        file.setDisposition(StatelessFileSharing::Disposition::Inline);
        message.setFileSharings({ file });
        message.setFallbacks({ { ns, { { 0, end }, { 1, 4 }, { 0, 999 } }, { } } });
        QCOMPARE(begin(), -1);
        message.setFallbacks({ { ns, { { 0, end - 1 }, { end, end + 1 } }, { } } });
        QCOMPARE(begin(), -1);
        message.setFallbacks(
            { { "urn:xmpp:reply:0", { { 0, end + 1 } }, { } }, { ns, { { 0, end }, { end + 1, 2 * end + 1 } }, { } } });
        QCOMPARE(begin(), end + 1);
        QCOMPARE(MessageFileShares::collect(message).files.first().reference.begin(), -1);
    }

    void invalidSimsRangeDoesNotHideSfs()
    {
        const QString url     = "https://e.org/a";
        auto          message = MessageFileShares::composePlain({ }, { { 0, share(url) } }, { });
        auto          ref     = message.references().first();
        ref.setRange(0, 999);
        message.setReferences({ ref });
        const auto files = MessageFileShares::forDisplay(message).files;
        QCOMPARE(files.size(), 1);
        QCOMPARE(files.first().reference.end(), url.size() - 1);
        QVERIFY(files.first().repeats.isEmpty());
        QCOMPARE(message.references().first().end(), 999);
    }

    void encryptedPositionsRequireProtectedBody()
    {
        const QString url = "aesgcm://example.org/a#" + QString(88, 'a');
        Message       message;
        message.addFileSharing(MessageFileShares::encryptedSharing(share(url)));
        message.setBody("A" + url);
        message.setFallbacks({ { StatelessFileSharing::NS, { { 1, int(url.size()) + 1 } }, { } } });
        QCOMPARE(MessageFileShares::forDisplay(message).files.first().reference.begin(), -1);
        message.setWasEncrypted(true);
        QCOMPARE(MessageFileShares::forDisplay(message).files.first().reference.begin(), 1);
    }

    void captionLinksAndSecretSources()
    {
        const QString url   = "https://e.org/a";
        const auto    plain = MessageFileShares::composePlain(url, { { 0, share(url) } }, { });
        QCOMPARE(plain.body(), url + " " + url);
        QCOMPARE(plain.bodyFallbacks(StatelessFileSharing::NS).first().start, url.size() + 1);
        const auto encrypted
            = MessageFileShares::composePlain({ }, { { 0, share("aesgcm://e.org/a#" + QString(88, 'a')) } }, { });
        QVERIFY(encrypted.fileSharings().isEmpty());
        QVERIFY(encrypted.urlList().isEmpty());
        QVERIFY(encrypted.body().isEmpty());
    }

    void privateJingleSourceRoundTrip()
    {
        const QString uri = "xmpp:alice@example.org/desktop?jingle;id=psi-omemo-0123456789abcdef0123456789abcdef";
        const auto ref = share(uri);
        Message legacy;
        legacy.setBody(MessageFileShares::jingleFallback(ref));
        legacy.setReferences({ ref });
        QVERIFY(MessageFileShares::hasJingleFallback(legacy));
        legacy.setReferences({});
        QVERIFY(MessageFileShares::collect(legacy).files.isEmpty());
        legacy.setWasEncrypted(true);
        const auto decoded = MessageFileShares::collect(legacy).files;
        QCOMPARE(decoded.size(), 1);
        QCOMPARE(decoded.first().reference.uri(), uri);
        QCOMPARE(decoded.first().reference.mediaSharing().file.name(), QString("photo.png"));
        QVERIFY(decoded.first().reference.mediaSharing().file.computedHashes() == ref.mediaSharing().file.computedHashes());
        const auto sharing = MessageFileShares::encryptedSharing(ref);
        QVERIFY(sharing.isValid());
        Message message;
        message.addFileSharing(sharing);
        QVERIFY(MessageFileShares::requiresEncryption(message));
        const auto files = MessageFileShares::collect(message).files;
        QCOMPARE(files.size(), 1);
        QCOMPARE(files.first().reference.mediaSharing().sources, QStringList { uri });
    }

    void standaloneEncryptedUrlKeepsDecryptionMaterialAndUsesNormalFilePath()
    {
        const QString address = "aesgcm://files.example.org/photo.png#" + QString(88, 'a');
        Message       incoming;
        incoming.setBody(address);
        QVERIFY(MessageFileShares::hasFileShares(incoming));
        QVERIFY(MessageFileShares::requiresEncryption(incoming));
        const auto result = MessageFileShares::collect(incoming);
        QCOMPARE(result.files.size(), 1);
        QCOMPARE(result.files.first().url(), QUrl(address));
        QCOMPARE(MessageFileShares::forDisplay(incoming).files.size(), 1);
        incoming.urlAdd(Url(address));
        QCOMPARE(MessageFileShares::collect(incoming).files.size(), 1);
        // Preserve the established ordinal of a protocol attachment.
        incoming.setReferences({ share("https://example.org/other") });
        QCOMPARE(MessageFileShares::collect(incoming).files.size(), 2);
        incoming.urlsClear();
        QCOMPARE(MessageFileShares::collect(incoming).files.size(), 1);
    }

    void encryptedFileNameWithSpaces()
    {
        const auto suffix = QStringLiteral("#") + QString(88, 'a');
        for (const auto &separator : { QStringLiteral(" "), QStringLiteral("%20") }) {
            const auto body = QStringLiteral("aesgcm://files.example.org/my") + separator
                + QStringLiteral("photo%201.png") + suffix;
            Message message;
            message.setBody(body);
            const auto files = MessageFileShares::forDisplay(message).files;
            QCOMPARE(files.size(), 1);
            const auto &file = files.first();
            QCOMPARE(file.reference.begin(), 0);
            QCOMPARE(file.reference.end(), int(body.size()) - 1);
            const auto parsed = AesGcmUrl::parse(file.url());
            QVERIFY(parsed.has_value());
            QCOMPARE(parsed->transport.toEncoded(), QByteArray("https://files.example.org/my%20photo%201.png"));
            QCOMPARE(file.url().fileName(), QStringLiteral("my photo 1.png"));
            QCOMPARE(file.url().fragment(), suffix.mid(1));
        }
    }

    void simsSourceIsNotAttachedTwice()
    {
        Message incoming;
        incoming.setBody("Caption");
        incoming.setReferences({ share("https://example.org/picture.png?a=1") });
        incoming.urlAdd(Url("https://EXAMPLE.org/picture.png?a=1#ignored", "duplicate"));
        incoming.urlAdd(Url("xmpp:bob@example.org", "unrelated"));

        const auto result = MessageFileShares::collect(incoming);
        QCOMPARE(result.files.size(), 1);
        QVERIFY(result.files.first().reference.mediaSharing().isValid());
        QCOMPARE(result.files.first().description, QString("duplicate"));
        QCOMPARE(result.links.size(), 1);
        QCOMPARE(result.links.first().url(), QString("xmpp:bob@example.org"));
        QCOMPARE(incoming.urlList().size(), 2); // the message itself is not changed
        QCOMPARE(incoming.references().size(), 1);
    }

    void bodyThatIsJustTheUrlGivesWayToTheAttachment()
    {
        const QString url = "https://example.org/photo.png?version=2#frag";
        Message       incoming;
        incoming.setBody(url);
        incoming.urlAdd(Url(url, "photo"));

        const auto result = MessageFileShares::forDisplay(incoming);
        QCOMPARE(result.files.size(), 1);
        const auto &attachment = result.files.first();
        QCOMPARE(attachment.reference.uri(), url); // the full URL, fragment included, to open
        QCOMPARE(attachment.reference.begin(), 0);
        QCOMPARE(attachment.reference.end(), url.size() - 1);
        QVERIFY(!attachment.reference.mediaSharing().isValid());
        QCOMPARE(attachment.description, QString("photo"));
        QVERIFY(result.links.isEmpty());
        QVERIFY(incoming.references().isEmpty());
    }

    void mediaLinkRoundTrip_data()
    {
        QTest::addColumn<QString>("url");
        QTest::addColumn<bool>("player");
        QTest::newRow("mp4") << QStringLiteral("https://samplelib.com/mp4/sample-10s.mp4") << true;
        QTest::newRow("audio") << QStringLiteral("https://cdn.example.org/song.mp3?sig=a%2Fb&n=1") << true;
        QTest::newRow("gif") << QStringLiteral("https://cdn.example.org/bx.gif") << false;
        QTest::newRow("photo") << QStringLiteral("https://cdn.example.org/test%20image.jpg") << false;
    }

    void mediaLinkRoundTrip()
    {
        QFETCH(QString, url);
        QFETCH(bool, player);
        Message draft;
        draft.setBody(url);
        const auto inferred = MessageFileShares::forDisplay(draft).files;
        QCOMPARE(inferred.size(), 1);
        QVERIFY(inferred.first().previewOnly);
        QCOMPARE(inferred.first().manualFetch, player);
        QVERIFY(MessageFileShares::collect(draft).files.isEmpty());

        Message wire = draft;
        QVERIFY(MessageFileShares::addMediaLinkOob(wire));
        QVERIFY(!MessageFileShares::addMediaLinkOob(wire));
        QCOMPARE(wire.urlList().size(), 1);
        QCOMPARE(wire.urlList().first().url(), url);
        QCOMPARE(wire.body(), url);
        const auto received = MessageFileShares::forDisplay(wire).files;
        QCOMPARE(received.size(), 1);
        QVERIFY(received.first().fromOob);
        QVERIFY(!received.first().previewOnly);
        QCOMPARE(received.first().reference.uri(), url);
        QCOMPARE(received.first().reference.begin(), 0);
        QCOMPARE(received.first().reference.end(), int(url.size()) - 1);

        // A subsequent body-only encryption retry must have no OOB copy.
        wire.urlsClear();
        QVERIFY(draft.urlList().isEmpty());
        QCOMPARE(draft.body(), url);
        QVERIFY(MessageFileShares::forDisplay(draft).files.first().previewOnly);
    }

    void standaloneVideoIsOnlyAPlaybackPreview()
    {
        for (const auto &url : { QStringLiteral("https://samplelib.com/mp4/sample-10s.mp4"),
                                 QStringLiteral("https://cdn.example.org/clip.MP4?token=a%2Fb&v=2") }) {
            Message message;
            message.setBody(QStringLiteral("  ") + url + QStringLiteral("  "));
            QVERIFY(!MessageFileShares::hasFileShares(message));
            QVERIFY(MessageFileShares::collect(message).files.isEmpty());
            const auto files = MessageFileShares::forDisplay(message).files;
            QCOMPARE(files.size(), 1);
            const auto &file = files.first();
            QVERIFY(file.previewOnly);
            QVERIFY(file.manualFetch);
            QCOMPARE(file.url(), QUrl(url));
            QCOMPARE(file.reference.begin(), 2);
            QCOMPARE(file.reference.end(), int(url.size()) + 1);
            QVERIFY(message.urlList().isEmpty());

            message.urlAdd(Url(url));
            const auto announced = MessageFileShares::forDisplay(message).files;
            QCOMPARE(announced.size(), 1);
            QVERIFY(!announced.first().previewOnly);
            QVERIFY(!announced.first().manualFetch);
        }
    }

    void multipleMediaLinksKeepOriginalRanges()
    {
        const auto image = QStringLiteral("https://example.org/picture.png?sig=a%2Bb&n=2");
        const auto video = QStringLiteral("https://example.org/clip.mp4#t=5");
        const auto body = QStringLiteral("📷  ") + image + QStringLiteral("\t\r\n\u00a0\u2003") + video
            + QStringLiteral(" caption https://example.org/page\n") + image;
        Message message;
        message.setBody(body);
        QVERIFY(!MessageFileShares::addMediaLinkOob(message));
        QVERIFY(MessageFileShares::collect(message).files.isEmpty());
        const auto files = MessageFileShares::forDisplay(message).files;
        QCOMPARE(files.size(), 3);
        int offset = 0;
        const QStringList urls { image, video, image };
        for (int i = 0; i < files.size(); ++i) {
            const auto &file = files.at(i);
            const auto &ref = file.reference;
            const auto expected = urls.at(i);
            QCOMPARE(ref.uri(), expected);
            QCOMPARE(ref.begin(), body.indexOf(expected, offset));
            QCOMPARE(ref.end(), ref.begin() + int(expected.size()) - 1);
            QCOMPARE(file.manualFetch, expected == video);
            QVERIFY(file.previewOnly);
            offset = ref.end() + 1;
        }
        QCOMPARE(message.body(), body);
        message.setBody(image + QStringLiteral("\u2003") + video);
        QVERIFY(!MessageFileShares::addMediaLinkOob(message));
        QCOMPARE(MessageFileShares::forDisplay(message).files.size(), 2);
        message.setBody(image + QStringLiteral(" https://example.org/page https://user:pass@host/video.mp4"));
        QCOMPARE(MessageFileShares::forDisplay(message).files.size(), 1);
        message.addFileSharing(sharing({ image }, false));
        const auto explicitFiles = MessageFileShares::forDisplay(message).files;
        QCOMPARE(explicitFiles.size(), 1);
        QVERIFY(!explicitFiles.first().previewOnly);
    }

    void standaloneVideoDoesNotOverrideTextOrProtocolPolicy()
    {
        for (const auto &body : { "Watch https://example.org/movie.mp4", "https://example.org/movie.mp4 caption",
                                  "https://example.org/?name=movie.mp4", "https://example.org/movie.mp4.html",
                                  "https://example.org/page", "file:///tmp/movie.mp4", "https://user:pass@host/movie.mp4" }) {
            Message message;
            message.setBody(QString::fromLatin1(body));
            QVERIFY(!MessageFileShares::addMediaLinkOob(message));
            QVERIFY(MessageFileShares::forDisplay(message).files.isEmpty());
        }
        Message blocked;
        const QString url = QStringLiteral("http://example.org/movie.mp4");
        blocked.setBody(url);
        blocked.addFileSharing(sharing({ url }, false));
        QVERIFY(!MessageFileShares::addMediaLinkOob(blocked));
        QVERIFY(MessageFileShares::forDisplay(blocked).files.isEmpty());

        Message existing;
        existing.setBody(url);
        existing.setReferences({ share(url) });
        QVERIFY(!MessageFileShares::addMediaLinkOob(existing));
        QVERIFY(existing.urlList().isEmpty());
    }

    void urlWithinTextStaysALink()
    {
        const QString url = "https://example.org/article";
        Message       incoming;
        incoming.setBody(QString("Look: %1 !").arg(url));
        incoming.urlAdd(Url(url, "article"));

        const auto result = MessageFileShares::forDisplay(incoming);
        QVERIFY(result.files.isEmpty());
        QVERIFY(result.links.isEmpty());
    }

    void bodyMaySpellTheUrlWithoutItsFragment()
    {
        const QString url = "https://example.org/photo.png";
        Message       incoming;
        incoming.setBody("View: " + url);
        incoming.urlAdd(Url(url + "#frag", "photo"));
        QVERIFY(MessageFileShares::forDisplay(incoming).files.isEmpty()); // still the link in the text

        incoming.setBody(url);
        const auto result = MessageFileShares::forDisplay(incoming);
        QCOMPARE(result.files.size(), 1);
        QCOMPARE(result.files.first().reference.uri(), url + "#frag");
        QCOMPARE(result.files.first().reference.begin(), 0);
        QCOMPARE(result.files.first().reference.end(), url.size() - 1);
    }

    void attachmentOnlyAndRepeatedOobGiveOneAttachment()
    {
        Message incoming;
        incoming.urlAdd(Url("https://example.org/photo.png#one"));
        incoming.urlAdd(Url("https://example.org/photo.png#two"));

        const auto result = MessageFileShares::collect(incoming);
        QCOMPARE(result.files.size(), 1);
        QCOMPARE(result.files.first().reference.uri(), QString("https://example.org/photo.png#one"));
        QVERIFY(result.files.first().reference.begin() < 0);
    }

    void existingSimsBodyRangeIsKept()
    {
        const QString url = QStringLiteral("https://example.org/photo.png");
        Message       incoming;
        incoming.setBody(url);
        auto ref = share("https://different.example.org/original.png");
        ref.setRange(0, url.size() - 1);
        incoming.setReferences({ ref });
        incoming.urlAdd(Url(url));

        const auto result = MessageFileShares::forDisplay(incoming);
        QCOMPARE(result.files.size(), 2);
        QCOMPARE(result.files.at(0).reference.begin(), 0);
        QVERIFY(result.files.at(1).reference.begin() < 0); // shown after the body instead
    }

    void fileAnnouncementsDoNotDependOnBodyPlacement()
    {
        const QString url = "https://example.org/photo.png#fragment";
        Message       incoming;
        incoming.urlAdd(Url(url, "photo"));
        for (const auto &body : { QString(), url, QString("Caption: ") + url }) {
            incoming.setBody(body);
            const auto files = MessageFileShares::collect(incoming).files;
            QCOMPARE(files.size(), 1);
            QCOMPARE(files.first().reference.uri(), url);
            QCOMPARE(files.first().description, QString("photo"));
            QVERIFY(files.first().reference.begin() < 0);
            QVERIFY(files.first().fromOob);
        }
    }

    void mentionsAreNotFileSharesAndKeepTheirBodyRange()
    {
        const QString url = "https://example.org/photo.png";
        Reference     mention(Reference::Mention, "xmpp:alice@example.org");
        mention.setRange(0, url.size() - 1);
        Message incoming;
        incoming.setBody(url);
        incoming.setReferences({ mention });
        incoming.urlAdd(Url(url));
        const auto files = MessageFileShares::collect(incoming).files;
        QCOMPARE(files.size(), 1);
        QVERIFY(files.first().fromOob);
        QVERIFY(MessageFileShares::forDisplay(incoming).files.first().reference.begin() < 0);
        QCOMPARE(incoming.references().first().end(), url.size() - 1);
    }

    void fallbackRangesBelongOnlyToPresentation()
    {
        Message       incoming;
        const QString body = QString::fromUtf8("😀 https://example.org/photo.png");
        incoming.setBody(body);
        auto file = share("https://example.org/photo.png");
        incoming.setReferences({ file });
        // XEP-0428 positions count Unicode code points, not UTF-16 units.
        incoming.setFallbacks({ { "urn:xmpp:sims:1", { { 2, int(body.size()) - 1 } }, {} } });
        const auto normalized = MessageFileShares::collect(incoming).files;
        QCOMPARE(normalized.size(), 1);
        QVERIFY(normalized.first().reference.begin() < 0);
        const auto displayed = MessageFileShares::forDisplay(incoming).files;
        QCOMPARE(displayed.size(), 1);
        QCOMPARE(displayed.first().reference.begin(), 3);
        QCOMPARE(displayed.first().reference.end(), body.size() - 1);
        QVERIFY(incoming.references().first().begin() < 0);
    }

    void urlOnlyDataReferenceCoversItsOob()
    {
        // History saved by Psi builds that rewrote OOB into such references.
        Message incoming;
        incoming.setReferences({ Reference(Reference::Data, "https://example.org/movie") });
        incoming.urlAdd(Url("https://example.org/movie", "movie"));

        const auto result = MessageFileShares::collect(incoming);
        QCOMPARE(result.files.size(), 1);
        QCOMPARE(result.files.first().description, QString("movie"));
    }

    void encryptedSfsPreservesPlaintextMetadata()
    {
        const QString url = "aesgcm://files.example.org/random.bin#" + QString(88, 'a');
        auto ref = share(url);
        auto media = ref.mediaSharing();
        media.file.setHashes({ Hash::from(Hash::Sha1, QByteArrayLiteral("payload")) });
        ref.setMediaSharing(media);
        const auto sfs = MessageFileShares::encryptedSharing(ref);
        QVERIFY(sfs.isValid());
        QCOMPARE(sfs.file().mediaType(), QString("image/png"));
        QCOMPARE(sfs.file().name(), QString("photo.png"));
        QCOMPARE(sfs.file().size().value(), media.file.size().value());
        const auto encrypted = sfs.sources().items().first().encrypted();
        QCOMPARE(encrypted.cipher(), StatelessFileSharing::Cipher::Aes256Gcm);
        QCOMPARE(encrypted.sources().items().first().url(), QUrl("https://files.example.org/random.bin"));
        // Metadata children inherit their namespace on the wire. Test the
        // actual serialized stanza, not an unparsed builder DOM.
        QDomDocument doc;
        doc.appendChild(sfs.toXml(&doc));
        QDomDocument wire;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        QVERIFY(bool(wire.setContent(doc.toByteArray(), QDomDocument::ParseOption::UseNamespaceProcessing)));
#else
        QVERIFY(wire.setContent(doc.toByteArray(), true));
#endif
        const StatelessFileSharing::FileSharing restored(wire.documentElement());
        QVERIFY(restored.isValid());
        Message incoming;
        incoming.addFileSharing(restored);
        QVERIFY(MessageFileShares::requiresEncryption(incoming));
        auto files = MessageFileShares::collect(incoming).files;
        QCOMPARE(files.size(), 1);
        QCOMPARE(files.first().reference.mediaSharing().file.mediaType(), QString("image/png"));
        QCOMPARE(files.first().reference.mediaSharing().sources, QStringList { url });
        media.file.setMediaType(QStringLiteral("application/octet-stream"));
        ref.setMediaSharing(media);
        incoming.setReferences({ ref });
        files = MessageFileShares::collect(incoming).files;
        QCOMPARE(files.size(), 1);
        QCOMPARE(files.first().reference.mediaSharing().file.mediaType(), QString("image/png"));
        auto manual = restored;
        manual.setDisposition(StatelessFileSharing::Disposition::Attachment);
        incoming.setFileSharings({ manual });
        QVERIFY(MessageFileShares::collect(incoming).files.first().manualFetch);
    }

    void fileSharingIsAFile()
    {
        Message incoming;
        incoming.addFileSharing(sharing({ "https://example.org/photo.png", "http://mirror.example.org/photo.png" }));
        const auto attachments = MessageFileShares::collect(incoming).files;
        QCOMPARE(attachments.size(), 1);
        const auto &attachment = attachments.first();
        QVERIFY(attachment.hasContentHashes());
        QVERIFY(!attachment.manualFetch);
        const auto media = attachment.reference.mediaSharing();
        QCOMPARE(media.file.name(), QString("photo.png"));
        QCOMPARE(media.file.size().value(), quint64(5));
        // With hashes any source is as good as another, since the file is verified.
        QCOMPARE(media.sources,
                 QStringList({ "https://example.org/photo.png", "http://mirror.example.org/photo.png" }));
    }

    void fileSharingAfterReferencesAndBeforeOob()
    {
        Message incoming;
        incoming.addFileSharing(sharing({ "https://example.org/photo.png" }));
        incoming.setReferences({ share("https://example.org/other.png") });
        incoming.urlAdd(Url("https://example.org/oob.png"));
        const auto attachments = MessageFileShares::collect(incoming).files;
        QCOMPARE(attachments.size(), 3);
        QCOMPARE(attachments.at(0).reference.uri(), QString("https://example.org/other.png"));
        QCOMPARE(attachments.at(1).reference.uri(), QString("https://example.org/photo.png"));
        QCOMPARE(attachments.at(2).reference.uri(), QString("https://example.org/oob.png"));
    }

    void oobCopyOfAFileSharingIsNotAttachedTwice()
    {
        Message incoming;
        incoming.setBody("https://example.org/photo.png");
        incoming.addFileSharing(sharing({ "https://example.org/photo.png" }));
        incoming.urlAdd(Url("https://example.org/photo.png", "Named by OOB"));
        const auto attachments = MessageFileShares::collect(incoming).files;
        QCOMPARE(attachments.size(), 1);
        QVERIFY(attachments.first().hasContentHashes());
        QCOMPARE(attachments.first().description, QString("Named by OOB"));
    }

    void sameFileByBothProtocolsIsOneAttachment()
    {
        auto reference = share("https://example.org/picture.png");
        auto media     = reference.mediaSharing();
        reference.setMediaSharing(media);
        auto duplicate = sharing({ "https://example.org/photo.png" });
        duplicate.setFile(media.file);
        Message incoming;
        incoming.setReferences({ reference });
        incoming.addFileSharing(duplicate);
        const auto attachments = MessageFileShares::collect(incoming).files;
        QCOMPARE(attachments.size(), 1);
        QCOMPARE(attachments.first().reference.uri(), QString("https://example.org/picture.png"));
    }

    void duplicateProtocolsKeepSourcesAndManualDisposition()
    {
        auto reference = share("https://example.org/sims.png");
        auto media     = reference.mediaSharing();
        auto sfs       = sharing({ "https://example.org/sfs.png" });
        sfs.setFile(media.file);
        sfs.setDisposition(StatelessFileSharing::Disposition::Attachment);
        Message incoming;
        incoming.setReferences({ reference });
        incoming.addFileSharing(sfs);
        const auto attachments = MessageFileShares::collect(incoming).files;
        QCOMPARE(attachments.size(), 1);
        QVERIFY(attachments.first().manualFetch);
        const auto sources = attachments.first().reference.mediaSharing().sources;
        QVERIFY(sources.contains("https://example.org/sims.png"));
        QVERIFY(sources.contains("https://example.org/sfs.png"));
    }

    void sharedWeakHashDoesNotMergeConflictingFiles()
    {
        auto       reference = share("https://example.org/first.png");
        auto       first     = reference.mediaSharing();
        const auto common    = Hash::from(Hash::Sha1, QByteArrayLiteral("weak alias"));
        first.file.addHash(common);
        reference.setMediaSharing(first);
        auto sfs    = sharing({ "https://example.org/second.png" });
        auto second = sfs.file();
        second.addHash(common);
        second.setSize(*first.file.size());
        sfs.setFile(second);
        Message incoming;
        incoming.setReferences({ reference });
        incoming.addFileSharing(sfs);
        QCOMPARE(MessageFileShares::collect(incoming).files.size(), 2);
    }

    void fileSharingWithoutHashesKeepsOnlySecureSources()
    {
        Message both;
        both.addFileSharing(sharing({ "http://example.org/photo.png", "https://example.org/photo.png" }, false));
        const auto attachments = MessageFileShares::collect(both).files;
        QCOMPARE(attachments.size(), 1);
        QVERIFY(!attachments.first().hasContentHashes());
        QCOMPARE(attachments.first().url(), QUrl("https://example.org/photo.png"));
        QCOMPARE(attachments.first().description, QString("A photo"));

        Message insecure;
        insecure.addFileSharing(sharing({ "http://example.org/photo.png" }, false));
        QVERIFY(MessageFileShares::collect(insecure).files.isEmpty());
    }

    void insecureCompatibilityOobDoesNotBypassHashlessSfs()
    {
        Message       incoming;
        const QString url = "http://example.org/photo.png";
        incoming.setBody(url);
        incoming.addFileSharing(sharing({ url }, false));
        incoming.urlAdd(Url(url));
        QVERIFY(MessageFileShares::collect(incoming).files.isEmpty());
        QCOMPARE(incoming.body(), url);
    }

    void weakCompatibilityCopyKeepsManualSourcePolicy()
    {
        const QString url       = "https://example.org/photo.png";
        auto          reference = share(url);
        auto          media     = reference.mediaSharing();
        media.file.setHashes({ Hash::from(Hash::Sha1, QByteArrayLiteral("legacy")) });
        reference.setMediaSharing(media);
        auto manual = sharing({ url });
        manual.setDisposition(StatelessFileSharing::Disposition::Attachment);
        Message incoming;
        incoming.setReferences({ reference });
        incoming.addFileSharing(manual);
        const auto attachments = MessageFileShares::collect(incoming).files;
        QCOMPARE(attachments.size(), 2); // No proven strong identity edge.
        for (const auto &attachment : attachments)
            QVERIFY(attachment.manualFetch);
    }

    void repeatedSfsAnnouncementsUnionSources()
    {
        auto manual = sharing({ "https://example.org/two.png" });
        manual.setDisposition(StatelessFileSharing::Disposition::Attachment);
        Message incoming;
        incoming.addFileSharing(sharing({ "https://example.org/one.png" }));
        incoming.addFileSharing(manual);
        const auto attachments = MessageFileShares::collect(incoming).files;
        QCOMPARE(attachments.size(), 1);
        QCOMPARE(attachments.first().reference.mediaSharing().sources.size(), 2);
        QVERIFY(attachments.first().manualFetch);
    }

    void dispositionAttachmentWaitsForTheUser()
    {
        for (const bool hashed : { true, false }) {
            auto manual = sharing({ "https://example.org/photo.png" }, hashed);
            manual.setDisposition(StatelessFileSharing::Disposition::Attachment);
            Message incoming;
            incoming.addFileSharing(manual);
            const auto attachments = MessageFileShares::collect(incoming).files;
            QCOMPARE(attachments.size(), 1);
            QVERIFY(attachments.first().manualFetch);
        }
        auto shown = sharing({ "https://example.org/photo.png" });
        shown.setDisposition(StatelessFileSharing::Disposition::Inline);
        Message incoming;
        incoming.addFileSharing(shown);
        QVERIFY(!MessageFileShares::collect(incoming).files.first().manualFetch);
    }

    void fileSharingWithoutSourcesIsPending()
    {
        Message hashed;
        hashed.addFileSharing(sharing({}));
        const auto attachments = MessageFileShares::collect(hashed).files;
        QCOMPARE(attachments.size(), 1);
        QVERIFY(attachments.first().hasContentHashes());
        QVERIFY(attachments.first().reference.mediaSharing().sources.isEmpty());

        Message unhashed;
        unhashed.addFileSharing(sharing({}, false));
        QVERIFY(MessageFileShares::collect(unhashed).files.isEmpty());
    }

    void fileSharingWithOnlyUnknownSourcesLeavesTheBody()
    {
        QDomDocument                  doc;
        auto                          other = sharing({});
        StatelessFileSharing::Sources sources;
        sources.add(StatelessFileSharing::Source::fromElement(doc.createElementNS("urn:example:source", "somewhere")));
        other.setSources(sources);
        Message incoming;
        incoming.setBody("A fallback for those who cannot fetch it");
        incoming.addFileSharing(other);
        QVERIFY(MessageFileShares::hasFileShares(incoming));
        QVERIFY(MessageFileShares::collect(incoming).files.isEmpty());
    }

    void jingleSourceIsAskedByHash()
    {
        Jingle::JinglePub publication;
        publication.setFrom(Jid("alice@example.org/desktop"));
        publication.setId("published");
        publication.addDescription(Jingle::FileTransfer::NS);
        auto                          hashed = sharing({});
        StatelessFileSharing::Sources sources;
        sources.add(StatelessFileSharing::Source::fromJinglePub(publication));
        hashed.setSources(sources);
        Message incoming;
        incoming.addFileSharing(hashed);
        const auto attachments = MessageFileShares::collect(incoming).files;
        QCOMPARE(attachments.size(), 1);
        QCOMPARE(attachments.first().reference.mediaSharing().sources,
                 QStringList { "xmpp:alice@example.org/desktop?jingle-ft" });

        auto unhashed = sharing({}, false);
        unhashed.setSources(sources);
        Message nothing;
        nothing.addFileSharing(unhashed);
        QVERIFY2(MessageFileShares::collect(nothing).files.isEmpty(), "nothing could verify it");
    }

    void anyAttachmentCounts()
    {
        Message empty;
        empty.setBody("just text");
        QVERIFY(!MessageFileShares::hasFileShares(empty));
        Message reference;
        reference.setReferences({ share("https://example.org/a.png") });
        QVERIFY(MessageFileShares::hasFileShares(reference));
        Message oob;
        oob.urlAdd(Url("https://example.org/a.png"));
        QVERIFY(MessageFileShares::hasFileShares(oob));
        Message fileSharing;
        fileSharing.addFileSharing(sharing({ "https://example.org/a.png" }));
        QVERIFY(MessageFileShares::hasFileShares(fileSharing));
    }

    void encryptedReferencesRequireEncryptionEvenWithoutBody()
    {
        const QString address = "aesgcm://files.example.org/file#" + QString(88, 'a');
        Message incoming;
        incoming.setReferences({ XMPP::Reference(XMPP::Reference::Data, address) });
        QVERIFY(MessageFileShares::requiresEncryption(incoming));
        incoming.setBody("caption");
        QVERIFY(MessageFileShares::requiresEncryption(incoming));
        QVERIFY(MessageFileShares::containsKey("caption\n" + address));
        Message plain;
        plain.setBody("https://files.example.org/file");
        QVERIFY(!MessageFileShares::requiresEncryption(plain));
    }

    void attachmentsTellFilesFromUrls()
    {
        const MessageFileShares::FileShare file { share("https://example.org/photo.png"), {} };
        QVERIFY(file.hasContentHashes());
        QVERIFY(!file.url().isValid());

        const MessageFileShares::FileShare url { Reference(Reference::Data, "https://example.org/a.png#frag"), {} };
        QVERIFY(!url.hasContentHashes());
        QCOMPARE(url.url(), QUrl("https://example.org/a.png"));

        MediaSharing unhashed;
        unhashed.file.setName("photo.png");
        Reference reference(Reference::Data, "https://example.org/b.png");
        reference.setMediaSharing(unhashed);
        const MessageFileShares::FileShare hashless { reference, {} };
        QVERIFY(!hashless.hasContentHashes());
        QVERIFY(!hashless.url().isValid());

        const MessageFileShares::FileShare mention { Reference(Reference::Mention, "https://example.org/c"), {} };
        QVERIFY(!mention.hasContentHashes());
        QVERIFY(!mention.url().isValid());

        const MessageFileShares::FileShare link { Reference(Reference::Data, "xmpp:room@example.org?join"), {} };
        QVERIFY(!link.hasContentHashes());
        QVERIFY(!link.url().isValid());

        const MessageFileShares::FileShare nothing;
        QVERIFY(!nothing.hasContentHashes());
        QVERIFY(!nothing.url().isValid());
    }

    void urlIdentityIsStable()
    {
        // Persisted with the URL-to-content mappings and publications.
        const QByteArray key("psi-oob-url-v1:https://example.org/a.png");
        QCOMPARE(MessageFileShares::urlIdentity(QUrl("https://example.org/a.png")).toString(),
                 Hash(Hash::Sha256, QCryptographicHash::hash(key, QCryptographicHash::Sha256)).toString());
    }

    void nonHttpUrlsAreLinks()
    {
        Message incoming;
        incoming.urlAdd(Url("ftp://example.org/photo.png", "FTP"));
        incoming.urlAdd(Url("javascript:alert(1)", "unsafe"));
        incoming.urlAdd(Url("https://example.org/photo.png", "attachment"));

        const auto result = MessageFileShares::collect(incoming);
        QCOMPARE(result.links.size(), 2);
        QCOMPARE(result.links.first().desc(), QString("FTP"));
        QCOMPARE(result.links.last().url(), QString("javascript:alert(1)"));
        QCOMPARE(result.files.size(), 1);
        QCOMPARE(result.files.first().description, QString("attachment"));
    }
};

QTEST_GUILESS_MAIN(MessageFileSharesTest)
#include "messagefileshares.moc"
