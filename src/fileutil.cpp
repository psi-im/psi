/*
 * fileutil.h - common file dialogs
 * Copyright (C) 2008  Michail Pishchagin
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "fileutil.h"

#include "psioptions.h"

#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>

#if defined(Q_OS_LINUX) && defined(USE_DBUS)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif

#include <sys/types.h>
#ifdef Q_OS_WIN
#include <sys/utime.h>
#else
#include <utime.h>
#endif

static QString lastUsedOpenPathOptionPath = "options.ui.last-used-open-path";
static QString lastUsedSavePathOptionPath = "options.ui.last-used-save-path";

QString FileUtil::lastUsedOpenPath()
{
    return PsiOptions::instance()->getOption(lastUsedOpenPathOptionPath).toString();
}

void FileUtil::setLastUsedOpenPath(const QString &path)
{
    QFileInfo fi(path);
    if (fi.exists()) {
        PsiOptions::instance()->setOption(lastUsedOpenPathOptionPath, path);
    }
}

QString FileUtil::lastUsedSavePath()
{
    return PsiOptions::instance()->getOption(lastUsedSavePathOptionPath).toString();
}

void FileUtil::setLastUsedSavePath(const QString &path)
{
    QFileInfo fi(path);
    if (fi.exists()) {
        PsiOptions::instance()->setOption(lastUsedSavePathOptionPath, path);
    }
}

QString FileUtil::getOpenFileName(QWidget *parent, const QString &caption, const QString &filter,
                                  QString *selectedFilter)
{
    while (true) {
        if (lastUsedOpenPath().isEmpty()) {
            setLastUsedOpenPath(QDir::homePath());
        }
        QString fileName = QFileDialog::getOpenFileName(parent, caption, lastUsedOpenPath(), filter, selectedFilter);
        if (!fileName.isEmpty()) {
            QFileInfo fi(fileName);
            if (!fi.exists()) {
                QMessageBox::information(parent, tr("Error"), tr("The file specified does not exist."));
                continue;
            }

            setLastUsedOpenPath(fi.path());
            return fileName;
        }
        break;
    }

    return QString();
}

QStringList FileUtil::getOpenFileNames(QWidget *parent, const QString &caption, const QString &filter,
                                       QString *selectedFilter)
{
    while (true) {
        if (lastUsedOpenPath().isEmpty()) {
            setLastUsedOpenPath(QDir::homePath());
        }
        QStringList result;
        QStringList fileNames
            = QFileDialog::getOpenFileNames(parent, caption, lastUsedOpenPath(), filter, selectedFilter);
        for (const QString &fileName : std::as_const(fileNames)) {
            QFileInfo fi(fileName);
            if (!fi.exists()) {
                QMessageBox::information(parent, tr("Error"), tr("The file specified does not exist."));
                continue;
            }
            result << fileName;
            setLastUsedOpenPath(fi.path());
        }
        return result;
    }
}

QString FileUtil::getSaveFileName(QWidget *parent, const QString &caption, const QString &defaultFileName,
                                  const QString &filter, QString *selectedFilter)
{
    const auto dir = QDir(saveDialogDirectory(false)).filePath(defaultFileName);
    const auto suffix = QFileInfo(defaultFileName).suffix();
    QString fileName;
    if (filter.isEmpty() && !suffix.isEmpty()) {
        // Apply the suggested suffix before Qt asks about overwriting the
        // destination. An explicit extension entered by the user still wins.
        QPointer<QFileDialog> dialog = new QFileDialog(parent, caption, dir);
        dialog->setAcceptMode(QFileDialog::AcceptSave);
        dialog->setDefaultSuffix(suffix);
        if (dialog->exec() == QDialog::Accepted && dialog) {
            fileName = dialog->selectedFiles().value(0);
            if (selectedFilter)
                *selectedFilter = dialog->selectedNameFilter();
        }
        delete dialog.data();
    } else {
        fileName = QFileDialog::getSaveFileName(parent, caption, dir, filter, selectedFilter);
    }
    if (!fileName.isEmpty()) {
        QFileInfo fi(fileName);
        if (QDir(fi.path()).exists()) {
            setLastUsedSavePath(fi.path());
            return fileName;
        }
    }

    return QString();
}

QString FileUtil::saveDialogDirectory(bool directoryOnly)
{
    const auto saved = lastUsedSavePath();
    if (!saved.isEmpty())
        return saved;
    const auto opened = lastUsedOpenPath();
    if (!opened.isEmpty())
        return opened;
    return directoryOnly ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) : QDir::homePath();
}

QString FileUtil::getImageFileName(QWidget *parent, QString caption)
{
    // double extensions because of QTBUG-51712
    return FileUtil::getOpenFileName(parent, caption.isEmpty() ? tr("Choose a file") : caption,
                                     tr("Images (*.png *.xpm *.jpg *.jpeg *.webp *.PNG *.XPM *.JPG *.JPEG *.WEBP)"));
}

QString FileUtil::getInbandImageFileName(QWidget *parent)
{
    return getImageFileName(parent, QString("%1 (<50KB)").arg(tr("Choose a file")));
}

// see also image2type in xmpp_vcard.cpp
QString FileUtil::mimeToFileExt(const QString &mime)
{
    if (mime.isEmpty())
        return QString();
    static QMap<QString, QString> mimes;
    if (!mimes.size()) {
        mimes["image/png"]     = QLatin1String("png");
        mimes["image/x-mng"]   = QLatin1String("mng");
        mimes["image/gif"]     = QLatin1String("gif");
        mimes["image/bmp"]     = QLatin1String("bmp");
        mimes["image/x-xpm"]   = QLatin1String("xpm");
        mimes["image/svg+xml"] = QLatin1String("svg");
        mimes["image/jpeg"]    = QLatin1String("jpg");
        mimes["image/webp"]    = QLatin1String("webp");

        mimes["application/octet-stream"] = "bin";
        // add more when needed
    }
    return mimes.value(mime);
}

QString FileUtil::cleanFileName(const QString &s)
{
    // #ifdef Q_OS_WIN
    QString badchars = "\\/|?*:\"<>";
    QString str;
    str.reserve(s.size());
    for (int n = 0; n < s.length(); ++n) {
        auto c = s.at(n);
        if (badchars.indexOf(c) != -1)
            continue;
        str += c;
    }
    if (str.isEmpty())
        str = "unnamed";
    return str;
    // #else
    //     return s;
    // #endif
}

void FileUtil::openFolder(const QString &path)
{
#if defined(Q_OS_WIN)
    QProcess::startDetached("explorer.exe",
                            QStringList() << QLatin1String("/select,") << QDir::toNativeSeparators(path));
#elif defined(Q_OS_MACOS)
    QProcess::startDetached("/usr/bin/open", QStringList() << "-R" << path);
#else
    const QFileInfo fileInfo(path);
    const QString   folder = fileInfo.absolutePath();
#if defined(Q_OS_LINUX) && defined(USE_DBUS)
    // FileManager1 is implemented by common Linux file managers (e.g.
    // Nautilus, Dolphin, Thunar). ShowItems reveals the file rather than
    // merely opening its containing directory. Fall back if unsupported.
    const auto bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        auto message = QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.FileManager1"),
                                                      QStringLiteral("/org/freedesktop/FileManager1"),
                                                      QStringLiteral("org.freedesktop.FileManager1"),
                                                      QStringLiteral("ShowItems"));
        message << QStringList { QUrl::fromLocalFile(fileInfo.absoluteFilePath()).toString(QUrl::FullyEncoded) }
                << QString();
        auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message));
        QObject::connect(watcher, &QDBusPendingCallWatcher::finished, watcher, [watcher, folder] {
            QDBusPendingReply<> reply = *watcher;
            if (reply.isError())
                QProcess::startDetached(QStringLiteral("xdg-open"), QStringList { folder });
            watcher->deleteLater();
        });
        return;
    }
#endif
    QProcess::startDetached(QStringLiteral("xdg-open"), QStringList { folder });
#endif
    // printf("item open dest: [%s]\n", path.latin1());
}

void FileUtil::setModificationTime(const QString &filename, const QDateTime &mtime)
{
    qint64 secs = mtime.toSecsSinceEpoch();
#ifdef Q_OS_WIN
    _utimbuf t;
    t.actime  = secs;
    t.modtime = secs;
    _wutime(filename.toStdWString().c_str(), &t);
#else
    utimbuf t;
    t.actime  = secs;
    t.modtime = secs;
    utime(filename.toLocal8Bit().data(), &t);
#endif
}

QString FileUtil::readFileText(const QString &filename)
{
    QFile f(filename);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return "";
    }
    QString     text;
    QTextStream in(&f);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    in.setEncoding(QStringConverter::Utf8);
#else
    in.setCodec("UTF-8");
#endif
    while (!in.atEnd()) {
        text += in.readLine() + '\n';
    }
    f.close();
    return text;
}

QStringList FileUtil::readFileLines(const QString &filename)
{
    QStringList lines;
    QFile       f(filename);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return lines;
    }
    QString     text;
    QTextStream in(&f);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    in.setEncoding(QStringConverter::Utf8);
#else
    in.setCodec("UTF-8");
#endif
    while (!in.atEnd()) {
        lines << in.readLine();
    }
    f.close();
    return lines;
}
