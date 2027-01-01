/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "aesgcmurl.h"
#include "iris/xmpp_features.h"
#include "iris/xmpp_message.h"
#include "iris/xmpp_reference.h"
#include "iris/xmpp_url.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QUrl>

// Message-local file announcements normalized from SIMS, SFS and OOB. These
// values own no transfers, cache entries or publication lifetime. They are
// unrelated to attaching one message to another (XEP-0367).
namespace MessageFileShares {
// An aesgcm URL contains the decryption key and must never be sent in clear.
inline bool containsKey(const QString &text)
{
    return text.contains(QLatin1String("aesgcm://"), Qt::CaseInsensitive)
        || text.contains(QLatin1String("?jingle;id=psi-omemo-"), Qt::CaseInsensitive);
}

bool requiresEncryption(const XMPP::Message &message);

QList<QByteArray> omemoPublicationIds(const XMPP::Message &message, const XMPP::Jid &publisher);

// Standalone body for a private JinglePub share on body-only OMEMO devices.
QString jingleFallback(const XMPP::Reference &reference);
bool hasJingleFallback(const XMPP::Message &message);

// SFS representation of a protected publication, alongside its SIMS/URL fallback.
XMPP::StatelessFileSharing::FileSharing encryptedSharing(const XMPP::Reference &reference);

// A cheap, conservative payload check, including unsupported references/URLs.
inline bool hasFileShares(const XMPP::Message &message)
{
    return (message.wasEncrypted() && message.body().contains(QLatin1String("?jingle;id=psi-omemo-")))
        || !message.references().isEmpty() || !message.fileSharings().isEmpty() || !message.urlList().isEmpty()
        || (message.body().trimmed().startsWith(QLatin1String("aesgcm:"), Qt::CaseInsensitive)
            && bool(AesGcmUrl::parse(QUrl(message.body().trimmed()))));
}

struct FileShare {
    XMPP::Reference reference;           // the message's own, or a URL-only data reference for an OOB URL
    QString         description;         // the OOB description of that URL, if any
    bool            manualFetch = false; // XEP-0447: not to be fetched without the user asking
    bool            fromOob     = false; // OOB-only announcement; the view chooses its placement
    bool            previewOnly = false; // Inferred from body text. Keep the original link when previews are disabled.

    QList<QPair<int, int>> repeats = { }; // Additional inclusive UTF-16 ranges, presentation only.

    // A file known by its hashes.
    bool hasContentHashes() const;
    // The HTTP(S) URL of a file known by nothing else, invalid for any other share.
    QUrl url() const;
};

struct Result {
    QList<FileShare> files;
    XMPP::UrlList    links; // OOB URLs that are not HTTP(S), shown as plain links
};

// Registration and the SFS source must name the same published session.
inline QString plainPublicationId(const XMPP::Hash &hash) { return QStringLiteral("psi-file-") + hash.toString(); }

// Positions are UTF-16 insertion points in the caption, in document order.
struct Placement {
    int offset;
    int slot;
};
XMPP::Message composePlain(const QString &caption, const QMap<int, XMPP::Reference> &uploads,
                           const QList<Placement> &positions, const XMPP::Features &peer = { });

// Stable protocol order: file references, then SFS, then remaining HTTP(S) OOB.
// Does not infer body ranges or apply presentation filtering.
Result collect(const XMPP::Message &message);

// Add XEP-0066 only for a standalone media link without existing metadata.
// The original body remains a complete fallback for text-only clients.
bool addMediaLinkOob(XMPP::Message &message);

// Presentation projection: leave OOB URLs embedded in prose as ordinary links,
// infer previews for standalone and multiple body links, and apply fallback ranges.
// Does not change the message.
Result forDisplay(const XMPP::Message &message);

// Identifies a URL-only file by its address. This is never a checksum of the content.
XMPP::Hash urlIdentity(const QUrl &url);
}
