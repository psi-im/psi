/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QUuid>

// Local evidence for a message's author, scoped to one room. Never use a
// stanza ID, origin ID or a nickname as evidence of continued ownership.
namespace MucMessageAuthor {
enum class Policy { Unknown, OccupantId, NonAnonymous, SemiAnonymous };

inline QString occupant(const QString &id)
{
    return id.isEmpty() ? QString() : QStringLiteral("o:") + id;
}

// A visit belongs to a live, available occupant only. End it on unavailable
// (including a nick change), loss of the room or a change of real JID.
inline QString identify(Policy policy, const QString &id, QString *visit = nullptr)
{
    if (policy == Policy::OccupantId)
        return occupant(id); // Missing ID in a supporting room must fail closed.
    if (policy == Policy::Unknown || !visit)
        return {};
    // XEP-0421: ignore any supplied ID without a room disco announcement.
    if (visit->isEmpty())
        *visit = QUuid::createUuid().toString(QUuid::WithoutBraces);
    return (policy == Policy::NonAnonymous ? QStringLiteral("v:") : QStringLiteral("s:")) + *visit;
}

inline bool same(const QString &a, const QString &b) { return !a.isEmpty() && a == b; }

inline bool canRetract(const QString &key)
{
    // XEP-0424 requires an occupant ID in semi-anonymous rooms.
    return key.startsWith(QLatin1String("o:")) || key.startsWith(QLatin1String("v:"));
}

inline QString fromExtra(const QString &json)
{
    return QJsonDocument::fromJson(json.toUtf8()).object().value(QStringLiteral("psi:muc-author")).toString();
}
} // namespace MucMessageAuthor
