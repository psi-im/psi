#include "filesharingchunksource.h"
#include "fileidentity.h"
#include "filedownload.h"
#include "mediadownloadpolicy.h"
#include "filesharingdownloader.h"
#include "filesharingitem.h"
#include "filesharingmanager.h"
#include "filesourceselector.h"
#include "mediachunkcache.h"
#include "mediachunktransfer.h"
#include "psiaccount.h"
#include "psicon.h"
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

// Whole Jingle downloads and HTTP servers without ranges share one stream. Its bytes
// still enter the same result file, with the same metadata and hash validation.
class FileSharingChunkSource::SequentialDownload : public QObject {
    struct Waiter {
        quint64              offset, length;
        MediaChunkCompletion done;
    };

public:
    SequentialDownload(FileSharingItem *item, const QString &source, QObject *owner) :
        QObject(owner), item_(item), cache_(FileSharingChunkSource::configure(item)),
        identity_(FileSharingChunkSource::identity(item)), size_(*item->fileSize())
    {
        download_ = item->download(FileShareDownloader::Range { 0, 0 }, source);
        download_->setParent(this);
        stall_.setSingleShot(true);
        const bool jingle = FileSourceSelector::type(source) == FileSourceSelector::Type::Jingle;
        if (jingle) {
            download_->setJingleSessionPool(item->account()->psi()->fileSharingManager()->jingleMediaSessions(item->account()));
            connect(download_, &FileShareDownloader::activity, this, [this] {
                if (!stopped_ && !position_)
                    stall_.start();
            });
        }
        stall_.setInterval(jingle ? 120000 : 60000);
        connect(&stall_, &QTimer::timeout, this, [this] { finish(QStringLiteral("Shared file transfer stalled")); });
        connect(download_, &FileShareDownloader::readyRead, this, [this] { pump(); });
        connect(download_, &FileShareDownloader::metaDataChanged, this, [this] {
            const auto size  = download_->responseSize();
            const auto range = download_->responseRange();
            if ((size && *size != size_) || (range && (range->start || (range->size && range->size != size_)))) {
                finish(QStringLiteral("Unexpected sequential shared file response"));
                return;
            }
            pump();
        });
        connect(download_, &FileShareDownloader::fileMetadataReceived, this,
                [this](const XMPP::Jingle::FileTransfer::File &file) {
                    if (item_)
                        FileSharingChunkSource::addChecksums(item_, file);
                });
        connect(download_, &FileShareDownloader::transferCompleted, this, [this] {
            accepted_ = true;
            pump();
        });
        connect(download_, &FileShareDownloader::disconnected, this, [this] {
            if (!accepted_)
                finish(QStringLiteral("Shared file ended before validation"));
            else
                pump();
        });
        connect(download_, &FileShareDownloader::failed, this, [this] {
            if (download_->hasIntegrityError() && cache_) {
                cache_->invalidate(identity_, size_, 0, size_, download_->errorString());
                finish({ MediaChunkError::IntegrityError, download_->errorString() });
            } else
                finish(download_->errorString());
        });
        connect(cache_, &QObject::destroyed, this, [this] { finish(QStringLiteral("Shared file storage closed")); });
        connect(item->account(), &QObject::destroyed, this,
                [this] { finish(QStringLiteral("Shared file account removed")); });
        QTimer::singleShot(0, this, [this] {
            if (!stopped_) {
                stall_.start();
                download_->open();
            }
        });
    }
    bool stopped() const { return stopped_; }
    void stopFullDownload()
    {
        finish({ MediaChunkError::RangeUnsupported, QStringLiteral("Source requires downloading the whole file") });
    }
    ~SequentialDownload() override
    {
        download_->abort();
        const auto waiters = std::exchange(waiters_, {});
        for (const auto &waiter : waiters)
            waiter.done({}, { MediaChunkError::Cancelled, QStringLiteral("Shared file source removed") });
    }
    MediaChunkAbort add(quint64 offset, quint64 length, MediaChunkCompletion done)
    {
        const auto id = ++next_;
        waiters_.insert(id, { offset, length, std::move(done) });
        const QPointer<SequentialDownload> guard(this);
        return [guard, id] {
            if (!guard || guard->stopped_)
                return;
            auto waiter = guard->waiters_.take(id);
            if (waiter.done)
                waiter.done({}, { MediaChunkError::Cancelled, QStringLiteral("Shared file request cancelled") });
            if (guard && guard->waiters_.isEmpty())
                guard->finish({ MediaChunkError::Cancelled, QStringLiteral("Shared file download cancelled") });
        };
    }

private:
    void pump()
    {
        if (stopped_ || writing_)
            return;
        if (!cache_) {
            finish(QStringLiteral("Shared file storage closed"));
            return;
        }
        if (download_->bytesAvailable()) {
            if (position_ >= size_) {
                finish(QStringLiteral("Shared file exceeds advertised size"));
                return;
            }
            const auto count = std::min<quint64>(MediaChunkMaxSize,
                                                 std::min<quint64>(download_->bytesAvailable(), size_ - position_));
            // A final read can synchronously emit success/disconnected.
            writing_         = true;
            const auto bytes = download_->read(qint64(count));
            if (stopped_)
                return;
            if (bytes.isEmpty()) {
                finish(QStringLiteral("Cannot read sequential shared file"));
                return;
            }
            const QPointer<SequentialDownload> guard(this);
            cache_->storeBytes(identity_, size_, position_, bytes,
                               [guard, count = quint64(bytes.size())](QByteArray, MediaChunkError error) {
                                   if (!guard || guard->stopped_)
                                       return;
                                   guard->writing_ = false;
                                   if (!error.isEmpty()) {
                                       guard->finish(error);
                                       return;
                                   }
                                   guard->position_ += count;
                                   guard->stall_.start();
                                   guard->pump();
                               });
        } else if (accepted_) {
            if (position_ != size_)
                finish(QStringLiteral("Incomplete sequential shared file"));
            else
                finish({});
        }
    }
    void finish(MediaChunkError error)
    {
        if (stopped_)
            return;
        stopped_ = true;
        stall_.stop();
        download_->disconnect(this);
        download_->abort();
        const auto waiters  = std::exchange(waiters_, {});
        const auto cache    = cache_;
        const auto identity = identity_;
        const auto size     = size_;
        deleteLater();
        for (const auto &waiter : waiters) {
            if (error.isEmpty() && cache)
                cache->readStored(identity, size, waiter.offset, waiter.length, waiter.done);
            else
                waiter.done({},
                            error.isEmpty() ? MediaChunkError(QStringLiteral("Shared file storage closed")) : error);
        }
    }
    QPointer<FileSharingItem> item_;
    QPointer<MediaChunkCache> cache_;
    QString                   identity_;
    quint64                   size_, position_ = 0, next_ = 0;
    FileShareDownloader      *download_;
    QTimer                    stall_;
    QHash<quint64, Waiter>    waiters_;
    bool                      stopped_ = false, writing_ = false, accepted_ = false;
};
// Unknown-length and monolithic authenticated sources need one shared whole
// transfer before a seekable, verified reader can be opened. Consumers retain
// independent cancellation and size limits; bytes are never accumulated in RAM.
class FileSharingChunkSource::WholeDownload : public QObject {
    struct Waiter {
        QPointer<QObject>       receiver;
        quint64                 limit;
        PathDone                done;
        QMetaObject::Connection lifetime;
    };

public:
    WholeDownload(FileSharingItem *item, QObject *parent) : QObject(parent), item_(item)
    {
        QTimer::singleShot(0, this, [this] { start(); });
    }
    bool    stopped() const { return stopped_; }
    quint64 add(QObject *receiver, quint64 limit, PathDone done)
    {
        const auto id       = ++next_;
        auto       lifetime = connect(receiver, &QObject::destroyed, this, [this, id] { cancel(id, false); });
        waiters_.insert(id, { receiver, limit, std::move(done), lifetime });
        updateLimit();
        return id;
    }
    void cancel(quint64 id, bool notify = true)
    {
        if (!waiters_.contains(id))
            return;
        auto waiter = waiters_.take(id);
        disconnect(waiter.lifetime);
        const QPointer<WholeDownload> guard(this);
        if (notify && waiter.receiver)
            waiter.done({}, { MediaChunkError::Cancelled, QStringLiteral("Content open cancelled") });
        if (guard && waiters_.isEmpty())
            finish({ MediaChunkError::Cancelled, QStringLiteral("Content open cancelled") });
        else if (guard)
            updateLimit();
    }

private:
    void updateLimit()
    {
        if (!download_)
            return;
        quint64 maximum = 0;
        for (const auto &waiter : waiters_) {
            if (!waiter.limit) {
                download_->setMaximumSize(std::nullopt);
                return;
            }
            maximum = std::max(maximum, waiter.limit);
        }
        download_->setMaximumSize(maximum);
    }
    void start()
    {
        if (stopped_ || waiters_.isEmpty())
            return;
        if (!item_) {
            finish({ MediaChunkError::Unavailable, QStringLiteral("Media source disappeared") });
            return;
        }
        download_ = item_->download();
        if (!download_) {
            finish({ MediaChunkError::Unavailable, QStringLiteral("No media source") });
            return;
        }
        download_->setParent(this);
        updateLimit();
        connect(item_, &FileSharingItem::downloadFinished, this, [this] {
            const auto path = item_->localFilePath();
            finish(path.isEmpty() ? item_->downloadError() : MediaChunkError(), path);
        });
        connect(download_, &QIODevice::readyRead, this, [this] { schedule(); });
        connect(download_, &FileShareDownloader::transferCompleted, this, [this] {
            accepted_ = true;
            stall_.stop();
            schedule();
        });
        connect(download_, &FileShareDownloader::failed, this, [this] {
            finish({ download_->hasIntegrityError() ? MediaChunkError::IntegrityError : MediaChunkError::Failed,
                     download_->errorString() });
        });
        connect(download_, &FileShareDownloader::progress, this, [this](size_t, size_t) { stall_.start(); });
        connect(download_, &FileShareDownloader::activity, this, [this] {
            if (!processing_)
                stall_.start();
        });
        connect(download_, &FileShareDownloader::verificationStarted, this, [this] {
            processing_ = true;
            stall_.stop();
        });
        stall_.setSingleShot(true);
        stall_.setInterval(60000);
        connect(&stall_, &QTimer::timeout, this, [this] { finish(QStringLiteral("Media download stalled")); });
        stall_.start();
        if (!download_->open(QIODevice::ReadOnly))
            finish(download_->errorString());
    }
    void schedule()
    {
        if (pending_ || stopped_)
            return;
        pending_ = true;
        QTimer::singleShot(0, this, [this] {
            pending_ = false;
            if (stopped_ || !download_)
                return;
            int budget = 256 * 1024;
            while (budget > 0 && download_->bytesAvailable() > 0) {
                const auto data = download_->read(std::min(budget, 64 * 1024));
                if (stopped_)
                    return;
                if (data.isEmpty()) {
                    finish(download_->errorString());
                    return;
                }
                budget -= data.size();
                if (!accepted_ && !processing_)
                    stall_.start();
            }
            if (download_->bytesAvailable() > 0)
                schedule();
        });
    }
    void finish(MediaChunkError error, const QString &path = {})
    {
        if (stopped_)
            return;
        stopped_ = true;
        stall_.stop();
        if (item_)
            item_->disconnect(this);
        if (download_) {
            download_->disconnect(this);
            if (!error.isEmpty())
                download_->abort();
        }
        const auto waiters = std::exchange(waiters_, {});
        deleteLater();
        for (auto waiter : waiters) {
            disconnect(waiter.lifetime);
            if (!waiter.receiver)
                continue;
            if (error.isEmpty() && path.isEmpty())
                waiter.done({}, QStringLiteral("Downloaded media is unavailable"));
            else if (error.isEmpty() && waiter.limit && quint64(QFileInfo(path).size()) > waiter.limit)
                waiter.done({}, QStringLiteral("Media exceeds the requested size limit"));
            else
                waiter.done(path, error);
        }
    }
    QPointer<FileSharingItem>     item_;
    QPointer<FileShareDownloader> download_;
    QHash<quint64, Waiter>        waiters_;
    quint64                       next_    = 0;
    bool                          stopped_ = false, pending_ = false, accepted_ = false, processing_ = false;
    QTimer                        stall_;
};
MediaChunkAbort FileSharingChunkSource::openWhole(FileSharingItem *item, QObject *receiver, quint64 maximumBytes,
                                                  PathDone done)
{
    const auto local = item->localFilePath();
    if (!local.isEmpty()) {
        const auto cancelled = std::make_shared<bool>(false);
        QTimer::singleShot(0, receiver, [cancelled, done = std::move(done), local] {
            if (!*cancelled)
                done(local, {});
        });
        return [cancelled] { *cancelled = true; };
    }
    auto source = state(item);
    if (!source->whole_ || source->whole_->stopped())
        source->whole_ = new WholeDownload(item, source);
    const QPointer<WholeDownload> job(source->whole_);
    const auto                    id = job->add(receiver, maximumBytes, std::move(done));
    return [job, id] {
        if (job)
            job->cancel(id);
    };
}

