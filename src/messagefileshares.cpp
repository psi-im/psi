/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "messagefileshares.h"

#include "iris/xmpp_message.h"
#include "iris/jingle-pub.h"
#include "iris/jingle-ft.h"
#include "oobmediapolicy.h"

#include <QCryptographicHash>
#include <QMimeDatabase>
#include <QSet>
#include <algorithm>
#include <optional>
#include <utility>

namespace MessageFileShares {
namespace {
    enum class MediaLink { None, Image, Player };

    // A filename hint is enough to offer a preview. Do not probe arbitrary
    // URLs or promote links embedded in prose to file announcements.
    MediaLink mediaKind(const QString &text)
    {
        if (!text.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)
            && !text.startsWith(QLatin1String("http://"), Qt::CaseInsensitive))
            return MediaLink::None;
        const auto url = OobMediaPolicy::normalizedHttpSource(text);
        if (!url.isValid() || !url.userInfo().isEmpty() || url.fileName().isEmpty())
            return MediaLink::None;
        const auto mime = QMimeDatabase().mimeTypeForFile(url.fileName(), QMimeDatabase::MatchExtension).name();
        if (mime.startsWith(QLatin1String("image/")))
            return MediaLink::Image;
        if (mime.startsWith(QLatin1String("video/")) || mime.startsWith(QLatin1String("audio/")))
            return MediaLink::Player;
        return MediaLink::None;
    }

    bool omemoPublication(const QString &id)
    {
        return id.startsWith(QLatin1String("psi-omemo-")) && id.size() == 42
            && QByteArray::fromHex(id.mid(10).toLatin1()).toHex() == id.mid(10).toLatin1();
    }

    // The HTTP(S) sources a reference provides, in the form OOB URLs are compared in.
    QStringList httpSources(const XMPP::Reference &reference)
    {
        QStringList sources;
        if (!reference.isValid() || reference.type() != XMPP::Reference::Data)
            return sources;
        const auto       &media      = reference.mediaSharing();
        const QStringList candidates = media.isValid() ? media.sources : QStringList { reference.uri() };
        for (const auto &candidate : candidates) {
            const QUrl http = OobMediaPolicy::normalizedHttpSource(candidate);
            if (http.isValid())
                sources.append(http.toString(QUrl::FullyEncoded));
        }
        return sources;
    }

    QStringList encryptedUrls(const XMPP::StatelessFileSharing::EncryptedSource &encrypted)
    {
        using namespace XMPP::StatelessFileSharing;
        QStringList urls;
        // The existing authenticated HTTP transport implements this cipher and wire format.
        if (!encrypted.isValid() || encrypted.cipher() != Cipher::Aes256Gcm)
            return urls;
        for (const auto &source : encrypted.sources().items()) {
            auto url = source.url();
            if (source.type() != Source::Type::UrlData || url.scheme() != QLatin1String("https")
                || url.hasFragment())
                continue;
            url.setScheme(QStringLiteral("aesgcm"));
            url.setFragment(QString::fromLatin1((encrypted.iv() + encrypted.key()).toHex()));
            if (AesGcmUrl::parse(url))
                urls.append(url.toString(QUrl::FullyEncoded));
        }
        return urls;
    }

    // A file sharing in the form references have, or nothing if none of its sources can
    // be used. Without sources it is pending, and the sender may still have it.
    std::optional<FileShare> fromFileSharing(const XMPP::StatelessFileSharing::FileSharing &sharing)
    {
        using XMPP::StatelessFileSharing::Disposition;
        using XMPP::StatelessFileSharing::Source;
        QStringList sources, secure;
        const auto  items = sharing.sources().items();
        for (const auto &source : items) {
            if (source.type() == Source::Type::UrlData) {
                if (!OobMediaPolicy::normalizedHttpSource(source.url().toString(QUrl::FullyEncoded)).isValid())
                    continue;
                sources.append(source.url().toString(QUrl::FullyEncoded));
                if (source.url().scheme() == QLatin1String("https"))
                    secure.append(sources.last());
            } else if (source.type() == Source::Type::Encrypted) {
                if (sharing.file().size() && sharing.file().hasComputedHashes())
                    sources.append(encryptedUrls(source.encrypted()));
            } else if (source.type() == Source::Type::JinglePub) {
                const auto pub = source.jinglePub();
                sources.append(omemoPublication(pub.id()) ? pub.startUri()
                    : QStringLiteral("xmpp:%1?jingle-ft").arg(pub.from().full()));
            }
        }
        if (!items.isEmpty() && sources.isEmpty())
            return {};
        FileShare file;
        file.manualFetch = sharing.disposition() == Disposition::Attachment;
        if (sharing.file().hasComputedHashes()) {
            XMPP::MediaSharing media;
            media.file     = sharing.file();
            media.sources  = sources;
            file.reference = XMPP::Reference(XMPP::Reference::Data, sources.value(0));
            file.reference.setMediaSharing(media);
            return file;
        }
        // Without hashes nothing could tell a tampered file, so XEP-0447 leaves only secure sources.
        if (secure.isEmpty())
            return {};
        file.reference   = XMPP::Reference(XMPP::Reference::Data, secure.first());
        file.description = sharing.file().description();
        return file;
    }

