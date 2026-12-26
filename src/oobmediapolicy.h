/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "aesgcmurl.h"
#include <QList>
#include <QSet>
#include <QStringList>
#include <QUrl>

// Which out-of-band URLs become attachments. A URL is never a checksum for the referenced bytes.
namespace OobMediaPolicy {

inline QUrl normalizedHttpSource(const QString &source)
{
    auto encoded = source.toUtf8();
    // Some legacy senders leave spaces in the encrypted file name.
    // Preserve existing escapes and strict validation of the rest of the URL.
    if (source.startsWith(QLatin1String("aesgcm://"), Qt::CaseInsensitive)) {
        const int path = encoded.indexOf('/', 9);
        const int end = encoded.indexOf('#');
        if (path >= 0 && end > path) {
            const auto query = encoded.indexOf('?', path);
            const int length = (query >= 0 && query < end ? query : end) - path;
            encoded.replace(path, length, encoded.mid(path, length).replace(" ", "%20"));
        }
    }
    const QUrl url = QUrl::fromEncoded(encoded, QUrl::StrictMode);
    if (const auto encrypted = AesGcmUrl::parse(url)) {
        auto normalized = url;
        normalized.setFragment(QString::fromLatin1((encrypted->iv + encrypted->key).toHex()));
        return normalized;
    }
    if (!url.isValid() || url.host().isEmpty()
        || (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http")))
        return {};
    // Fragments are local to the referring client, not part of HTTP fetches.
    return QUrl(url.toString(QUrl::FullyEncoded | QUrl::RemoveFragment));
}

struct Candidate {
    QString original;
    QUrl    source;    // invalid for non-HTTP URLs, which stay plain links
    bool    redundant; // already a SIMS source or repeated in OOB
};

inline QList<Candidate> classify(const QSet<QString> &simsSources, const QStringList &oobUrls)
{
    QList<Candidate> result;
    QSet<QString> seen;
    for (const QString &original : oobUrls) {
        const QUrl source = normalizedHttpSource(original);
        if (!source.isValid()) {
            result.append({ original, {}, false }); // Preserve original OOB link.
            continue;
        }
        const QString canonical = source.toString(QUrl::FullyEncoded);
        const bool redundant = simsSources.contains(canonical) || seen.contains(canonical);
        result.append({ original, source, redundant });
        seen.insert(canonical);
    }
    return result;
}

} // namespace OobMediaPolicy
