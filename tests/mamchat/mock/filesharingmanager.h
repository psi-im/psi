/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
// Only the storage/network boundary is substituted. PsiTextView's <share>
// parser, text objects and qite audio/video controllers are real.
#include "filesharingdownloader.h"
#include "qite.h"
#include <QHash>
#include <QImage>
#include <QList>
#include <QUrl>
#include <optional>
#include <functional>

class FileSharingItem : public QObject {
    Q_OBJECT
public:
    explicit FileSharingItem(const QString &mime, QObject *parent = nullptr) : QObject(parent), mime_(mime) { }
    QString                mimeType() const { return mime_; }
    QString                displayName() const { return QStringLiteral("test.7z"); }
    QString                fileName() const { return cachedPath_; }
    QString                localFilePath() const { return cachedPath_; }
    bool                   isCached() const { return cached_; }
    bool                   isUrlOnly() const { return urlOnly_; }
    QImage                 preview(const QSize &) const { return preview_; }
    std::optional<quint64> size_ = 100;
    std::optional<quint64> fileSize() const { return size_; }
    QUrl                   simpleSource() const { return source_; }
    QUrl                   source_ = QUrl(QStringLiteral("https://example.org/file"));
    FileShareDownloader   *download() { return new FileShareDownloader(this); }
    // The download policy is reduced to the answers the views ask for.
    void                   autoDownload(quint64 limit) { autoLimits_.append(limit); }
    bool                   downloadsItself(quint64 limit) const { return limit && downloadsItself_; }
    void                   checkRemote() { ++remoteChecks_; }
    bool                   isRemoteChecked() const { return remoteChecked_; }
    QImage                 preview_;
    QString                cachedPath_;
    bool                   cached_          = true;
    bool                   urlOnly_         = false;
    bool                   downloadsItself_ = false;
    bool                   remoteChecked_   = false;
    int                    remoteChecks_    = 0;
    QList<quint64>         autoLimits_;
signals:
    void downloadFinished();
    void remoteChecked();

private:
    QString mime_;
};
class FileSharingDeviceOpener : public ITEMediaOpener {
public:
    QHash<QString, FileSharingItem *>         items;
    QHash<QString, FileSharingDeviceOpener *> accounts;
    int                                       opens = 0, saves = 0;
    FileSharingDeviceOpener                  *forAccount(const QString &id) const
    {
        return id.isEmpty() ? const_cast<FileSharingDeviceOpener *>(this) : accounts.value(id);
    }
    FileSharingItem *sharedItem(const QString &id) { return items.value(id); }
    using SaveCallback = std::function<void(const QString &, const QString &)>;
    using ProgressCallback = std::function<void(qreal)>;
    SaveCallback saveAsFinished;
    ProgressCallback saveAsProgress;
    bool             saveAs(const QUrl &, QWidget *, const SaveCallback &finished = {}, const ProgressCallback &progress = {})
    {
        ++saves;
        saveAsProgress = progress;
        saveAsFinished = finished;
        return true;
    }
    QString          savePath;
    std::function<void()> requestDestination;
    bool             saveTo(const QUrl &, const QString &path, const SaveCallback & = {}, const ProgressCallback & = {},
                            const std::function<void()> &retry = {})
    {
        ++saves;
        savePath = path;
        requestDestination = retry;
        return true;
    }
    void             cancelSave(const QUrl &) { }
    QIODevice       *open(QUrl &) override
    {
        ++opens;
        return nullptr;
    }
    void     close(QIODevice *) override { }
    QVariant metadata(const QUrl &) override { return {}; }
};
