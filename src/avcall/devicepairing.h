// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QByteArray>
#include <QList>
#include <QRegularExpression>
#include <QString>

namespace MediaDevices {
struct Device {
    QByteArray id;
    QString    name;
};
using Devices = QList<Device>;

struct Selection {
    QByteArray calls;
    QByteArray qt;
    bool       separate = false;
};

// PsiMedia IDs may be complete GStreamer launch lines. Only compare whole
// property values. Never use substring matches (e.g. video1 and video10).
inline QByteArray nativeId(const QByteArray &id)
{
    // moc misparses the embedded quotes in a raw string when scanning this header.
    static const QRegularExpression property(
        QStringLiteral("(?:^|\\s)(?:device|device-path|device-id|path)=(?:\"([^\"]+)\"|(\\S+))"));
    const auto m   = property.match(QString::fromUtf8(id));
    QByteArray key = id;
    if (m.hasMatch()) {
        key = (m.captured(1).isEmpty() ? m.captured(2) : m.captured(1)).toUtf8();
        key.replace("\\\\", "\\");
    }
    // Windows audio endpoint IDs contain case-insensitive GUIDs. Keep
    // opaque Qt IDs and case-sensitive Unix paths byte-for-byte.
    if (key.startsWith('{') && key.endsWith('}') && key.contains("}.{"))
        return key.toLower();
    return key;
}

inline int bestMatch(const Device &source, const Devices &targets)
{
    if (source.id.isEmpty() || source.id == "pulsesink" || source.id == "pulsesrc")
        return -1;
    const auto name = source.name.simplified().toCaseFolded();
    const auto key  = nativeId(source.id);
    int        best = -1, score = 0;
    for (int i = 0; i < targets.size(); ++i) {
        const auto &target = targets[i];
        if (target.id.isEmpty() || target.id == "pulsesink" || target.id == "pulsesrc")
            continue;
        int        rank  = 0;
        const auto other = nativeId(target.id);
        if (key == other)
            rank = 2;
        else if ((key.startsWith("/dev/") && other.startsWith("/dev/"))
                 || (key.contains("}.{") && other.contains("}.{")))
            continue;
        else if (!name.isEmpty() && name == target.name.simplified().toCaseFolded())
            rank = 1;
        if (rank > score) {
            best  = i;
            score = rank;
        } else if (rank == score)
            best = -1;
    }
    return best;
}

inline QByteArray counterpart(const QByteArray &id, const Devices &from, const Devices &to)
{
    for (int i = 0; i < from.size(); ++i) {
        if (from[i].id != id)
            continue;
        const int other = bestMatch(from[i], to);
        if (other >= 0 && bestMatch(to[other], from) == i)
            return to[other].id;
    }
    return { };
}

inline Selection resolve(Selection s, const Devices &calls, const Devices &qt)
{
    if (!s.separate) {
        if (s.qt.isEmpty())
            s.qt = counterpart(s.calls, calls, qt);
        else if (s.calls.isEmpty())
            s.calls = counterpart(s.qt, qt, calls);
    }
    return s;
}
} // namespace MediaDevices