FileSharingChunkSource::FileSharingChunkSource(FileSharingItem *item) : QObject(item) { }
FileSharingChunkSource::~FileSharingChunkSource() = default;

FileSharingChunkSource *FileSharingChunkSource::state(FileSharingItem *item)
{
    if (!item->_chunkSource)
        item->_chunkSource = new FileSharingChunkSource(item);
    return item->_chunkSource;
}

void FileSharingChunkSource::cancelFullDownloadFallback(FileSharingItem *item)
{
    if (!item || !item->_chunkSource)
        return;
    auto provider = item->_chunkSource;
    if (provider->sequential_ && !provider->sequential_->stopped())
        provider->sequential_->stopFullDownload();
}

MediaChunkAbort FileSharingChunkSource::sequential(FileSharingItem *item, const QString &source, quint64 offset,
                                                   quint64 length, MediaChunkCompletion done)
{
    auto provider = state(item);
    if (!provider->sequential_ || provider->sequential_->stopped())
        provider->sequential_ = new SequentialDownload(item, source, provider);
    return provider->sequential_->add(offset, length, std::move(done));
}

QString FileSharingChunkSource::identity(const FileSharingItem *item)
{
    if (!item || !item->account())
        return {};
    if (item->_rangeSource.isEmpty() && !item->isUrlOnly() && item->fileSize())
        item->_rangeSource = sourceFor(item->account(), item->fileMetadata());
    return item->_rangeSource.isEmpty() ? FileIdentity::source(item->account()->id(), item->sums().value(0).toString())
                                        : item->_rangeSource;
}
QString FileSharingChunkSource::sourceFor(PsiAccount *account, const XMPP::Jingle::FileTransfer::File &file)
{
    const auto sums = file.computedHashes();
    if (!account || !file.size() || sums.isEmpty())
        return {};
    QList<MediaFileChecksum> hashes;
    for (const auto &h : sums)
        hashes.append({ 0, *file.size(), h.stringType(), h.data() });
    const auto source = FileIdentity::source(account->id(), sums.first().toString());
    return account->psi()->fileSharingManager()->mediaChunkCache()->resolveSource(source, account->id(), *file.size(),
                                                                                  hashes);
}
void FileSharingChunkSource::addChecksums(const FileSharingItem *item, const XMPP::Jingle::FileTransfer::File &file)
{
    if (!item || !item->account() || !item->fileSize() || item->isUrlOnly())
        return;
    const auto               size = *item->fileSize();
    QList<MediaFileChecksum> hashes;
    for (const auto &h : item->sums())
        if (!h.data().isEmpty())
            hashes.append({ 0, size, h.stringType(), h.data() });
    for (const auto &h : file.computedHashes())
        hashes.append({ 0, size, h.stringType(), h.data() });
    const auto range = file.range();
    if (range.offset < size) {
        const auto length = range.length ? range.length : size - range.offset;
        for (const auto &h : range.hashes)
            if (!h.data().isEmpty())
                hashes.append({ range.offset, length, h.stringType(), h.data() });
    }
    auto       cache  = item->account()->psi()->fileSharingManager()->mediaChunkCache();
    const auto source = identity(item);
    // Keep the key's anchor hash when a later announcement uses another alias.
    // It must remain resolvable after the old generation is retired and recreated.
    const auto anchor = XMPP::Hash::from(source.mid(item->account()->id().size() + 1));
    if (anchor.isValid())
        hashes.append({ 0, size, anchor.stringType(), anchor.data() });
    item->_rangeConfigured = true;
    cache->configure(source, size, hashes, { { "account", item->account()->id() }, { "type", item->mimeType() } });
}
MediaChunkCache *FileSharingChunkSource::configure(const FileSharingItem *item)
{
    if (!item || !item->account() || !item->fileSize() || item->isUrlOnly())
        return nullptr;
    addChecksums(item, item->fileMetadata());
    return item->account()->psi()->fileSharingManager()->mediaChunkCache();
}
QString FileSharingChunkSource::localFile(const FileSharingItem *item)
{
    if (!item || !item->account() || !item->fileSize() || item->isUrlOnly())
        return {};
    auto cache
        = item->_rangeConfigured ? item->account()->psi()->fileSharingManager()->mediaChunkCache() : configure(item);
    return cache->localFile(identity(item), *item->fileSize());
}

