/*
 * filesharingitem.h - shared file
 * Copyright (C) 2019  Sergey Ilinykh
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

#include "filesharingitem.h"
#include "filesharingtemp.h"
#include "aesgcmurl.h"
#include "applicationinfo.h"
#include <QUuid>
#include "filecache.h"
#include "filedownload.h"
#include "filereader.h"
#include "filesharingchunksource.h"
#include "filesharingfilejob.h"
#include "filesharingmanager.h"
#include "filesharingpublication.h"
#include "filesourceselector.h"
#include "fileutil.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_reference.h"
#include "iris/xmpp_thumbs.h"
#include "mediachunkcache.h"
#include "mediadownloadpolicy.h"
#include "networkaccessmanager.h"
#include "psiaccount.h"
#include "psicon.h"
#include "userlist.h"

#include <QBuffer>
#include <QDir>
#include <QFileIconProvider>
#include <QImageReader>
#include <QMimeDatabase>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QTemporaryFile>
#include <QUrl>

#include <algorithm>
#include <utility>

#define TEMP_TTL (7 * 24 * 3600)
#define FILE_TTL (365 * 24 * 3600)

using namespace XMPP;

// ======================================================================
// FileSharingItem
// ======================================================================
FileSharingItem::FileSharingItem(FileCacheItem *cache, PsiAccount *acc, FileSharingManager *manager) :
    QObject(manager), _acc(acc), _manager(manager)
{
    initFromCache(cache);
}

FileSharingItem::FileSharingItem(const MediaSharing &ms, const Jid &from, PsiAccount *acc,
                                 FileSharingManager *manager) :
    QObject(manager), _acc(acc), _manager(manager), _fileType(FileType::RemoteFile)
{
    _sums = ms.file.computedHashes();
    _receivedMetadata = ms.file;
    _uris = ms.sources;
    if (!initFromCache()) {
        _fileName = ms.file.name();
        _mimeType = ms.file.mediaType();
    } else if ((_mimeType.isEmpty() || _mimeType == QLatin1String("application/octet-stream"))
               && !ms.file.mediaType().isEmpty()) {
        _mimeType = ms.file.mediaType();
    }

    _mimeType = FileSharingFileJob::mediaTypeForName(_mimeType, ms.file.name());
    _fileSize = ms.file.size();
    _modifyTime  = ms.file.date();
    _description = ms.file.description();
    if (from.isValid() && !from.isEmpty())
        _jids << from;

    QByteArray ampl = ms.file.amplitudes();
    if (ampl.size()) {
        _metaData.insert(QLatin1String("amplitudes"), ampl);
    }
}

// OOB supplies only an HTTP URL: this SHA-256 is an address-routing key,
 // never a content digest. It must not enter checksum verification or the
 // verified content cache. Only the actual downloaded bytes can create one.
FileSharingItem::FileSharingItem(const QUrl &url, const XMPP::Hash &identity, PsiAccount *acc,
                                 FileSharingManager *manager, const QString &description) :
    QObject(manager), _urlOnly(true), _acc(acc), _manager(manager), _fileType(FileType::RemoteFile)
{
    _sums.append(identity);
    // Keep the fragment for opening the URL; HTTP requests never send it.
    _uris.append(url.toString(QUrl::FullyEncoded));
    _fileName = QFileInfo(url.path()).fileName();
    if (_fileName.isEmpty())
        _fileName = QStringLiteral("download");
    _displayName = _fileName;
    _description = description;
    _mimeType = QMimeDatabase().mimeTypeForFile(_fileName, QMimeDatabase::MatchExtension).name();
    // The URL identity never enters FileCache as a claimed checksum. Resolve
    // its separate persistent catalog mapping only if the verified payload
    // still exists in the content-addressed cache.
    if (_acc && _manager) {
        const auto verified = _manager->contentForUrl(_acc->id(), identity);
        QString cachedPath;
        if (verified && _manager->cacheItem(*verified, false, &cachedPath)) {
            _sums.append(*verified);
            _fileName = cachedPath;
            const auto detected = FileSharingFileJob::mediaTypeForName(
                QMimeDatabase().mimeTypeForFile(cachedPath, QMimeDatabase::MatchContent).name(), displayName());
            if (!detected.isEmpty() && detected != QLatin1String("application/octet-stream"))
                _mimeType = detected;
            _fileSize = quint64(QFileInfo(cachedPath).size());
            _fileType = FileType::LocalFile;
        } else if (verified) {
            _manager->forgetUrlContent(_acc->id(), identity); // the cached file expired
        }
    }
}

bool FileSharingItem::initPublication(const HashSums &hashes)
{
    // Only reuse a cached payload by its strong digest. Keep both calculated
    // hashes even if the cache has fewer aliases than the new announcement.
    _sums = { hashes.first() };
    const bool cached = initFromCache();
    _sums = hashes;
    return cached;
}

static QString writeTemporaryShare(const QString &pattern, const QByteArray &data)
{
    const auto directory = ApplicationInfo::fileSharingTempDir();
    if (!FileSharingTemp::hasSpace(directory, quint64(data.size())))
        return {};
    QTemporaryFile file(QDir(directory).filePath(pattern));
    if (!file.open() || file.write(data) != data.size() || !file.flush()) {
        qWarning("Cannot stage shared file: %s", qPrintable(file.errorString()));
        return {};
    }
    const auto path = file.fileName();
    file.close();
    file.setAutoRemove(false);
    return path;
}

FileSharingItem::FileSharingItem(const QImage &image, PsiAccount *acc, FileSharingManager *manager) :
    QObject(manager), _acc(acc), _manager(manager), _fileType(FileType::TempFile)
{
    QByteArray ba;
    QBuffer    buffer(&ba);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG", 0);
    const bool cached = initPublication({ Hash::from(Hash::Sha256, ba), Hash::from(Hash::Sha1, ba) });
    _mimeType = QStringLiteral("image/png");
    if (!cached) {
        _fileSize = quint64(ba.size());
        _fileName = writeTemporaryShare(QStringLiteral("psishare-XXXXXX.png"), ba);
    }
}

FileSharingItem::FileSharingItem(const QString &fileName, PsiAccount *acc, FileSharingManager *manager) :
    QObject(manager), _acc(acc), _manager(manager), _fileType(FileType::ExternalFile), _fileName(fileName),
    _displayName(QFileInfo(fileName).fileName())
{
    // The dialog only needs metadata. Read the payload once the user confirms.
    const QFileInfo info(fileName);
    _fileSize   = quint64(info.size());
    _modifyTime = info.lastModified().toUTC();
    _mimeType   = FileSharingFileJob::mediaTypeForName(QMimeDatabase().mimeTypeForFile(info).name(), fileName);
}

FileSharingItem::FileSharingItem(const QString &mime, const QByteArray &data, const QVariantMap &metaData,
                                 PsiAccount *acc, FileSharingManager *manager) :
    QObject(manager), _acc(acc), _manager(manager), _fileType(FileType::TempFile),
    _modifyTime(QDateTime::currentDateTimeUtc()), _metaData(metaData)
{
    const bool cached = initPublication({ Hash::from(Hash::Sha256, data), Hash::from(Hash::Sha1, data) });
    if (!mime.isEmpty() && mime != QLatin1String("application/octet-stream"))
        _mimeType = mime;
    else if (_mimeType.isEmpty() || _mimeType == QLatin1String("application/octet-stream"))
        _mimeType = QMimeDatabase().mimeTypeForData(data).name();
    if (!cached) {
        _fileSize = quint64(data.size());

        QMimeDatabase  db;
        QString        fileExt = db.mimeTypeForData(data).suffixes().value(0);
        const auto suffix = fileExt.isEmpty() ? QString() : QLatin1Char('.') + fileExt;
        _fileName = writeTemporaryShare(QStringLiteral("psi-XXXXXX") + suffix, data);
    }
}

FileSharingItem::~FileSharingItem()
{
    if (_fileType == FileType::TempFile && !_fileName.isEmpty()) {
        QFile f(_fileName);
        if (f.exists())
            f.remove();
    }
}

bool FileSharingItem::initFromCache(FileCacheItem *cache)
{
    if (!cache && _sums.size())
        cache = this->cache(true);

    if (!cache)
        return false;

    auto md      = cache->metadata();
    _mimeType    = md.value(QString::fromLatin1("type")).toString();
    if (_displayName.isEmpty())
        _displayName = md.value(QStringLiteral("name")).toString();
    if (!cache->isExternal()) {
        _fileType = FileType::LocalFile;
    } else {
        _fileType = FileType::ExternalFile;
    }
    _fileName = cache->filePath();
    _mimeType = FileSharingFileJob::mediaTypeForName(_mimeType, displayName());
    _fileSize = cache->size();

    _sums = cache->sums();

    return true;
}

Reference FileSharingItem::toReference() const
{
    // The URL identity is not an XEP-0300 checksum; don't advertise it
    // as a verified SIMS file hash when forwarding/sending files.
    if (_urlOnly || _uris.isEmpty())
        return {};
    return fileSharingReference(fileMetadata(), _uris);
}

Jingle::FileTransfer::File FileSharingItem::fileInfo(bool publishThumbnail) const
{
    Jingle::FileTransfer::File jfile;
    QFileInfo fi(localFilePath());
    jfile.setDate(fi.lastModified().toUTC());
    for (int i = _urlOnly ? 1 : 0; i < _sums.size(); ++i)
        if (_sums.at(i).isValid())
            jfile.addHash(_sums.at(i));
    jfile.setName(displayName());
    if (_fileSize)
        jfile.setSize(*_fileSize);
    else if (fi.exists())
        jfile.setSize(quint64(fi.size()));
    jfile.setMediaType(_mimeType);
    jfile.setDescription(_description);
    const auto amplitudes = _metaData.value(QLatin1String("amplitudes")).toByteArray();
    if (!amplitudes.isEmpty())
        jfile.setAmplitudes(amplitudes);

    // BoB publishes bytes outside of the encrypted message.
    if (!publishThumbnail || !_acc || !_acc->client())
        return jfile;

    QByteArray pixData;
    QString imageMime;
    QSize thumbSize(64, 64);
    if (_mimeType.startsWith(QLatin1String("video/"))) {
        // An OS file icon is not a video thumbnail. The outgoing poster is
        // generated asynchronously before publishing, or omitted on failure.
        if (!_videoThumbnailJpeg.isEmpty()) {
            const QImage poster = QImage::fromData(_videoThumbnailJpeg, "JPEG");
            if (!poster.isNull()) {
                pixData = _videoThumbnailJpeg;
                imageMime = QStringLiteral("image/jpeg");
                thumbSize = poster.size();
            }
        }
    } else {
        const auto thumbPix = thumbnail(thumbSize).pixmap(thumbSize);
        if (!thumbPix.isNull()) {
            QBuffer buffer(&pixData);
            if (buffer.open(QIODevice::WriteOnly) && thumbPix.save(&buffer, "PNG"))
                imageMime = QStringLiteral("image/png");
        }
    }
    if (!pixData.isEmpty() && !imageMime.isEmpty()) {
        auto bob = _acc->client()->bobManager()->append(
            pixData, imageMime,
            _fileType == FileType::TempFile ? TEMP_TTL : FILE_TTL);
        Thumbnail thumb(QByteArray(), imageMime, quint32(thumbSize.width()), quint32(thumbSize.height()));
        thumb.uri = QLatin1String("cid:") + bob.cid();
        jfile.setThumbnail(thumb);
    }

    return jfile;
}

void FileSharingItem::setVideoThumbnailJpeg(QByteArray jpeg)
{
    // Never accidentally advertise an oversized or malformed payload.
    if (!_mimeType.startsWith(QLatin1String("video/")) || jpeg.size() > 50 * 1024
        || (!jpeg.isEmpty() && QImage::fromData(jpeg, "JPEG").isNull()))
        return;
    _videoThumbnailJpeg = std::move(jpeg);
}

QIcon FileSharingItem::thumbnail(const QSize &size) const
{
    const auto *cached = cache();
    if (_fileType == FileType::RemoteFile && !cached)
        return QIcon();

    QImage image;
    const QString path = cached ? cached->filePath() : _fileName;
    if (_mimeType.startsWith(QLatin1String("video/")) && !_videoThumbnailJpeg.isEmpty())
        image.loadFromData(_videoThumbnailJpeg, "JPEG");
    else if (_mimeType.startsWith(QLatin1String("image")))
        image.load(path);
    if (!image.isNull()) {
        auto   img = image.scaled(size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QImage back(64, 64, QImage::Format_ARGB32_Premultiplied);
        back.fill(Qt::transparent);
        QPainter painter(&back);
        auto     imgRect = img.rect();
        imgRect.moveCenter(back.rect().center());
        painter.drawImage(imgRect, img);
        return QIcon(QPixmap::fromImage(std::move(back)));
    }
    return QFileIconProvider().icon(QFileInfo(path));
}

QImage FileSharingItem::preview(const QSize &maxSize) const
{
    QImage image;
    // A file may enter the verified cache after this item was constructed
    // (notably when the media viewer downloads it). Its original _fileName
    // still names the remote announcement, not the downloaded payload.
    const auto *cached = cache();
    if (image.load(cached ? cached->filePath() : _fileName)) {
        auto s = image.size().boundedTo(maxSize);
        return image.scaled(s, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return image;
}

QString FileSharingItem::displayName() const
{
    if (!_displayName.isEmpty())
        return _displayName;
    if (!_receivedMetadata.name().isEmpty())
        return QFileInfo(_receivedMetadata.name()).fileName();
    if (_fileName.isEmpty()) {
        auto ext = FileUtil::mimeToFileExt(_mimeType);
        return QString("psi-%1.%2").arg(QString::fromLatin1(_sums[0].toHex()), ext).replace("/", "");
    }
    return QFileInfo(_fileName).fileName();
}

QString FileSharingItem::fileName() const
{
    const auto local = localFilePath();
    return local.isEmpty() ? _fileName : local;
}

QString FileSharingItem::localFilePath() const
{
    QString path;
    if (_manager->cacheItem(_sums, false, &path))
        return path;
    return _fileType == FileType::RemoteFile ? FileSharingChunkSource::localFile(this) : _fileName;
}

void FileSharingItem::mergeSources(const MediaSharing &media, const Jid &peer)
{
    if (_fileSize && media.file.size() && _fileSize != media.file.size())
        return;
    const auto hashes = media.file.computedHashes();
    for (const auto &known : _sums)
        for (const auto &claim : hashes)
            if (known.type() == claim.type() && known.data() != claim.data())
                return;
    // File::merge may add hashes before reporting a conflict. Keep rejected
    // announcements from changing a resource that other readers already use.
    auto metadata = _receivedMetadata;
    if (metadata.isValid()) {
        if (!metadata.merge(media.file))
            return;
    } else
        metadata = media.file;
    _receivedMetadata = std::move(metadata);
    _uris = media.sources + _uris;
    _uris.removeDuplicates();
    for (const auto &hash : hashes)
        if (!_sums.contains(hash))
            _sums.append(hash);
    if (!peer.isEmpty() && !_jids.contains(peer))
        _jids.append(peer);
    if (!media.file.amplitudes().isEmpty())
        _metaData.insert(QStringLiteral("amplitudes"), media.file.amplitudes());
    if (_rangeConfigured)
        FileSharingChunkSource::configure(this);
}

FileCacheItem *FileSharingItem::cache(bool reborn) const
{
    for (int i = _urlOnly ? 1 : 0; i < _sums.size(); ++i) {
        auto c = _manager->cacheItem(_sums.at(i), reborn);
        if (c)
            return c;
    }
    return nullptr;
}

bool FileSharingItem::savePublishedFile()
{
    QVariantMap meta = _metaData;
    meta["type"]     = _mimeType;
    meta["name"]     = displayName();
    if (auto existing = cache()) {
        auto metadata = existing->metadata();
        for (auto it = meta.cbegin(); it != meta.cend(); ++it)
            metadata.insert(it.key(), it.value());
        existing->setMetadata(metadata);
        return true;
    }
    if (_fileType == FileType::TempFile) {
        auto stored = _manager->moveToCache(_sums, QFileInfo(_fileName), meta, TEMP_TTL);
        if (!stored)
            return false;
        _fileType = FileType::LocalFile;
        _displayName = meta.value("name").toString();
        _fileName    = stored->filePath();
        return true;
    }
    const auto path = localFilePath();
    if (!QFileInfo(path).isReadable())
        return false;
    const auto detected = FileSharingFileJob::mediaTypeForName(
        QMimeDatabase().mimeTypeForFile(path, QMimeDatabase::MatchContent).name(), displayName());
    if (!detected.isEmpty() && detected != QLatin1String("application/octet-stream")) {
        _mimeType = detected;
        meta.insert("type", detected);
    }
    return _manager->trackExternal(_sums, QFileInfo(path), meta, FILE_TTL) != nullptr;
}

void FileSharingItem::publish(const XMPP::Jid &myJid, PublicationMode mode, QObject *receiver,
                              PublicationCompletion finished, std::function<void(size_t)> progress,
                              const XMPP::Jid &omemoRecipient, bool omemoRoom)
{
    if (!receiver || !finished)
        return;
    const bool legacySourcesAllowed = mode == PublicationMode::Plain;
    if (!_acc || !_acc->client() || localFilePath().isEmpty() || _urlOnly) {
        finished({}, tr("The file is unavailable for sharing"));
        return;
    }
    if (_fileType == FileType::ExternalFile && _sums.isEmpty()) {
        const QFileInfo source(_fileName);
        if (!source.isFile() || quint64(source.size()) != _fileSize || source.lastModified() != _modifyTime) {
            finished({}, tr("The file changed or is unavailable. Please select it again."));
            return;
        }
        const QPointer<FileSharingItem> self(this);
        FileSharingFileJob::hashPublication(source, receiver,
            [self, receiver, myJid, mode, finished = std::move(finished), progress = std::move(progress),
             omemoRecipient, omemoRoom](const HashSums &hashes) mutable {
                if (self)
                    emit self->hashingProgress(-1);
                if (!self || hashes.isEmpty()) {
                    finished({}, tr("Could not read the file or it changed during sharing."));
                    return;
                }
                const auto selectedType = self->_mimeType;
                self->initPublication(hashes);
                if (self->_mimeType.isEmpty() || self->_mimeType == QLatin1String("application/octet-stream"))
                    self->_mimeType = selectedType;
                emit self->publicationPrepared();
                self->publish(myJid, mode, receiver, std::move(finished), std::move(progress), omemoRecipient, omemoRoom);
            },
            [self](int percent) {
                if (self)
                    emit self->hashingProgress(percent);
            });
        _log.append(tr("Computing file checksums…"));
        emit logChanged();
        return;
    }
    if (legacySourcesAllowed && _legacyPublication) {
        finished({}, tr("The file is already being published"));
        return;
    }

    // A protected attempt must not reuse the plaintext catalog or publish a
    // plaintext BoB thumbnail. This is source selection, not another workflow.
    // Move clipboard images and recordings before the uploader opens its source.
    // On Windows an open reader can prevent even a cross-volume copy-and-delete.
    const bool prepareLocal = legacySourcesAllowed || omemoRoom || omemoRecipient.isValid()
        || _fileType == FileType::TempFile;
    const bool saved = prepareLocal && savePublishedFile();
    bool serveLocally = legacySourcesAllowed && saved;
    const auto knownSources = legacySourcesAllowed ? _uris + _manager->knownSources(_acc, _sums) : QStringList {};
    const auto file = legacySourcesAllowed ? fileMetadata() : fileInfo(false);
    if (!file.hasComputedHashes() || (!legacySourcesAllowed && !file.size())) {
        finished({}, tr("The file has no usable content metadata"));
        return;
    }
    if (serveLocally)
        serveLocally = _manager->serve(_acc, { file, {} }, localFilePath());
    if (serveLocally && _fileSize) {
        auto cache = _manager->mediaChunkCache();
        if (cache->isCompleteFile(localFilePath()))
            cache->configure(FileSharingChunkSource::identity(this), *_fileSize, {}, { { "published", true } });
    }

    QByteArray id;
    if (!legacySourcesAllowed && (omemoRoom || omemoRecipient.isValid()) && saved) {
        id = QUuid::createUuid().toRfc4122();
        serveLocally = _manager->serveOmemo(_acc, { file, {} }, localFilePath(), id,
                                             omemoRoom ? Jid(myJid.bare()) : omemoRecipient, omemoRoom);
    }

    // The client owns a running attempt so that closing the dialog cannot
    // destroy the QIODevice consumed by an encrypted upload.
    auto *publication = new FileSharingPublication(_acc->client(), file, localFilePath(), myJid, _acc->client(), mode);
    if (legacySourcesAllowed)
        _legacyPublication = publication;
    const QPointer<FileSharingItem> self(this);
    const QPointer<QObject> guard(receiver);
    connect(publication, &FileSharingPublication::progress, publication,
            [guard, progress = std::move(progress)](qint64 bytes) {
                if (guard && progress)
                    progress(size_t(qMax<qint64>(0, bytes)));
            });
    connect(publication, &FileSharingPublication::logMessage, this, [this](const QString &message) {
        _log.append(message);
        emit logChanged();
    });
    connect(publication, &FileSharingPublication::finished, publication,
            [self, publication, guard, file, serveLocally, legacySourcesAllowed, saved, finished = std::move(finished)]() {
                const auto reference = publication->reference();
                const auto error = publication->errorString();
                // Keep the original available to the local timeline, without registering
                // a plaintext publication or storing the encrypted URL in legacy sources.
                if (self && reference.isValid() && !saved && !self->savePublishedFile())
                    qWarning("File published, but its local copy could not be cached");
                if (self && legacySourcesAllowed) {
                    self->_uris = publication->sources();
                    self->_legacyPublication.clear();
                    if (self->_acc) {
                        if (self->_uris.isEmpty())
                            self->_manager->stopServing(self->_acc, self->_sums);
                        else
                            self->_manager->serve(self->_acc, { file, self->_uris },
                                                  serveLocally ? self->localFilePath() : QString());
                    }
                }
                publication->deleteLater();
                if (guard)
                    finished(reference, reference.isValid() || !error.isEmpty() ? error
                                                                                : tr("No usable file source"));
            });
    publication->start(knownSources, serveLocally ? _manager->servedFileLookup(_acc, id)
                                                 : FileSharingResponder::Lookup {}, id);
}

PsiAccount *FileSharingItem::account() const { return _acc; }

XMPP::Jingle::FileTransfer::File FileSharingItem::fileMetadata() const
{
    if (_receivedMetadata.isValid())
        return _receivedMetadata;
    return fileInfo();
}

FileShareDownloader *FileSharingItem::download(std::optional<FileShareDownloader::Range> range,
                                               const QString                            &preferredSource)
{
    XMPP::Jingle::FileTransfer::File file;
    file.setDate(_modifyTime);
    file.setMediaType(_mimeType);
    file.setName(_fileName);
    if (_fileSize)
        file.setSize(*_fileSize);
    if (!_urlOnly)
        for (auto const &h : std::as_const(_sums))
            file.addHash(h);

    auto sources = _uris;
    if (!_urlOnly && range && !range->start && !range->size && preferredSource.isEmpty()) {
        sources += _manager->knownSources(_acc, _sums);
        sources.removeDuplicates();
    }
    auto downloader = new FileShareDownloader(_acc, _urlOnly ? HashSums() : _sums, file, _jids, sources, this);
    if (!range)
        _downloadError = {};
    if (!preferredSource.isEmpty())
        downloader->preferSource(preferredSource);
    if (range) {
        downloader->setRequestRange(range);
        return downloader;
    }
    connect(downloader, &FileShareDownloader::cacheReady, this, [this, downloader]() {
        QString dlFileName = downloader->takeFile();
        downloader->disconnect(this);

        if (_modifyTime.isValid())
            FileUtil::setModificationTime(dlFileName, _modifyTime);

        auto thumbMetaType = _metaData.value(QString::fromLatin1("thumb-mt")).toString();
        auto thumbUri      = _metaData.value(QString::fromLatin1("thumb-uri")).toString();
        auto amplitudes    = _metaData.value(QString::fromLatin1("amplitudes")).toByteArray();

        QVariantMap vm;
        vm.insert(QString::fromLatin1("type"), _mimeType);
        vm.insert(QStringLiteral("name"), displayName());
        if (thumbUri.size()) { // then thumbMetaType is not empty too
            vm.insert(QString::fromLatin1("thumb-mt"), thumbMetaType);
            vm.insert(QString::fromLatin1("thumb-uri"), thumbUri);
        }
        if (amplitudes.size()) {
            vm.insert(QString::fromLatin1("amplitudes"), amplitudes);
        }

        // Cache insertion and item state changes are confined to this object's
        // thread, even when hashing multi-gigabyte URL-only downloads.
        const auto completeCache = [this, dlFileName, vm = std::move(vm)](const HashSums &actualHashes,
                                                                          MediaChunkError error) mutable {
            _downloadError           = std::move(error);
            const bool     automatic = std::exchange(_autoDownloading, false);
            FileCacheItem *cache     = nullptr;
            if (!actualHashes.isEmpty()) {
                const auto detected = FileSharingFileJob::mediaTypeForName(
                    QMimeDatabase().mimeTypeForFile(dlFileName, QMimeDatabase::MatchContent).name(), displayName());
                if (!detected.isEmpty() && detected != QLatin1String("application/octet-stream")) {
                    _mimeType = detected;
                    vm.insert("type", detected);
                }
            }
            if (!actualHashes.isEmpty())
                cache = _manager->moveToCache(actualHashes, QFileInfo(dlFileName), vm, FILE_TTL);
            _autoFailed |= automatic && !cache; // never retry unasked
            if (cache) {
                if (_urlOnly) {
                    for (const auto &hash : actualHashes)
                        if (!_sums.contains(hash))
                            _sums.append(hash);
                    _fileSize = cache->size();
                    _manager->rememberUrlContent(_acc->id(), _sums.first(), actualHashes.first());
                } else
                    for (const auto &hash : actualHashes)
                        if (!_sums.contains(hash))
                            _sums.append(hash);
                _fileType = FileType::LocalFile;
                _displayName = vm.value("name").toString();
                _fileName    = cache->filePath();
            }
            if (!cache && _downloadError.isEmpty())
                _downloadError = QStringLiteral("Cannot retain downloaded media");
            emit downloadFinished();
        };
        // Whole HTTP and authenticated AES downloads use the same checksum
        // policy as range storage, including all announced algorithms.
        FileSharingFileJob::verifyTemporaryFile(dlFileName, _urlOnly ? HashSums {} : _sums, this, completeCache);
    });

    connect(downloader, &FileShareDownloader::failed, this, [downloader, this]() {
        downloader->disconnect(this);
        _autoFailed |= std::exchange(_autoDownloading, false);
        _downloadError = { downloader->hasIntegrityError() ? MediaChunkError::IntegrityError : MediaChunkError::Failed,
                           downloader->errorString() };
        emit downloadFinished();
    });

    return downloader;
}

void FileSharingItem::checkRemote()
{
    if (!_urlOnly || _remoteCheck != RemoteCheck::NotStarted || !_acc || isCached())
        return;
    const QUrl url = simpleSource();
    if (!url.isValid())
        return;
    _remoteCheck = RemoteCheck::Running;
    const auto      encrypted = AesGcmUrl::parse(url);
    QNetworkRequest request(encrypted ? encrypted->transport : url.adjusted(QUrl::RemoveFragment));
    // As in Conversations: the size of the stored bytes, not of an encoding.
    request.setRawHeader("Accept-Encoding", "identity");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    auto *reply = _acc->psi()->networkAccessManager()->head(request);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, this, [this, reply, encrypted]() {
        _remoteCheck     = RemoteCheck::Done;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() == QNetworkReply::NoError && status >= 200 && status < 300) {
            bool       ok   = false;
            const auto size = reply->rawHeader("Content-Length").trimmed().toULongLong(&ok);
            if (ok && size && !_fileSize && (!encrypted || size >= 16))
                _fileSize = encrypted ? size - 16 : size;
            // The extension of the file name in the URL wins over the server's type.
            const QString type
                = QString::fromLatin1(reply->rawHeader("Content-Type")).section(QLatin1Char(';'), 0, 0).trimmed();
            if (!encrypted && !type.isEmpty() && QFileInfo(_displayName).suffix().isEmpty())
                _mimeType = type.toLower();
        }
        emit remoteChecked();
        if (_pendingAutoLimit)
            autoDownload(std::exchange(_pendingAutoLimit, 0));
    });
}

bool FileSharingItem::downloadsItself(quint64 limit) const
{
    if (!limit || _autoFailed)
        return false;
    if (_fileSize)
        return *_fileSize <= qMin(limit, MediaDownloadPolicy::TemporaryLimit);
    return _urlOnly && _remoteCheck != RemoteCheck::Done;
}

void FileSharingItem::autoDownload(quint64 limit)
{
    limit = qMin(limit, MediaDownloadPolicy::TemporaryLimit);
    if (!limit || _autoDownloading || _autoFailed || isCached())
        return;
    if (_urlOnly && !_fileSize) {
        if (_remoteCheck != RemoteCheck::Done) {
            _pendingAutoLimit = std::max(_pendingAutoLimit, limit);
            checkRemote();
        }
        return;
    }
    if (!_fileSize || *_fileSize > limit)
        return;
    const auto reservation = _manager->reserveDownload(this);
    if (!reservation)
        return;
    _autoDownloading = true;
    const QPointer<FileSharingItem> guard(this);
    const auto                      sources       = FileSourceSelector::prioritized(_uris);
    const bool                      encryptedOnly = !sources.isEmpty()
        && std::all_of(sources.cbegin(), sources.cend(),
                       [](const QString &uri) { return bool(AesGcmUrl::parse(QUrl(uri))); });
    if (!_urlOnly && !encryptedOnly) {
        if (auto controller = _manager->download(this)) {
            controller->downloadAll([guard, reservation](const QString &path, MediaChunkError error) {
                if (!guard)
                    return;
                guard->_autoDownloading = false;
                guard->_downloadError   = error;
                guard->_autoFailed |= !error.isEmpty() || path.isEmpty() || !guard->savePublishedFile();
                emit guard->downloadFinished();
            });
            return;
        }
    }
    _manager->open(
        this, this,
        [guard, reservation](FileReader *reader, MediaChunkError error) {
            if (reader) {
                reader->abort();
                reader->deleteLater();
            }
            if (!guard)
                return;
            guard->_autoDownloading = false;
            guard->_autoFailed |= !error.isEmpty();
        },
        limit);
}

// try take http or ftp source to be passed directly to media backend
QUrl FileSharingItem::simpleSource() const
{
    if (!_uris.size())
        return QUrl();

    auto sorted = FileSourceSelector::prioritized(_uris);
    if (sorted.isEmpty())
        return {};
    QString srcUrl = sorted.last();
    auto    t      = FileSourceSelector::type(srcUrl);
    if (t == FileSourceSelector::Type::HTTP || t == FileSourceSelector::Type::FTP) {
        return QUrl(srcUrl);
    }
    return QUrl();
}