    bool mergeFile(FileShare &target, const FileShare &incoming)
    {
        if (!target.hasContentHashes() || !incoming.hasContentHashes())
            return false;
        auto       media  = target.reference.mediaSharing();
        const auto other  = incoming.reference.mediaSharing();
        const auto hashes = media.file.computedHashes();
        const auto others = other.file.computedHashes();
        const bool common = std::any_of(hashes.cbegin(), hashes.cend(), [&others](const XMPP::Hash &hash) {
            return hash.type() != XMPP::Hash::Sha1 && !hash.data().isEmpty() && others.contains(hash);
        });
        // The same authenticated ciphertext URL is an exact publication identity,
        // even when both compatibility descriptors only carry a legacy SHA-1 hash.
        const bool sameEncryptedSource = std::any_of(other.sources.cbegin(), other.sources.cend(),
            [&media](const QString &uri) {
                return AesGcmUrl::parse(QUrl(uri)) && media.sources.contains(uri);
            });
        if ((!common && !sameEncryptedSource)
            || (media.file.size() && other.file.size() && media.file.size() != other.file.size())
            || !media.file.merge(other.file))
            return false;
        // Older SIMS descriptors may carry the HTTP ciphertext's generic MIME.
        // Prefer the original metadata supplied by the matching SFS descriptor.
        if ((media.file.mediaType().isEmpty() || media.file.mediaType() == QLatin1String("application/octet-stream"))
            && !other.file.mediaType().isEmpty())
            media.file.setMediaType(other.file.mediaType());
        media.sources += other.sources;
        media.sources.removeDuplicates();
        target.reference.setMediaSharing(media);
        target.manualFetch = target.manualFetch || incoming.manualFetch;
        if (target.description.isEmpty())
            target.description = incoming.description;
        return true;
    }

    bool overlapsRange(const QList<FileShare> &files, int begin, int end)
    {
        for (const auto &file : files) {
            const auto &reference = file.reference;
            if (reference.begin() >= 0 && reference.end() >= begin && reference.begin() <= end)
                return true;
        }
        return false;
    }
} // namespace

QList<QByteArray> omemoPublicationIds(const XMPP::Message &message, const XMPP::Jid &publisher)
{
    QList<QByteArray> ids;
    for (const auto &reference : message.references()) {
        for (const auto &uri : reference.mediaSharing().sources) {
            XMPP::Jid peer;
            QString id;
            if (XMPP::Jingle::JinglePub::parseStartUri(uri, &peer, &id) && peer == publisher && omemoPublication(id))
                ids.append(QByteArray::fromHex(id.mid(10).toLatin1()));
        }
    }
    return ids;
}

QString jingleFallback(const XMPP::Reference &reference)
{
    XMPP::Jid publisher;
    QString id;
    if (!XMPP::Jingle::JinglePub::parseStartUri(reference.uri(), &publisher, &id) || !omemoPublication(id))
        return {};
    const auto file = reference.mediaSharing().file;
    const auto digest = file.hash(XMPP::Hash::Sha256).toHex();
    if (!file.size() || digest.size() != 64)
        return {};
    return reference.uri() + QStringLiteral(";size=") + QString::number(*file.size())
        + QStringLiteral(";sha256=") + QString::fromLatin1(digest)
        + QStringLiteral(";name=") + QString::fromLatin1(QUrl::toPercentEncoding(file.name()))
        + QStringLiteral(";type=") + QString::fromLatin1(QUrl::toPercentEncoding(file.mediaType()));
}

bool hasJingleFallback(const XMPP::Message &message)
{
    const auto refs = message.references();
    return refs.size() == 1 && !message.body().isEmpty() && message.body() == jingleFallback(refs.first());
}

