// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QDir>
#include <QHash>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>

class DesktopSoundTheme {
public:
    static QStringList roots()
    {
        QStringList result;
        for (const auto &path : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation))
            result.append(path + "/sounds");
        return result;
    }

    static QStringList installed(const QStringList &paths = roots())
    {
        QStringList themes;
        for (const auto &path : paths) {
            const QDir root(path);
            for (const auto &name : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                if (QFileInfo(root.filePath(name + "/index.theme")).isFile() && !themes.contains(name))
                    themes.append(name);
            }
        }
        themes.sort();
        return themes;
    }

    DesktopSoundTheme() = default;
    explicit DesktopSoundTheme(const QString &name, const QStringList &paths = roots())
    {
        if (!name.isEmpty()) {
            addTheme(name, paths);
            if (!directories.isEmpty())
                addTheme("freedesktop", paths);
        }
    }

    QString resolve(const QString &file) const
    {
        // Only replace bundled defaults. Preserve custom paths, !beep and disabled entries.
        static const QHash<QString, QString> events { { "sound/chat1.wav", "message-new-instant" },
                                                      { "sound/chat2.wav", "message-new-instant" },
                                                      { "sound/send.wav", "message-sent-instant" },
                                                      { "sound/online.wav", "service-login" },
                                                      { "sound/offline.wav", "service-logout" },
                                                      { "sound/ring.wav", "phone-incoming-call" },
                                                      { "sound/ringback.wav", "phone-outgoing-calling" },
                                                      { "sound/ft_complete.wav", "complete-download" },
                                                      { "sound/ft_incoming.wav", "file-transfer-incoming" } };
        const auto                           event = events.value(file);
        if (event.isEmpty())
            return file;

        for (const auto &theme : directories) {
            QString id = event;
            while (!id.isEmpty()) {
                for (const auto &dir : theme) {
                    const QString base = dir + '/' + id;
                    for (const auto suffix : { ".disabled", ".oga", ".ogg", ".wav" }) {
                        const auto path = base + suffix;
                        if (QFileInfo(path).isFile())
                            return path.endsWith(".disabled") ? QString() : path;
                    }
                }
                const int dash = id.lastIndexOf('-');
                if (dash < 0)
                    break;
                id.truncate(dash);
            }
        }
        return file;
    }

private:
    void addTheme(const QString &name, const QStringList &paths)
    {
        if (name.isEmpty() || name.contains('/') || name == "." || name == ".." || visited.contains(name)
            || visited.size() >= 32)
            return;
        visited.insert(name);
        for (const auto &path : paths) {
            const auto index = path + '/' + name + "/index.theme";
            if (!QFileInfo(index).isFile())
                continue;
            QSettings   settings(index, QSettings::IniFormat);
            QStringList dirs;
            for (const auto &subdir : settings.value("Sound Theme/Directories").toStringList()) {
                if (subdir.isEmpty() || subdir.contains("..") || subdir.startsWith('/'))
                    continue;
                const auto profile = settings.value(subdir + "/OutputProfile", "stereo").toString();
                if (profile != "stereo")
                    continue;
                for (const auto &root : paths)
                    dirs.append(root + '/' + name + '/' + subdir);
            }
            if (!dirs.isEmpty())
                directories.append(dirs);
            for (const auto &parent : settings.value("Sound Theme/Inherits").toStringList())
                addTheme(parent, paths);
            break;
        }
    }

    QList<QStringList> directories;
    QSet<QString>      visited;
};
