/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QDir>
#include <QDirIterator>
#include <QSet>
#include <QStorageInfo>

namespace FileSharingTemp {
inline bool hasSpace(const QString &directory, quint64 bytes)
{
    constexpr quint64 reserve = 16 * 1024 * 1024;
    const QStorageInfo volume(directory);
    if (!volume.isValid() || volume.bytesAvailable() < 0)
        return true; // The actual write still checks for errors.
    const auto available = quint64(volume.bytesAvailable());
    return available >= reserve && bytes <= available - reserve;
}

// Only called after taking the active profile lock and before starting transfers.
inline void cleanPreviousSession(const QString &path)
{
    const QDir dir(path);
    if (path.isEmpty() || QFileInfo(path).isSymLink() || !dir.exists())
        return;
    const auto flags = QDir::NoDotAndDotDot | QDir::NoSymLinks;
    for (const auto &entry : dir.entryInfoList({ QStringLiteral("open-??????") }, flags | QDir::Dirs))
        QDir(entry.absoluteFilePath()).removeRecursively();
    const QStringList patterns { QStringLiteral("psi-media-cipher-??????"), QStringLiteral("psi-media-plain-??????"),
                                 QStringLiteral("psi-media-ready-??????"), QStringLiteral("psishare-??????.png"),
                                 QStringLiteral("psi-??????"), QStringLiteral("psi-??????.*") };
    for (const auto &entry : dir.entryInfoList(patterns, flags | QDir::Files))
        QFile::remove(entry.absoluteFilePath());
}

inline quint64 bytesUsed(const QString &path, const QSet<QString> &reservedDirectories = {})
{
    if (path.isEmpty() || QFileInfo(path).isSymLink())
        return 0;
    quint64 bytes = 0;
    QDirIterator files(path, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        files.next();
        const auto info = files.fileInfo();
        if (reservedDirectories.isEmpty() || !reservedDirectories.contains(info.absolutePath()))
            bytes += quint64(info.size());
    }
    return bytes;
}
} // namespace FileSharingTemp
