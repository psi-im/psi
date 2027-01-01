// SPDX-License-Identifier: GPL-2.0-or-later
#include "desktopsoundtheme.h"
#include <QTemporaryDir>
#include <QtTest>

class DesktopSoundThemeTest : public QObject {
    Q_OBJECT
private slots:
    void resolveEvents()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString     user   = tmp.path() + "/local";
        const QString     system = tmp.path() + "/system";
        const QStringList roots { user, system };
        auto              put = [](const QString &path, const QByteArray &data = { }) {
            QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(data), qint64(data.size()));
        };
        put(system + "/child/index.theme",
            "[Sound Theme]\nDirectories=surround,stereo\nInherits=parent\n[surround]\nOutputProfile=surround-51\n");
        put(system + "/parent/index.theme", "[Sound Theme]\nDirectories=stereo\nInherits=child\n");
        put(system + "/freedesktop/index.theme", "[Sound Theme]\nDirectories=stereo\n");
        put(system + "/child/surround/message-new-instant.wav");
        put(system + "/child/stereo/message-new-instant.oga");
        put(user + "/child/stereo/message-new-instant.wav");
        put(system + "/parent/stereo/message-sent.ogg");
        put(system + "/parent/stereo/phone-incoming-call.wav");
        put(user + "/child/stereo/phone-incoming-call.disabled");
        put(system + "/freedesktop/stereo/service-login.oga");
        QCOMPARE(DesktopSoundTheme::installed(roots), QStringList({ "child", "freedesktop", "parent" }));
        const DesktopSoundTheme theme("child", roots);
        QCOMPARE(theme.resolve("sound/chat2.wav"), user + "/child/stereo/message-new-instant.wav");
        QCOMPARE(theme.resolve("sound/send.wav"), system + "/parent/stereo/message-sent.ogg");
        QCOMPARE(theme.resolve("sound/online.wav"), system + "/freedesktop/stereo/service-login.oga");
        QVERIFY(theme.resolve("sound/ring.wav").isEmpty());
        for (const auto &file : QStringList { "-sound/chat2.wav", "!beep", "/custom/chat2.wav", "sound/offline.wav" })
            QCOMPARE(theme.resolve(file), file);
        QCOMPARE(DesktopSoundTheme("missing", roots).resolve("sound/online.wav"), QString("sound/online.wav"));
    }
};
QTEST_GUILESS_MAIN(DesktopSoundThemeTest)
#include "desktopsoundtheme.moc"