MediaChunkAbort FileSharingChunkSource::fetch(FileSharingItem *item, quint64 offset, quint64 length,
                                              MediaChunkCompletion done, QObject *owner,
                                              std::function<bool()> allowWhole)
{
    if (!item || !item->account() || !item->fileSize() || item->isUrlOnly()) {
        QTimer::singleShot(0, owner, [done] { done({}, QStringLiteral("Media source unavailable")); });
        return {};
    }
    configure(item);
    auto provider = state(item);

    struct Request {
        bool                 cancelled = false, finished = false;
        QStringList          remaining;
        QString              unboundedSource; // Responded with full content instead of a range.
        MediaChunkAbort      active;
        MediaChunkCompletion done;
        std::function<void()> next;
    };

    auto request = std::make_shared<Request>();
    request->remaining = FileSourceSelector::prioritized(item->uris());
    std::reverse(request->remaining.begin(), request->remaining.end());
    request->remaining.removeDuplicates();
    request->done = std::move(done);

    const QPointer<FileSharingItem> resource(item);
    const QPointer<FileSharingChunkSource> providerGuard(provider);
    const QPointer<QObject> ownerGuard(owner);
    const std::weak_ptr<Request> weak(request);
    const auto finish = [weak](QByteArray bytes, MediaChunkError error) {
        auto current = weak.lock();
        if (!current || current->finished)
            return;
        current->finished = true;
        current->active = {};
        // Keep the callback intact if completion happens from inside next().
        // It captures only weak references and dies with this request.
        auto callback = std::exchange(current->done, {});
        if (callback)
            callback(std::move(bytes), std::move(error));
    };

    // The source list is bounded by the advertised URIs. A source which
    // ignores HTTP Range may be followed by a ranged Jingle source without
    // requiring a second user action. Never retry the same URI or suppress
    // integrity failures and other transport errors.
    request->next = [weak, resource, providerGuard, ownerGuard, offset, length, allowWhole, finish] {
        auto current = weak.lock();
        if (!current || current->cancelled || current->finished)
            return;
        if (!resource || !resource->account() || !providerGuard) {
            finish({}, { MediaChunkError::Unavailable, QStringLiteral("Media source removed") });
            return;
        }
        const QString source = providerGuard->selector_.acquireNext(current->remaining);
        if (source.isEmpty()) {
            // Preserve the asynchronous completion contract when no URI was
            // advertised; callers still need to register their cancellation
            // handle after fetch() returns.
            QTimer::singleShot(0, ownerGuard ? ownerGuard.data() : providerGuard.data(), [finish] {
                finish({}, { MediaChunkError::Unavailable, QStringLiteral("No media download source") });
            });
            return;
        }

        auto elapsed = std::make_shared<QElapsedTimer>();
        elapsed->start();
        const auto deliver = [current, providerGuard, resource, source, offset, length, elapsed, allowWhole,
                              finish](QByteArray bytes, MediaChunkError error) {
            if (providerGuard)
                providerGuard->selector_.release(source, quint64(bytes.size()), elapsed->elapsed(),
                                                  error.isEmpty() && !current->cancelled,
                                                  current->cancelled || error.code() == MediaChunkError::Cancelled);
            if (current->finished)
                return;
            current->active = {};
            if (current->cancelled) {
                finish({}, { MediaChunkError::Cancelled, QStringLiteral("Media chunk cancelled") });
                return;
            }
            if (error.code() == MediaChunkError::RangeUnsupported && current->unboundedSource.isEmpty())
                current->unboundedSource = source;
            // Try other advertised sources on network/protocol failure. If none
            // can serve ranges, a previously observed non-ranged source is a
            // candidate for bounded sequential transfer. Cancellation,
            // integrity errors, and storage failures must remain terminal.
            const auto code = error.code();
            const bool sourceFailure = code == MediaChunkError::RangeUnsupported
                || code == MediaChunkError::Failed || code == MediaChunkError::Unavailable;
            if (sourceFailure && resource && providerGuard) {
                if (!current->remaining.isEmpty()) {
                    // MediaChunkTransfer has already closed the previous
                    // QIODevice before invoking this completion callback.
                    current->next();
                    return;
                }
                if (!current->unboundedSource.isEmpty() && allowWhole && allowWhole()) {
                    current->active = FileSharingChunkSource::sequential(
                        resource, current->unboundedSource, offset, length,
                        [finish](QByteArray data, MediaChunkError fallbackError) {
                            finish(std::move(data), std::move(fallbackError));
                        });
                    return;
                }
            }
            finish(std::move(bytes), std::move(error));
        };

        if (AesGcmUrl::parse(QUrl(source)) && allowWhole && allowWhole()) {
            current->active = FileSharingChunkSource::openWhole(
                resource, ownerGuard ? ownerGuard.data() : providerGuard.data(), 0,
                [deliver, offset, length](QString path, MediaChunkError error) {
                    if (!error.isEmpty()) {
                        deliver({}, std::move(error));
                        return;
                    }
                    QFile file(path);
                    if (!file.open(QIODevice::ReadOnly) || !file.seek(qint64(offset))) {
                        deliver({}, QStringLiteral("Cannot read authenticated media"));
                        return;
                    }
                    const auto bytes = file.read(qint64(length));
                    deliver(bytes,
                            quint64(bytes.size()) == length
                                ? MediaChunkError()
                                : MediaChunkError(QStringLiteral("Incomplete authenticated media")));
                });
            return;
        }

        if (FileSourceSelector::type(source) == FileSourceSelector::Type::Jingle) {
            auto *manager = resource->account()->psi()->fileSharingManager();
            const auto *controller = manager->currentDownload(resource);
            // Subsequent cache tickets share the pending stream, including after
            // the first disk write. A resumed transfer only fetches its holes.
            const bool streaming = providerGuard->sequential_ && !providerGuard->sequential_->stopped();
            if (streaming || (controller && controller->hasFullDownloadGoal() && !offset
                              && MediaDownloadPolicy::preferWholeJingle(resource->mimeType(),
                                  manager->mediaChunkCache()->cachedRanges(identity(resource), *resource->fileSize()).isEmpty()))) {
                current->active = sequential(resource, source, offset, length, deliver);
                return;
            }
        }

        // A complete HTTP request needs no Range header. Some servers only accept ranges for resuming.
        const bool wholeHttp = !offset && length == resource->fileSize()
            && FileSourceSelector::type(source) == FileSourceSelector::Type::HTTP;
        auto download = resource->download(FileShareDownloader::Range { offset, wholeHttp ? 0 : length }, source);
        download->setJingleSessionPool(
            resource->account()->psi()->fileSharingManager()->jingleMediaSessions(resource->account()));
        const int negotiationIdleMs = FileSourceSelector::type(source) == FileSourceSelector::Type::Jingle
            ? 120000 : 60000;
        auto transfer = new MediaChunkTransfer(download, *resource->fileSize(), offset, length, deliver,
                                               [download] { download->abort(); }, ownerGuard.data(),
                                               negotiationIdleMs);
        const QPointer<MediaChunkTransfer> transferGuard(transfer);
        current->active = [transferGuard] {
            if (transferGuard)
                transferGuard->cancel();
        };
        auto checksumSpan = std::make_shared<QPair<quint64, quint64>>(offset, length);
        QObject::connect(download, &FileShareDownloader::fileMetadataReceived, resource,
                         [resource, checksumSpan](const XMPP::Jingle::FileTransfer::File &file) {
                             if (!resource || !resource->fileSize())
                                 return;
                             addChecksums(resource, file);
                             const auto range = file.range();
                             if (!range.hashes.isEmpty() && range.offset < *resource->fileSize())
                                 *checksumSpan = { range.offset,
                                                   range.length ? range.length : *resource->fileSize() - range.offset };
                             else if (!file.computedHashes().isEmpty())
                                 *checksumSpan = { 0, *resource->fileSize() };
                         });
        QObject::connect(resource, &QObject::destroyed, transfer,
                         [transfer] { transfer->failed(QStringLiteral("Media source removed")); });
        QObject::connect(resource->account(), &QObject::destroyed, transfer,
                         [transfer] { transfer->failed(QStringLiteral("Media account removed")); });
        QObject::connect(download, &FileShareDownloader::metaDataChanged, transfer, [transfer, download] {
            std::optional<MediaChunkTransfer::Range> range;
            if (const auto r = download->responseRange())
                range = MediaChunkTransfer::Range { r->start, r->size };
            transfer->metadata(download->responseSize(), range);
        });
        QObject::connect(download, &FileShareDownloader::activity, transfer, &MediaChunkTransfer::negotiationActivity);
        QObject::connect(download, &FileShareDownloader::transferCompleted, transfer, &MediaChunkTransfer::succeeded);
        QObject::connect(download, &FileShareDownloader::disconnected, transfer, &MediaChunkTransfer::disconnected);
        QObject::connect(download, &FileShareDownloader::failed, transfer,
                         [transfer, download, resource, checksumSpan] {
                             if (download->hasIntegrityError() && resource && resource->fileSize()) {
                                 if (auto cache = configure(resource))
                                     cache->invalidate(identity(resource), *resource->fileSize(), checksumSpan->first,
                                                       checksumSpan->second, download->errorString());
                                 transfer->integrityFailed(download->errorString());
                             } else
                                 transfer->failed(download->errorString());
                         });
        download->open();
    };
    request->next();

    return [request, finish] {
        if (request->cancelled || request->finished)
            return;
        request->cancelled = true;
        auto active = std::exchange(request->active, {});
        if (active)
            active();
        else
            finish({}, { MediaChunkError::Cancelled, QStringLiteral("Media chunk cancelled") });
    };
}
