/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "filesharingfilejob.h"
#include "filesharingtemp.h"
#include "iris/xmpp_file-sharing.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QFutureWatcher>
#include <QObject>
#include <QTemporaryFile>
#include <QTemporaryDir>
#include <QTimer>
#include <QtConcurrentRun>

#include <QPointer>
#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>
#include <vector>

namespace FileSharingFileJob {
QList<XMPP::Hash> publicationHashes(QIODevice &source, const std::function<void(qint64)> &progress)
{
    if (!source.isReadable())
        return {};
    QCryptographicHash sha256(QCryptographicHash::Sha256);
    QCryptographicHash sha1(QCryptographicHash::Sha1);
    QByteArray chunk(256 * 1024, Qt::Uninitialized);
    qint64 processed = 0;
    while (!source.atEnd()) {
        const auto count = source.read(chunk.data(), chunk.size());
        if (count <= 0)
            return {};
        chunk.resize(int(count));
        sha256.addData(chunk);
        sha1.addData(chunk);
        processed += count;
        if (progress)
            progress(processed);
    }
    return { XMPP::Hash(XMPP::Hash::Sha256, sha256.result()), XMPP::Hash(XMPP::Hash::Sha1, sha1.result()) };
}


namespace {
    using Cancellation = std::shared_ptr<std::atomic<bool>>;
    class CancellableFile : public QFile {
    public:
        CancellableFile(const QString &path, Cancellation cancelled) : QFile(path), cancelled_(std::move(cancelled)) { }

    protected:
        qint64 readData(char *data, qint64 size) override
        {
            return cancelled_->load() ? -1 : QFile::readData(data, size);
        }

    private:
        Cancellation cancelled_;
    };
    template <class Result> QFutureWatcher<Result> *watch(QObject *receiver, const Cancellation &cancelled)
    {
        auto watcher = new QFutureWatcher<Result>(QCoreApplication::instance());
        QObject::connect(receiver, &QObject::destroyed, watcher, [cancelled] { cancelled->store(true); });
        // QCA must outlive authentication workers. Cancellation interrupts their
        // next bounded read; only application shutdown waits for them to stop.
        QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, watcher, [watcher, cancelled] {
            cancelled->store(true);
            watcher->waitForFinished();
        });
        return watcher;
    }
    struct TemporaryFile {
        explicit TemporaryFile(QString fileName) : path(std::move(fileName)) { }
        TemporaryFile(const TemporaryFile &)            = delete;
        TemporaryFile &operator=(const TemporaryFile &) = delete;
        QString        path;
        ~TemporaryFile() { QFile::remove(path); }
    };
}

QString mediaTypeForName(const QString &type, const QString &name)
{
    if (type.compare(QLatin1String("application/x-matroska"), Qt::CaseInsensitive) == 0) {
        if (name.endsWith(QLatin1String(".mkv"), Qt::CaseInsensitive))
            return QStringLiteral("video/x-matroska");
        if (name.endsWith(QLatin1String(".mka"), Qt::CaseInsensitive))
            return QStringLiteral("audio/x-matroska");
    }
    return type;
}

void hashPublication(const QFileInfo &source, QObject *receiver, std::function<void(QList<XMPP::Hash>)> complete,
                     std::function<void(int)> progress)
{
    using Result = QList<XMPP::Hash>;
    auto cancelled = std::make_shared<std::atomic<bool>>(false);
    auto watcher   = watch<Result>(receiver, cancelled);
    // Sample on the GUI thread. Fast jobs finish before the first tick.
    auto processed = std::make_shared<std::atomic<qint64>>(0);
    if (progress && source.size() > 0) {
        auto timer = new QTimer(watcher);
        QObject::connect(timer, &QTimer::timeout, receiver,
                         [processed, size = source.size(), progress = std::move(progress), last = -1]() mutable {
                             const int percent = qMin(99, int(100.0 * processed->load() / size));
                             if (percent != last) {
                                 last = percent;
                                 progress(percent);
                             }
                         });
        QObject::connect(watcher, &QFutureWatcher<Result>::finished, timer, &QTimer::stop);
        timer->start(150);
    }
    QObject::connect(watcher, &QFutureWatcher<Result>::finished, watcher, &QObject::deleteLater);
    QObject::connect(watcher, &QFutureWatcher<Result>::finished, receiver,
                     [watcher, complete = std::move(complete)] { complete(watcher->result()); });
    watcher->setFuture(QtConcurrent::run([path = source.filePath(), size = source.size(),
                                          modified = source.lastModified(), cancelled, processed]() -> Result {
        CancellableFile input(path, cancelled);
        if (cancelled->load() || !input.open(QIODevice::ReadOnly) || input.size() != size)
            return {};
        const auto hashes = publicationHashes(input, [processed](qint64 bytes) { processed->store(bytes); });
        const QFileInfo current(path);
        if (input.pos() != size || current.size() != size || current.lastModified() != modified)
            return {};
        return hashes;
    }));
}