static XMPP::Reference parseJingleFallback(const QString &body)
{
    if (body.size() > 8192 || !body.contains(QLatin1String("?jingle;id=psi-omemo-")))
        return {};
    const auto split = body.indexOf(QLatin1String(";size="));
    if (split < 0)
        return {};
    const auto fields = body.mid(split + 1).split(QLatin1Char(';'));
    if (fields.size() != 4)
        return {};
    bool ok = false;
    const auto size = fields.at(0).mid(5).toLongLong(&ok);
    const auto digest = QByteArray::fromHex(fields.at(1).mid(7).toLatin1());
    if (!ok || size < 0 || digest.size() != 32)
        return {};
    XMPP::MediaSharing media;
    media.file.setSize(quint64(size));
    media.file.addHash(XMPP::Hash(XMPP::Hash::Sha256, digest));
    media.file.setName(QUrl::fromPercentEncoding(fields.at(2).mid(5).toLatin1()));
    media.file.setMediaType(QUrl::fromPercentEncoding(fields.at(3).mid(5).toLatin1()));
    media.sources.append(body.left(split));
    XMPP::Reference ref(XMPP::Reference::Data, media.sources.first());
    ref.setMediaSharing(media);
    if (jingleFallback(ref) != body)
        return {};
    ref.setRange(0, body.size() - 1);
    return ref;
}

XMPP::StatelessFileSharing::FileSharing encryptedSharing(const XMPP::Reference &reference)
{
    using namespace XMPP::StatelessFileSharing;
    const auto media = reference.mediaSharing();
    if (!media.file.size() || !media.file.hasComputedHashes())
        return {};
    Sources sources;
    for (const auto &uri : media.sources) {
        XMPP::Jid peer;
        QString id;
        if (XMPP::Jingle::JinglePub::parseStartUri(uri, &peer, &id) && omemoPublication(id)) {
            XMPP::Jingle::JinglePub pub;
            pub.setId(id);
            pub.setFrom(peer);
            pub.addDescription(XMPP::Jingle::FileTransfer::NS);
            sources.add(Source::fromJinglePub(pub));
            continue;
        }
        const auto parsed = AesGcmUrl::parse(QUrl(uri));
        if (!parsed)
            continue;
        Sources transport;
        transport.add(Source::fromUrl(parsed->transport));
        EncryptedSource encrypted;
        encrypted.setCipher(Cipher::Aes256Gcm);
        encrypted.setKey(parsed->key);
        encrypted.setIv(parsed->iv);
        encrypted.setSources(transport);
        sources.add(Source::fromEncrypted(encrypted));
    }
    if (sources.isEmpty())
        return {};
    FileSharing sharing;
    sharing.setFile(media.file);
    sharing.setSources(sources);
    sharing.setDisposition(Disposition::Inline);
    return sharing;
}

bool requiresEncryption(const XMPP::Message &message)
{
    const auto containsKey = [](const QString &text) {
        return text.contains(QLatin1String("aesgcm://"), Qt::CaseInsensitive)
            || text.contains(QLatin1String("?jingle;id=psi-omemo-"), Qt::CaseInsensitive);
    };
    if (containsKey(message.body()))
        return true;
    for (const auto &reference : message.references()) {
        if (containsKey(reference.uri()))
            return true;
        for (const auto &source : reference.mediaSharing().sources)
            if (containsKey(source))
                return true;
    }
    for (const auto &url : message.urlList())
        if (containsKey(url.url()))
            return true;
    for (const auto &sharing : message.fileSharings())
        for (const auto &source : sharing.sources().items())
            if (source.type() == XMPP::StatelessFileSharing::Source::Type::Encrypted
                || (source.type() == XMPP::StatelessFileSharing::Source::Type::JinglePub
                    && omemoPublication(source.jinglePub().id()))
                || (source.type() == XMPP::StatelessFileSharing::Source::Type::UrlData
                    && containsKey(source.url().toString(QUrl::FullyEncoded))))
                return true;
    return false;
}

bool FileShare::hasContentHashes() const
{
    return reference.isValid() && reference.mediaSharing().isValid()
        && reference.mediaSharing().file.hasComputedHashes();
}

QUrl FileShare::url() const
{
    if (!reference.isValid() || reference.mediaSharing().isValid() || reference.type() != XMPP::Reference::Data)
        return {};
    return OobMediaPolicy::normalizedHttpSource(reference.uri());
}

