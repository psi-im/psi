/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include "mediachunktypes.h"
#include "mediadownloadpolicy.h"
#include <QObject>
#include <QPointer>
#include <QSaveFile>
#include <functional>
#include <optional>
#include <utility>

class ITEMediaState;
class FileDownload;

// A bounded, queued copy. Transport callbacks only schedule work: in particular
// finishing a read must never delete/abort the stream inside its read hook.
class FileSharingMediaSave : public QObject {
public:
    using Callback         = std::function<void(const QString &path, const QString &error)>;
    using ProgressCallback = std::function<void(qreal)>;
    // Takes ownership and opens asynchronously, so validation/failure handlers
    // can be connected before the first read.
    FileSharingMediaSave(QIODevice *input, std::optional<quint64> size, bool waitForValidation, const QString &path,
                         ITEMediaState *state, QObject *parent, Callback onFinished = {},
                         ProgressCallback onProgress = {});
    FileSharingMediaSave(FileDownload *download, const QString &path, ITEMediaState *state, QObject *parent,
                         Callback onFinished = {}, ProgressCallback onProgress = {});
    using OpenReady = std::function<void(QIODevice *, quint64, QString)>;
    using Open      = std::function<MediaChunkAbort(QObject *, OpenReady)>;
    FileSharingMediaSave(Open, const QString &path, ITEMediaState *, QObject *parent, Callback onFinished = {},
                         ProgressCallback onProgress = {});
    ~FileSharingMediaSave() override;
    // Check each block as it is written. An empty block finalizes the digest before commit.
    using Verify = std::function<bool(const QByteArray &)>;
    void setVerifier(Verify verify) { verify_ = std::move(verify); }
    void setReservation(MediaDownloadPolicy::DownloadBudget::Lease lease) { reservation_ = std::move(lease); }
    void setExpectedSize(quint64 size) { size_ = size; }
    void validated();
    void sourceClosed();
    void fail(const QString &error);
    void cancel();

private:
    void                    attachInput(QIODevice *input);
    void                    openInput();
    void                    releaseGoal();
    void                    reportProgress(qreal progress);
    void                    schedule();
    void                    pump();
    void                    finish(const QString &error = {});
    MediaDownloadPolicy::DownloadBudget::Lease reservation_;
    Verify                  verify_;
    Callback                onFinished_;
    Open                    open_;
    MediaChunkAbort         cancelOpen_;
    ProgressCallback        onProgress_;
    QSaveFile               output_;
    QPointer<QIODevice>     input_;
    QPointer<FileDownload>  download_;
    quint64                 goal_           = 0;
    bool                    downloadPinned_ = false;
    QPointer<ITEMediaState> state_;
    std::optional<quint64>  size_;
    QString                 failure_;
    quint64                 copied_       = 0;
    qreal                   lastProgress_ = 0;
    bool                    pending_ = false, stopped_ = false, accepted_ = false, closed_ = false;
};