// The caller owns a unique reserved directory and keeps it until publication
// finishes. Never reopen the original path after verification.
void prepareCopy(const QString &source, const std::shared_ptr<QTemporaryDir> &directory, quint64 size,
                 const QList<XMPP::Hash> &expected, QObject *receiver, std::function<void(QString)> complete)
{
    auto cancelled = std::make_shared<std::atomic<bool>>(false);
    auto watcher = watch<QString>(receiver, cancelled);
    QObject::connect(watcher, &QFutureWatcher<QString>::finished, watcher, &QObject::deleteLater);
    QObject::connect(watcher, &QFutureWatcher<QString>::finished, receiver,
                     [watcher, directory, complete = std::move(complete)] { complete(watcher->result()); });
    watcher->setFuture(QtConcurrent::run([directory, source, size, expected, cancelled]() -> QString {
        if (!directory || !directory->isValid()
            || !QFileInfo(source).isFile() || !std::any_of(expected.cbegin(), expected.cend(), [](const auto &hash) {
                   return hash.type() == XMPP::Hash::Sha256 && hash.data().size() == 32;
               }))
            return {};
        CancellableFile input(source, cancelled);
        QFile copy(directory->filePath(QStringLiteral("payload")));
        // A sequential download already lives in the private output directory.
        // Verify that file in place instead of allocating a second full copy.
        const bool staged = source == copy.fileName();
        if (!input.open(QIODevice::ReadOnly) || quint64(input.size()) != size
            || (staged && QFileInfo(source).isSymLink())
            || (!staged && (!FileSharingTemp::hasSpace(directory->path(), size)
                             || !copy.open(QIODevice::WriteOnly | QIODevice::NewOnly))))
            return {};
        StreamVerifier verifier;
        verifier.add(expected);
        while (quint64(input.pos()) < size) {
            const auto bytes = input.read(qMin<quint64>(size - quint64(input.pos()), 256 * 1024));
            if (cancelled->load() || bytes.isEmpty() || !verifier.update(bytes)
                || (!staged && copy.write(bytes) != bytes.size()))
                return {};
        }
        if (!input.atEnd() || (!staged && !copy.flush()) || verifier.finish().isEmpty() || cancelled->load())
            return {};
        return copy.fileName();
    }));
}

void sha256TemporaryFile(const QString &path, QObject *receiver, Completion complete)
{
    Q_ASSERT(receiver);
    // The callback and the worker share the cleanup token: deleting the
    // receiver while a multi-gigabyte hash is running cannot delete the file
    // underneath that worker. Once the callback moves it to FileCache,
    // removing the original temporary path is harmless.
    auto  temporary = std::make_shared<TemporaryFile>(path);
    auto *watcher   = new QFutureWatcher<XMPP::Hash>(receiver);
    QObject::connect(watcher, &QFutureWatcher<XMPP::Hash>::finished, receiver,
                     [watcher, temporary, complete = std::move(complete)] {
                         const XMPP::Hash hash = watcher->result();
                         watcher->deleteLater();
                         complete(hash);
                     });
    watcher->setFuture(QtConcurrent::run([temporary] {
        // Use the same QIODevice streaming primitive as MediaChunkStore's
        // worker. Qt's hasher has no QCA lifetime dependency during shutdown,
        // and addData(QIODevice*) does not buffer the whole payload in RAM.
        QFile              file(temporary->path);
        QCryptographicHash digest(QCryptographicHash::Sha256);
        if (!file.open(QIODevice::ReadOnly) || !digest.addData(&file) || file.error() != QFile::NoError)
            return XMPP::Hash();
        return XMPP::Hash(XMPP::Hash::Sha256, digest.result());
    }));
}
void decryptTemporaryFile(const QString &path, const QByteArray &key, const QByteArray &iv, QObject *receiver,
                          std::function<void(const QString &, MediaChunkError)> complete)
{
    struct Result {
        std::shared_ptr<TemporaryFile> plaintext;
        MediaChunkError                error;
    };
    auto                    ciphertext = std::make_shared<TemporaryFile>(path);
    auto                    cancelled  = std::make_shared<std::atomic<bool>>(false);
    auto                    watcher    = watch<Result>(receiver, cancelled);
    const QPointer<QObject> guard(receiver);
    QObject::connect(watcher, &QFutureWatcher<Result>::finished, watcher,
                     [watcher, guard, complete = std::move(complete)] {
                         const auto result = watcher->result();
                         watcher->deleteLater();
                         if (guard)
                             complete(result.plaintext ? result.plaintext->path : QString(), result.error);
                     });
    watcher->setFuture(QtConcurrent::run([ciphertext, key, iv, cancelled] {
        CancellableFile input(ciphertext->path, cancelled);
        QTemporaryFile  output(QFileInfo(ciphertext->path).dir().filePath(QStringLiteral("psi-media-plain-XXXXXX")));
        if (!FileSharingTemp::hasSpace(QFileInfo(ciphertext->path).absolutePath(), quint64(input.size())))
            return Result { {}, { MediaChunkError::StorageUnavailable, QObject::tr("Not enough free disk space") } };
        if (!input.open(QIODevice::ReadOnly) || !output.open())
            return Result { {}, { MediaChunkError::StorageUnavailable, QObject::tr("Cannot open encrypted media") } };
        if (!XMPP::StatelessFileSharing::decryptToDevice(XMPP::StatelessFileSharing::Cipher::Aes256Gcm, &input, &output,
                                                         key, iv))
            return Result { {},
                            { (input.error() != QFile::NoError || output.error() != QFile::NoError)
                                  ? MediaChunkError::StorageUnavailable
                                  : MediaChunkError::IntegrityError,
                              QObject::tr("Media authentication failed") } };
        if (!output.flush())
            return Result { {}, { MediaChunkError::StorageUnavailable, output.errorString() } };
        output.setAutoRemove(false);
        return Result { std::make_shared<TemporaryFile>(output.fileName()), {} };
    }));
}