Result collect(const XMPP::Message &message)
{
    Result        result;
    QSet<QString> covered, blocked, manualSources;
    for (const auto &sharing : message.fileSharings()) {
        for (const auto &source : sharing.sources().items()) {
            if (source.type() == XMPP::StatelessFileSharing::Source::Type::Encrypted) {
                if (sharing.disposition() == XMPP::StatelessFileSharing::Disposition::Attachment)
                    for (const auto &uri : encryptedUrls(source.encrypted()))
                        manualSources.insert(uri);
                continue;
            }
            if (source.type() != XMPP::StatelessFileSharing::Source::Type::UrlData)
                continue;
            const auto url = OobMediaPolicy::normalizedHttpSource(source.url().toString(QUrl::FullyEncoded));
            if (!url.isValid())
                continue;
            const auto canonical = url.toString(QUrl::FullyEncoded);
            if (sharing.disposition() == XMPP::StatelessFileSharing::Disposition::Attachment)
                manualSources.insert(canonical);
            if (!sharing.file().hasComputedHashes() && url.scheme() != QLatin1String("https"))
                blocked.insert(canonical);
        }
    }
    for (const auto &reference : message.references()) {
        const FileShare file { reference, {} };
        if (file.hasContentHashes() || file.url().isValid())
            result.files.append(file);
    }
    // Preserve protocol order; persisted history ordinals address this projection.
    for (const auto &sharing : message.fileSharings()) {
        const auto file = fromFileSharing(sharing);
        if (!file)
            continue;
        bool merged = false;
        for (auto &existing : result.files) {
            if (mergeFile(existing, *file)) {
                merged = true;
                break;
            }
        }
        if (!merged)
            result.files.append(*file);
    }
    // Even an unsupported SIMS descriptor can identify its compatibility OOB
    // copy. Do not turn that copy into a less constrained URL-only download.
    for (const auto &reference : message.references())
        for (const auto &source : httpSources(reference))
            covered.insert(source);
    for (const auto &file : std::as_const(result.files))
        for (const auto &source : httpSources(file.reference))
            covered.insert(source);

    const auto  urls = message.urlList();
    QStringList originals;
    for (const auto &url : urls)
        originals.append(url.url());
    const auto candidates = OobMediaPolicy::classify(covered, originals);

    for (int i = 0; i < urls.size(); ++i) {
        const auto &url       = urls.at(i);
        const auto &candidate = candidates.at(i);
        if (!candidate.source.isValid()) {
            result.links.append(url);
            continue;
        }
        const QString canonical = candidate.source.toString(QUrl::FullyEncoded);
        if (blocked.contains(canonical))
            continue; // Preserve the fallback body instead of automatically fetching an insecure SFS source.
        if (candidate.redundant) {
            // Already an file, but the OOB description may still name it.
            if (!url.desc().isEmpty()) {
                for (auto &file : result.files) {
                    if (file.description.isEmpty() && httpSources(file.reference).contains(canonical)) {
                        file.description = url.desc();
                        break;
                    }
                }
            }
            continue;
        }
        result.files.append({ XMPP::Reference(XMPP::Reference::Data, url.url()), url.desc(), false, true });
    }
    // XEP-0454's legacy OMEMO format carries a standalone encrypted URL in
    // the body, without an unencrypted OOB element. Existing protocol slots
    // keep their ordinal: synthesize this fallback only without other files.
    if (result.files.isEmpty()) {
        const auto body = message.body().trimmed();
        if (message.wasEncrypted()) {
            const auto ref = parseJingleFallback(body);
            if (ref.isValid())
                result.files.append({ ref, {}, false, false });
        }
        if (const auto url = OobMediaPolicy::normalizedHttpSource(body); url.scheme() == QLatin1String("aesgcm")) {
            result.files.append(
                { XMPP::Reference(XMPP::Reference::Data, url.toString(QUrl::FullyEncoded)), {}, false, true });
        }
    }
    // Compatibility copies with only weak/no common hashes still must not
    // automatically fetch the very HTTP source declared manual by SFS.
    for (auto &file : result.files)
        for (const auto &source : httpSources(file.reference))
            if (manualSources.contains(source))
                file.manualFetch = true;
    return result;
}

bool addMediaLinkOob(XMPP::Message &message)
{
    const auto text = message.body().trimmed();
    if (hasFileShares(message) || std::any_of(text.cbegin(), text.cend(), [](QChar c) { return c.isSpace(); })
        || mediaKind(text) == MediaLink::None)
        return false;
    // Preserve the complete original URL, including signed query strings.
    message.urlAdd(XMPP::Url(text));
    return true;
}

