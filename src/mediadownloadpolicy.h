/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QList>
#include <QString>
#include <QtGlobal>

// How much of a shared file Psi downloads without being asked. As in
// Conversations, chats download from contacts in the roster and from oneself;
// group chats download from everyone. Each has its own size limit, and what
// the user asks for is never limited.
namespace MediaDownloadPolicy {
inline constexpr quint64 SharesQuota = 256ULL * 1024 * 1024;
inline constexpr quint64 TemporaryLimit = SharesQuota / 2;

inline bool needsDestination(quint64 bytes) { return bytes > TemporaryLimit; }

struct Settings {
    bool    previews          = true; // options.ui.chat.show-previews
    bool    groupchatPreviews = true; // options.ui.muc.show-previews
    quint64 chatLimit         = 0;    // options.ui.chat.auto-download-size, 0 for never
    quint64 groupchatLimit    = 0;    // options.ui.muc.auto-download-size, 0 for never
};

inline bool previewsEnabled(const Settings &settings, bool groupchat)
{
    return groupchat ? settings.groupchatPreviews : settings.previews;
}

// The largest file the view may download by itself, 0 for none.
inline quint64 limit(const Settings &settings, bool groupchat, bool trustedSender)
{
    if (!previewsEnabled(settings, groupchat))
        return 0;
    const auto configured = groupchat ? settings.groupchatLimit : (trustedSender ? settings.chatLimit : 0);
    return qMin(configured, TemporaryLimit);
}

// A fresh save needs one Jingle request. Keep seekable playback and partial
// downloads on the range scheduler even when the requested span starts at zero.
inline bool preferWholeJingle(const QString &mime, bool emptyCache)
{
    return emptyCache && !mime.startsWith(QLatin1String("audio/"), Qt::CaseInsensitive)
        && !mime.startsWith(QLatin1String("video/"), Qt::CaseInsensitive);
}

// The limits offered in the options, in bytes; 0 means only when asked.
inline QList<quint64> choices()
{
    return { 0, 512 * 1024, 1024 * 1024, 5 * 1024 * 1024, 10 * 1024 * 1024, 50 * 1024 * 1024 };
}
} // namespace MediaDownloadPolicy