StreamVerifier::StreamVerifier()
{
    hashes_.push_back(std::make_unique<XMPP::StreamHash>(XMPP::Hash::Sha256));
}

void StreamVerifier::add(const QList<XMPP::Hash> &expected)
{
    for (const auto &claim : expected) {
        if (claim.type() != XMPP::Hash::Sha256
            && std::none_of(expected_.cbegin(), expected_.cend(),
                         [&claim](const XMPP::Hash &other) { return other.type() == claim.type(); }))
            hashes_.push_back(std::make_unique<XMPP::StreamHash>(claim.type()));
        if (!expected_.contains(claim))
            expected_.append(claim);
    }
}

bool StreamVerifier::update(const QByteArray &block)
{
    for (const auto &hash : hashes_)
        if (!hash->addData(block))
            return false;
    return true;
}

QList<XMPP::Hash> StreamVerifier::finish()
{
    QList<XMPP::Hash> result;
    for (const auto &hash : hashes_) {
        const auto value = hash->final();
        if (!value.isValid() || value.data().isEmpty())
            return {};
        result.append(value);
    }
    for (const auto &claim : expected_)
        if (!result.contains(claim))
            return {};
    return result;
}

void verifyTemporaryFile(const QString &path, const QList<XMPP::Hash> &expected, QObject *receiver,
                         std::function<void(QList<XMPP::Hash>, MediaChunkError)> complete)
{
    struct Result {
        QList<XMPP::Hash> hashes;
        MediaChunkError   error;
    };
    auto                    temporary = std::make_shared<TemporaryFile>(path);
    auto                    cancelled = std::make_shared<std::atomic<bool>>(false);
    auto                    watcher   = watch<Result>(receiver, cancelled);
    const QPointer<QObject> guard(receiver);
    QObject::connect(watcher, &QFutureWatcher<Result>::finished, watcher,
                     [watcher, guard, temporary, complete = std::move(complete)] {
                         const auto result = watcher->result();
                         watcher->deleteLater();
                         if (guard)
                             complete(result.hashes, result.error);
                     });
    watcher->setFuture(QtConcurrent::run([temporary, expected, cancelled] {
        CancellableFile input(temporary->path, cancelled);
        if (!input.open(QIODevice::ReadOnly))
            return Result { {}, input.errorString() };
        StreamVerifier verifier;
        verifier.add(expected);
        while (!input.atEnd()) {
            const auto bytes = input.read(64 * 1024);
            if (bytes.isEmpty())
                return Result { {}, input.errorString() };
            if (!verifier.update(bytes))
                return Result { {}, { MediaChunkError::IntegrityError, QObject::tr("Cannot verify media checksum") } };
        }
        Result result { verifier.finish(), {} };
        if (result.hashes.isEmpty())
            return Result { {}, { MediaChunkError::IntegrityError, QObject::tr("Media checksum mismatch") } };
        return result;
    }));
}
} // namespace FileSharingFileJob