Result forDisplay(const XMPP::Message &message)
{
    auto       result = collect(message);
    const auto body   = message.body();
    // A body-only client may omit XEP-0066. Do not alter stored protocol
    // ordinals or reinterpret a rejected attachment as an ordinary URL.
    if (result.files.isEmpty()) {
        if (hasFileShares(message))
            return result;

        // Keep inclusive UTF-16 positions in the original body, including
        // repeated URLs and arbitrary Unicode whitespace between links.
        int links = 0;
        for (int pos = 0; pos < body.size();) {
            if (body.at(pos).isSpace()) {
                ++pos;
                continue;
            }
            const int start = pos;
            while (pos < body.size() && !body.at(pos).isSpace())
                ++pos;
            const auto token = QStringView(body).mid(start, pos - start);
            if (!token.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
                && !token.startsWith(QLatin1String("https://"), Qt::CaseInsensitive))
                continue;
            const auto text = token.toString();
            const auto kind = mediaKind(text);
            if (kind == MediaLink::None) {
                if (OobMediaPolicy::normalizedHttpSource(text).isValid())
                    ++links;
                continue;
            }
            ++links;
            FileShare preview;
            preview.reference = XMPP::Reference(XMPP::Reference::Data, text);
            preview.reference.setRange(start, pos - 1);
            preview.manualFetch = kind == MediaLink::Player;
            preview.previewOnly = true;
            result.files.append(preview);
        }
        // Preserve the existing single-link-in-prose behavior.
        if (links == 1 && !result.files.isEmpty() && body.trimmed() != result.files.first().reference.uri())
            result.files.clear();
        return result;
    }
    for (auto it = result.files.begin(); it != result.files.end();) {
        if (!it->fromOob) {
            ++it;
            continue;
        }
        // The body may spell the OOB URL as sent or without its fragment.
        QString inBody = it->reference.uri();
        int     at     = body.indexOf(inBody);
        // The displayed body may contain a literal space or different
        // escape casing. Replace the entire original URL, including its key.
        if (at < 0 && inBody.startsWith(QLatin1String("aesgcm://"))
            && OobMediaPolicy::normalizedHttpSource(body.trimmed()) == it->url()) {
            inBody = body.trimmed();
            at = body.indexOf(inBody);
        }
        if (at < 0 && inBody.indexOf(QLatin1Char('#')) > 0) {
            inBody = inBody.left(inBody.indexOf(QLatin1Char('#')));
            at     = body.indexOf(inBody);
        }
        const bool onlyUrl = at >= 0 && body.trimmed() == inBody;
        if (at >= 0 && !onlyUrl) {
            it = result.files.erase(it);
            continue;
        }
        const int end      = at + int(inBody.size()) - 1; // Psi treats 'end' as inclusive
        bool      overlaps = false;
        for (const auto &reference : message.references())
            if (reference.begin() >= 0 && reference.end() >= at && reference.begin() <= end)
                overlaps = true;
        if (onlyUrl && !overlaps && !overlapsRange(result.files, at, end))
            it->reference.setRange(at, end);
        ++it;
    }
    // XEP-0385 senders may locate a share's body text with XEP-0428
    // fallbacks instead of reference begin/end. Assign those ranges, in
    // body order, to the media shares that have no range of their own.
    QList<QPair<int, int>> fallbackRanges; // UTF-16 [from, to)
    for (const auto &ns :
         { QStringLiteral("urn:xmpp:sims:1"), XMPP::StatelessFileSharing::NS, QStringLiteral("jabber:x:oob") }) {
        for (const auto &range : message.bodyFallbacks(ns)) {
            int from = -1, to = -1;
            if (range.toUtf16(body, from, to) && to > from && !fallbackRanges.contains({ from, to }))
                fallbackRanges.append({ from, to });
        }
        if (!fallbackRanges.isEmpty())
            break; // Ranges for the shares take precedence; OOB ranges are a fallback for them.
    }
    std::sort(fallbackRanges.begin(), fallbackRanges.end());
    for (auto &file : result.files) {
        if (fallbackRanges.isEmpty())
            break;
        auto &r = file.reference;
        if (r.begin() < 0 && r.mediaSharing().isValid()) {
            const auto range = fallbackRanges.takeFirst();
            r.setRange(range.first, range.second - 1); // Psi treats 'end' as inclusive
        }
    }

    return result;
}

XMPP::Hash urlIdentity(const QUrl &url)
{
    const QByteArray key = QByteArrayLiteral("psi-oob-url-v1:") + url.toString(QUrl::FullyEncoded).toUtf8();
    return XMPP::Hash(XMPP::Hash::Sha256, QCryptographicHash::hash(key, QCryptographicHash::Sha256));
}
} // namespace MessageFileShares
