/*
 * filesharingdownloader.cpp - file sharing downloader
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

#include "filesharingdownloader.h"
#include "filesharingtemp.h"
#include "aesgcmurl.h"
#include "applicationinfo.h"
#include "filesharingfilejob.h"
#include "filesharingjinglesession.h"
#include "filesharingmanager.h"
#include "filesourceselector.h"
#include "fileutil.h"
#include "httputil.h"
#include "iris/jingle-session.h"
#include "iris/jingle-pub.h"
#include "iris/jingle-transport.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_hash.h"
#include "iris/xmpp_jid.h"
#include "jidutil.h"
#include "networkaccessmanager.h"
#include "psiaccount.h"
#include "psicon.h"
#include "userlist.h"

#include <algorithm>
#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QNetworkReply>
#include <QPointer>
#include <QTemporaryFile>
#include <QTimer>
#include <QUrlQuery>
#include <QUuid>
#include <QVariant>

Q_LOGGING_CATEGORY(mediaSourceLog, "psi.media.source", QtWarningMsg)

class AbstractFileShareDownloader : public QObject {
    Q_OBJECT
protected:
    QString                                   _lastError;
    std::optional<quint64>                    _totalSize; // from response
    std::optional<FileShareDownloader::Range> _requestRange;
    std::optional<FileShareDownloader::Range> _responseRange;
    PsiAccount                               *acc;
    QString                                   sourceUri;

    void downloadError(const QString &err)
    {
        if (!err.isEmpty()) {
            _lastError = err;
            qDebug("Jingle failed: %s", qPrintable(err));
        }
        emit failed();
    }

    Jid selectOnlineJid(const QList<Jid> &jids) const
    {
        for (auto const &j : jids) {
            if (j == acc->client()->jid()) // skip self
                continue;
            const auto &users = acc->findRelevant(j);
            for (UserListItem *u : users) {
                UserResourceList::Iterator rit = u->userResourceList().find(j.resource());
                if (rit != u->userResourceList().end())
                    return j;
            }
            if (acc->findGCContact(j))
                return j;
        }
        return Jid();
    }

public:
    AbstractFileShareDownloader(PsiAccount *acc, const QString &uri, QObject *parent) :
        QObject(parent), acc(acc), sourceUri(uri)
    {
    }

    virtual void                         start()                                                          = 0;
    virtual qint64                       bytesAvailable() const                                           = 0;
    virtual qint64                       read(char *data, qint64 maxSize)                                 = 0;
    virtual void                         abort(bool isFailure = false, const QString &reason = QString()) = 0;
    virtual bool                         isConnected() const                                              = 0;
    virtual std::optional<std::uint64_t> fileSize() const                                                 = 0;
    virtual void                         close() { }
    virtual void                         setMaximumSize(std::optional<quint64>) { }

    inline const QString &lastError() const { return _lastError; }
    void                  setRequestRange(const FileShareDownloader::Range &range) { _requestRange = range; }
    const std::optional<FileShareDownloader::Range> &requestRange() const { return _requestRange; }
    const std::optional<FileShareDownloader::Range> &responseRange() const { return _responseRange; }

signals:
    void activity();
    void verificationStarted();
    void metaDataChanged();
    void readyRead();
    void disconnected();
    void failed();
    void success();
    void fileMetadataReceived(const XMPP::Jingle::FileTransfer::File &file);
    void integrityFailure();
    void sizeLimitExceeded();
};

class JingleFileShareDownloader : public AbstractFileShareDownloader {
    Q_OBJECT

    XMPP::Jingle::Connection::Ptr               connection;
    QPointer<Jingle::FileTransfer::Application> app;
    XMPP::Jingle::FileTransfer::File            file;
    QList<Jid>                                  jids;
    QPointer<FileSharingJingleSession>          pool;
    MediaChunkAbort                             cancelRequest;
    bool                                        verified = false;
    QMetaObject::Connection                     pendingOffer;
    QPointer<Jingle::PublishedSessionRequest>   pendingRequest;
    QPointer<QTimer>                            offerTimeout;

    void requestPublication(const Jid &publisher, const QString &id)
    {
        using Request = Jingle::PublishedSessionRequest;
        auto *request = acc->client()->jingleManager()->requestPublishedSession(publisher, id, this);
        if (!request || publisher.resource().isEmpty() || !file.size() || !file.hasComputedHashes()) {
            downloadError(tr("Invalid Jingle publication"));
            return;
        }
        auto *timeout = new QTimer(this);
        pendingRequest = request;
        offerTimeout = timeout;
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, this, [this, request] {
            disconnect(pendingOffer);
            request->disconnect(this);
            downloadError(tr("Jingle publication timed out"));
        });
        timeout->start(60000);
        connect(request, &Request::finished, this, [this, request, publisher, timeout] {
            if (request->state() != Request::State::Succeeded || request->sid().isEmpty()) {
                timeout->stop();
                downloadError(tr("Jingle publication unavailable"));
                return;
            }
            pendingOffer = connect(acc->psi()->fileSharingManager(), &FileSharingManager::incomingFileOffer, this,
                [this, publisher, sid = request->sid(), timeout](PsiAccount *account, Jingle::Session *session, bool *claimed) {
                    if (*claimed || account != acc || !session->peer().compare(publisher) || session->sid() != sid)
                        return;
                    *claimed = true;
                    timeout->stop();
                    disconnect(pendingOffer);
                    const auto &contents = session->contentList();
                    auto *offer = contents.size() == 1 ? contents.first() : nullptr;
                    auto *ft = offer && offer->pad()->ns() == Jingle::FileTransfer::NS
                        && offer->senders() == Jingle::Origin::Initiator
                        ? static_cast<Jingle::FileTransfer::Application *>(offer) : nullptr;
                    const auto hashes = file.computedHashes();
                    const auto offered = ft ? ft->file().computedHashes() : QList<Hash>();
                    if (!ft || ft->file().size() != file.size()
                        || !std::any_of(hashes.cbegin(), hashes.cend(), [&offered](const Hash &hash) {
                            return hash.type() != Hash::Sha1 && offered.contains(hash);
                        }) || !session->setEncryptionMethod(QStringLiteral("omemo"))
                        || !FileSharingResponder::applyProtectionPolicy(session, Jingle::EncryptionPolicy::Required)) {
                        session->terminate(Jingle::Reason::Decline);
                        downloadError(tr("Unexpected or unprotected Jingle file offer"));
                        return;
                    }
                    // A publication start creates a dedicated session for this range.
                    pool.clear();
                    app = ft;
                    app->setAcceptFile(file);
                    app->setStreamingMode(true);
                    wireApplication();
                    connect(ft, &Jingle::FileTransfer::Application::payloadVerified, this, [ft, session] {
                        const auto transport = ft->transport();
                        if (session->isEndToEndRequired() && session->encryptionMethodId() == QStringLiteral("omemo")
                            && (ft->isTransportEncrypted() || (transport && transport->hasAuthenticatedEncryption())))
                            qCInfo(mediaSourceLog, "Verified OMEMO JinglePub payload");
                    });
                    connect(session, &Jingle::Session::newContentReceived, session, [session] {
                        session->terminate(Jingle::Reason::Decline);
                    });
                    session->accept();
                }, Qt::DirectConnection);
        });
        request->start();
    }

public:
    JingleFileShareDownloader(PsiAccount *acc_, const QString &uri, const XMPP::Jingle::FileTransfer::File &file,
                              const QList<Jid> &jids, FileSharingJingleSession *pool, QObject *parent) :
        AbstractFileShareDownloader(acc_, uri, parent), file(file), jids(jids), pool(pool)
    {
    }

    void start()
    {
        Jid publisher;
        QString id;
        if (Jingle::JinglePub::parseStartUri(sourceUri, &publisher, &id)) {
            if (_requestRange && (_requestRange->start || _requestRange->size))
                file.setRange(Jingle::FileTransfer::Range(_requestRange->start, _requestRange->size));
            requestPublication(publisher, id);
            return;
        }
        QUrl    uriToOpen(sourceUri);
        QString path = uriToOpen.path();
        if (path.startsWith('/')) { // this happens when authority part is present
            path = path.mid(1);
        }
        Jid  entity     = JIDUtil::fromString(path);
        auto sourceJids = jids;
        if (entity.isValid() && !entity.node().isEmpty())
            sourceJids.prepend(entity);
        Jid dataSource = selectOnlineJid(sourceJids);
        if (!dataSource.isValid()) {
            downloadError(tr("Jingle data source is offline"));
            return;
        }

        // query
        QUrlQuery uri;
        uri.setQueryDelimiters('=', ';');
        uri.setQuery(uriToOpen.query(QUrl::FullyEncoded));

        QString querytype = uri.queryItems().value(0).first;

        if (querytype != QStringLiteral("jingle-ft")) {
            downloadError(tr("Invalid Jingle-FT URI"));
            return;
        }

        // {0, 0} selects the streaming sink without requesting a wire range.
        if (_requestRange && (_requestRange->start || _requestRange->size))
            file.setRange(XMPP::Jingle::FileTransfer::Range(_requestRange->start, _requestRange->size));
        if (pool) {
            cancelRequest = pool->request(dataSource, file, this, [this](Jingle::FileTransfer::Application *a) {
                if (!a) {
                    downloadError(tr("Jingle file transfer is disabled"));
                    return;
                }
                app = a;
                wireApplication();
                connect(app, &Jingle::FileTransfer::Application::payloadVerified, this, [this] {
                    verified = true;
                    emit success();
                });
            });
            return;
        }
        auto *session = acc->client()->jingleManager()->newSession(dataSource);
        app           = static_cast<Jingle::FileTransfer::Application *>(
            session->newContent(Jingle::FileTransfer::NS, Jingle::Origin::Responder));
        if (!app) {
            downloadError(QString::fromLatin1("Jingle file transfer is disabled"));
            return;
        }
        app->setFile(file);
        app->setStreamingMode(true);
        session->addContent(app);

        connect(session, &Jingle::Session::newContentReceived, this, [session, this]() {
            // we don't expect any new content on the session
            _lastError = tr("Unexpected incoming content");
            session->terminate(Jingle::Reason::Condition::Decline, _lastError);
        });

        wireApplication();
        session->initiate();
    }

    void wireApplication()
    {
        // Trickle candidates and transport-replace are negotiation progress.
        // Keep the setup watchdog alive while Iris tries another transport.
        connect(app, &Jingle::Application::updated, this, [this] { emit activity(); });
        connect(app, &Jingle::FileTransfer::Application::remoteChecksumReceived, this,
                &JingleFileShareDownloader::fileMetadataReceived);
        connect(app, &Jingle::FileTransfer::Application::connectionReady, this, [this]() {
            qDebug("FSP connectionReady");
            auto r = app->acceptFile().range();
            if (r.isValid()) {
                _responseRange = FileShareDownloader::Range { r.offset, r.length };
            }
            connection = app->connection();
            emit fileMetadataReceived(app->acceptFile());
            connect(connection.data(), &XMPP::Jingle::Connection::readyRead, this,
                    &JingleFileShareDownloader::readyRead);
            emit metaDataChanged();
            if (connection->bytesAvailable())
                emit readyRead();
        });

        connect(app, &Jingle::Application::stateChanged, this, [this](Jingle::State state) {
            if (state != Jingle::State::Finished) {
                emit activity();
                return;
            }
            auto r = app->lastReason();
            if (r.isValid() && r.condition() == Jingle::Reason::MediaError)
                emit integrityFailure();
            app    = nullptr;
            if (verified)
                return; // The pool owns receipt retirement after validated payload delivery.
            if (r.isValid() && r.condition() == Jingle::Reason::Success) {
                emit success();
                emit disconnected();
                return;
            }
            downloadError(tr("Jingle download failed: %1").arg(r.text()));
        });
    }

    qint64 bytesAvailable() const { return connection ? connection->bytesAvailable() : 0; }

    qint64 read(char *data, qint64 maxSize) { return connection ? connection->read(data, maxSize) : 0; }

    void abort(bool isFailure, const QString &reason)
    {
        disconnect(pendingOffer);
        if (pendingRequest)
            pendingRequest->disconnect(this);
        if (offerTimeout)
            offerTimeout->stop();
        if (cancelRequest) {
            auto cancel = std::exchange(cancelRequest, {});
            if (app)
                app->disconnect(this);
            if (connection)
                connection->disconnect(this);
            connection.reset();
            app = nullptr;
            cancel();
            return;
        }
        if (app) {
            if (connection) {
                connection->disconnect(this);
                connection.reset();
            }
            app->pad()->session()->disconnect(this);
            app->remove(isFailure ? XMPP::Jingle::Reason::FailedApplication : XMPP::Jingle::Reason::Decline, reason);
            app = nullptr;
        }
    }

    void close()
    {
        if (pool) {
            abort(false, {});
            return;
        }
        if (app) {
            if (connection) {
                connection->disconnect(this);
                connection.reset();
            }
            app->pad()->session()->disconnect(this);
            app->remove(XMPP::Jingle::Reason::Success);
            app = nullptr;
        }
    }

    bool isConnected() const { return connection && app && app->state() == XMPP::Jingle::State::Active; }

    std::optional<std::uint64_t> fileSize() const
    {
        return app ? app->acceptFile().size() : std::optional<std::uint64_t> {};
    }
};

class NAMFileShareDownloader : public AbstractFileShareDownloader {
    Q_OBJECT

    QPointer<QNetworkReply> reply;
    std::optional<AesGcmUrl>        encrypted;
    std::unique_ptr<QTemporaryFile> ciphertext;
    std::unique_ptr<QFile>          plaintext;
    bool                            aborted = false;
    std::optional<quint64>          maximum;

    bool collectEncrypted()
    {
        char data[64 * 1024];
        while (reply && reply->bytesAvailable() > 0) {
            const auto count = reply->read(data, sizeof(data));
            if (count > 0 && maximum && quint64(ciphertext->size()) + quint64(count) > 16
                && quint64(ciphertext->size()) + quint64(count) - 16 > *maximum) {
                emit sizeLimitExceeded();
                namFailed(tr("Media exceeds the requested size limit"));
                return false;
            }
            if (count > 0 && ciphertext->size() % (4 * 1024 * 1024) < count
                && !FileSharingTemp::hasSpace(QFileInfo(ciphertext->fileName()).absolutePath(), quint64(count))) {
                namFailed(tr("Not enough free disk space"));
                return false;
            }
            if (count < 0 || (count > 0 && ciphertext->write(data, count) != count)) {
                namFailed(tr("Cannot store encrypted media"));
                return false;
            }
            if (!count)
                break;
        }
        return true;
    }

    void namFailed(const QString &err = QString())
    {
        reply->disconnect(this);
        reply->deleteLater();
        downloadError(err);
    }

public:
    using AbstractFileShareDownloader::AbstractFileShareDownloader;
    void setMaximumSize(std::optional<quint64> value) override { maximum = value; }
    void start()
    {
        encrypted = AesGcmUrl::parse(QUrl(sourceUri));
        if (encrypted) {
            ciphertext = std::make_unique<QTemporaryFile>(
                QDir(ApplicationInfo::fileSharingTempDir()).filePath(QStringLiteral("psi-media-cipher-XXXXXX")));
            if (!ciphertext->open()) {
                downloadError(tr("Cannot store encrypted media"));
                return;
            }
        }
        QNetworkRequest req = QNetworkRequest(encrypted ? encrypted->transport : QUrl(sourceUri));
        req.setRawHeader("Accept-Encoding", "identity");
        // {0,0} denotes a shared sequential/whole-file stream. Do not
        // send a Range header: some HTTP sources reject even "bytes=0-".
        // Keep requestRange set so the response bypasses the legacy temporary
        // full-download file and feeds the bounded range cache instead.
        if (_requestRange && !encrypted && (_requestRange->start || _requestRange->size)) {
            QString range
                = QString("bytes=%1-%2")
                      .arg(QString::number(_requestRange->start),
                           _requestRange->size ? QString::number(_requestRange->start + _requestRange->size - 1)
                                               : QString());
            req.setRawHeader("Range", range.toLatin1());
        }
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        reply = acc->psi()->networkAccessManager()->get(req);
        connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64, qint64) { emit activity(); });
        reply->setReadBufferSize(encrypted ? 256 * 1024 : 4 * 1024 * 1024);
        connect(reply, &QNetworkReply::metaDataChanged, this, [this]() {
            int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 206) { // partial content
                QByteArray ba    = reply->rawHeader("Content-Range");
                auto       range = Http::parseContentRangeHeader(ba);
                if (!ba.size() || !range) {
                    namFailed(QLatin1String("Invalid HTTP response range"));
                    return;
                }
                auto const &[start, size, totalSize] = *range;

                if (_requestRange) { // we reqeusted some range
                    if (start != _requestRange->start) {
                        namFailed(QLatin1String("Unexpected response range start. Expected ")
                                  + QString::number(_requestRange->start) + QLatin1String(" but got ")
                                  + QString::number(start));
                        return;
                    }
                }
                _responseRange = FileShareDownloader::Range { start, size };
                _totalSize     = totalSize;

            } else {
                _responseRange = {}; // reset range since not a partial content
                if (status != 200 && status != 203) {
                    namFailed(tr("Unexpected HTTP status") + QString(": %1").arg(status));
                    return;
                }
            }

            if (!_totalSize && !_responseRange) {
                auto clHeader = reply->header(QNetworkRequest::ContentLengthHeader);
                if (clHeader.isValid()) {
                    bool ok;
                    auto size = clHeader.toULongLong(&ok);
                    if (ok) {
                        _totalSize = encrypted && size >= 16 ? size - 16 : size;
                    } else {
                        namFailed(QLatin1String("Failed to parse Cotent-Length: ") + clHeader.toString());
                        return;
                    }
                }
            }

            emit metaDataChanged();
        });

        connect(reply, &QNetworkReply::readyRead, this, [this] {
            if (encrypted)
                collectEncrypted();
            else
                emit readyRead();
        });
        connect(reply, &QNetworkReply::errorOccurred,
                [=](QNetworkReply::NetworkError code) { qDebug("reply errored %d", code); });
        connect(reply, &QNetworkReply::finished, this, [this]() {
            qDebug("FSD reply is finished. error code=%d. bytes available=%lld", reply->error(),
                   reply->bytesAvailable());
            if (reply->error() == QNetworkReply::NoError) {
                if (encrypted) {
                    if (!collectEncrypted())
                        return;
                    emit       verificationStarted();
                    const auto path = ciphertext->fileName();
                    ciphertext->close();
                    ciphertext->setAutoRemove(false);
                    ciphertext.reset();
                    FileSharingFileJob::decryptTemporaryFile(
                        path, encrypted->key, encrypted->iv, this, [this](const QString &path, MediaChunkError error) {
                            if (aborted)
                                return;
                            if (!error.isEmpty()) {
                                if (error.code() == MediaChunkError::IntegrityError)
                                    emit integrityFailure();
                                downloadError(error.message());
                                return;
                            }
                            // Keep the authenticated file alive after the worker's callback.
                            auto retained = std::make_unique<QTemporaryFile>(
                                QFileInfo(path).dir().filePath(QStringLiteral("psi-media-ready-XXXXXX")));
                            if (!retained->open()) {
                                downloadError(retained->errorString());
                                return;
                            }
                            const auto target = retained->fileName();
                            retained.reset();
                            if (!QFile::rename(path, target)) {
                                downloadError(tr("Cannot retain authenticated media"));
                                return;
                            }
                            plaintext = std::make_unique<QFile>(target);
                            if (!plaintext->open(QIODevice::ReadOnly)) {
                                QFile::remove(target);
                                downloadError(plaintext->errorString());
                                return;
                            }
                            _totalSize = quint64(plaintext->size());
                            emit readyRead();
                            emit success();
                            emit disconnected();
                        });
                    return;
                }
                emit success();
                emit disconnected();
            } else
                downloadError(reply->errorString());
        });
    }

    ~NAMFileShareDownloader() override
    {
        if (plaintext) {
            const auto path = plaintext->fileName();
            plaintext.reset();
            QFile::remove(path);
        }
    }
    qint64 bytesAvailable() const
    {
        return encrypted ? (plaintext ? plaintext->bytesAvailable() : 0) : (reply ? reply->bytesAvailable() : 0);
    }

    qint64 read(char *data, qint64 maxSize)
    {
        return encrypted ? (plaintext ? plaintext->read(data, maxSize) : 0) : (reply ? reply->read(data, maxSize) : 0);
    }

    void abort(bool isFailure, const QString &reason)
    {
        Q_UNUSED(isFailure)
        Q_UNUSED(reason)
        aborted = true;
        if (reply) {
            reply->disconnect(this);
            reply->deleteLater();
            reply = nullptr;
        }
    }

    bool isConnected() const { return reply && reply->isRunning(); }

    std::optional<std::uint64_t> fileSize() const { return _totalSize; }
};

class BOBFileShareDownloader : public AbstractFileShareDownloader {
    Q_OBJECT

    QList<Jid> jids;
    QByteArray receivedData;
    bool       destroyed = false;
    bool       connected = false;

public:
    BOBFileShareDownloader(PsiAccount *acc_, const QString &uri, const QList<Jid> &jids, QObject *parent) :
        AbstractFileShareDownloader(acc_, uri, parent), jids(jids)
    {
    }

    void start()
    {
        Jid j = selectOnlineJid(jids);
        if (!j.isValid()) {
            downloadError(tr("\"Bits Of Binary\" data source is offline"));
            return;
        }
        // skip cid: from uri and request it
        acc->loadBob(jids.first(), sourceUri.mid(4), this,
                     [this](bool success, const QByteArray &data, const QByteArray & /* media type */) {
                         if (destroyed)
                             return; // should not happen but who knows.
                         connected = true;
                         if (!success) {
                             downloadError(tr("Download using \"Bits Of Binary\" failed"));
                             return;
                         }
                         receivedData   = data;
                         _responseRange = {}; // make it not-ranged. impossble for bob anyway
                         _totalSize     = data.size();
                         emit metaDataChanged();
                         emit readyRead();
                     });
    }

    qint64 bytesAvailable() const { return receivedData.size(); }

    qint64 read(char *data, qint64 maxSize)
    {
        bool       hasData    = !receivedData.isEmpty();
        auto const maybeFinal = [&]() {
            if (hasData && receivedData.size() == 0 && connected) {
                QMetaObject::invokeMethod(
                    this,
                    [this]() {
                        connected = false;
                        emit success();
                        emit disconnected();
                    },
                    Qt::QueuedConnection);
            }
        };

        if (maxSize >= receivedData.size()) {
            maxSize = receivedData.size();
            memcpy(data, receivedData.data(), size_t(maxSize));
            receivedData.clear();
        } else {
            memcpy(data, receivedData.data(), size_t(maxSize));
            receivedData = receivedData.mid(int(maxSize));
        }

        maybeFinal();
        return maxSize;
    }

    void abort(bool isFailure, const QString &reason)
    {
        Q_UNUSED(isFailure)
        Q_UNUSED(reason)
        destroyed = true;
    }

    bool isConnected() const { return connected; }

    std::optional<std::uint64_t> fileSize() const { return _totalSize; }
};

class FileShareDownloader::Private : public QObject {
    Q_OBJECT
public:
    FileShareDownloader                      *q   = nullptr;
    PsiAccount                               *acc = nullptr;
    QPointer<FileSharingJingleSession>        pool;
    QList<XMPP::Hash>                         sums;
    Jingle::FileTransfer::File                file;
    QList<Jid>                                jids;
    QStringList                               uris; // sorted from low priority to high.
    std::unique_ptr<QFile>                    tmpFile;
    QString                                   dstFileName;
    QString                                   lastError;
    std::optional<FileShareDownloader::Range> requestRange;
    std::optional<FileShareDownloader::Range> responseRange;
    std::optional<quint64>                    bytesLeft;
    std::optional<quint64>                    actualSize;
    std::optional<quint64>                    maximumSize;
    quint64                                   bytesReceived    = 0;
    AbstractFileShareDownloader              *downloader       = nullptr;
    bool                                      metaReady        = false;
    bool                                      finished         = false;
    bool                                      success          = false;
    bool                                      failureSignalled = false;
    bool                                      selfDelete       = false;
    bool                                      integrityFailure = false;
    bool                                      oversized        = false;

    void finishWithError(const QString &errStr)
    {
        if (failureSignalled)
            return;
        failureSignalled = true;
        finished         = true;
        success          = false;
        lastError        = errStr;
        q->setErrorString(errStr);
        qWarning() << "[media] download failed" << q << errStr;
        if (tmpFile) {
            tmpFile->close();
            tmpFile->remove();

            tmpFile.reset();
        }
        dstFileName.clear();
        if (selfDelete) {
            q->deleteLater();
        }
        emit q->failed();
    }

    void checkCacheReady()
    {
        // An HTTP source may use chunked transfer encoding and
        // therefore have no Content-Length. It becomes complete only after
        // the transport reports success and disconnects normally.
        const bool unknownLengthComplete = !requestRange && !bytesLeft.has_value() && success && tmpFile
            && (!downloader || downloader->bytesAvailable() == 0);
        const bool knownLengthComplete = bytesLeft.has_value() && !*bytesLeft && success;
        if (knownLengthComplete || unknownLengthComplete) {
            qCDebug(mediaSourceLog) << "source completed" << q << "received" << bytesReceived;
            if (tmpFile) {
                tmpFile->close();
                tmpFile.reset();
                emit q->cacheReady();
            }
            finished = true;

            if (selfDelete) {
                qDebug("FSD all data downloaded");
                downloader->close();
                q->deleteLater();
            }
        }
    }

    void startNextDownloader()
    {
        if (downloader) {
            lastError = downloader->lastError();
            delete downloader;
            downloader = nullptr;
        }

        if (uris.isEmpty()) {
            finishWithError(lastError.isEmpty() ? tr("Download sources are not given") : lastError);
            return;
        }
        QString uri  = uris.takeLast();
        auto    type = FileSourceSelector::type(uri);
        // Sources may contain credentials, signed query strings or AES keys.
        qCDebug(mediaSourceLog) << "source selected" << q << "source"
                                << QUrl(uri).adjusted(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
        switch (type) {
        case FileSourceSelector::Type::HTTP:
        case FileSourceSelector::Type::FTP:
            downloader = new NAMFileShareDownloader(acc, uri, q);
            break;
        case FileSourceSelector::Type::BOB:
            downloader = new BOBFileShareDownloader(acc, uri, jids, q);
            break;
        case FileSourceSelector::Type::Jingle:
            downloader = new JingleFileShareDownloader(acc, uri, file, jids, pool, q);
            break;
        default:
            finishWithError("Unhandled downloader");
            return;
        }
        if (requestRange) {
            downloader->setRequestRange(*requestRange);
        }

        connect(downloader, &AbstractFileShareDownloader::failed, q, [this]() {
            success = false;
            if (metaReady || integrityFailure || oversized) {
                finishWithError(downloader->lastError());
                return;
            }
            startNextDownloader();
        });

        connect(downloader, &AbstractFileShareDownloader::sizeLimitExceeded, q, [this] { oversized = true; });
        connect(downloader, &AbstractFileShareDownloader::integrityFailure, q, [this] { integrityFailure = true; });

        connect(downloader, &AbstractFileShareDownloader::metaDataChanged, q, [this]() {
            metaReady     = true;
            responseRange = downloader->responseRange();
            actualSize    = downloader->fileSize();
            qCDebug(mediaSourceLog) << "source metadata" << q << "size"
                                    << (actualSize ? QString::number(*actualSize) : QStringLiteral("unknown"))
                                    << "ranged" << bool(responseRange) << "offset"
                                    << (responseRange ? responseRange->start : 0) << "length"
                                    << (responseRange ? responseRange->size : 0);
            if (maximumSize && actualSize && *actualSize > *maximumSize) {
                oversized = true;
                // Fail first, so the aborted source reports nothing of its own.
                finishWithError(FileShareDownloader::tr("The file is larger than the automatic download limit"));
                downloader->abort();
                return;
            }
            if (actualSize)
                file.setSize(*actualSize);
            if (responseRange && !responseRange->size && file.size() && responseRange->start <= *file.size())
                responseRange->size = *file.size() - responseRange->start;

            if (responseRange) {
                bytesLeft = responseRange->size ? std::optional<quint64>(responseRange->size) : std::nullopt;
            } else if (downloader->fileSize()) { // definitely not ranged and full size is known
                bytesLeft = *downloader->fileSize();

                if (requestRange) {
                    emit q->metaDataChanged();
                    return; // A ranged probe must not overwrite a whole-file cache download.
                }
                // then we are going to cache it as well. TODO: review caching when size is unknown
                auto partDir = QDir(acc->psi()->fileSharingManager()->cacheDir() + "/partial");
                partDir.mkpath(".");
                // Hashless OOB URLs must never share the same empty-name partial
                // file. Download in isolation and hash the actual bytes on completion.
                const QString fileKey = sums.isEmpty()
                    ? QUuid::createUuid().toString(QUuid::WithoutBraces)
                    : QString::fromLatin1(sums.first().data().toHex());
                dstFileName = partDir.absoluteFilePath(fileKey);

                tmpFile.reset(new QFile(dstFileName));
                if (!tmpFile->open(QIODevice::WriteOnly | QIODevice::Truncate)) { // TODO complete unfinished downloads
                    downloader->abort();
                    finishWithError(tmpFile->errorString());
                    return;
                }
            } else if (!requestRange && !responseRange) {
                // HTTP without Content-Length. Accumulate to a unique
                // temporary file; it is promoted only after normal EOF.
                auto partDir = QDir(acc->psi()->fileSharingManager()->cacheDir() + "/partial");
                partDir.mkpath(".");
                dstFileName = partDir.absoluteFilePath(QUuid::createUuid().toString(QUuid::WithoutBraces));
                tmpFile.reset(new QFile(dstFileName));
                if (!tmpFile->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    downloader->abort();
                    finishWithError(tmpFile->errorString());
                    return;
                }
            }
            emit q->metaDataChanged();
        });

        connect(downloader, &AbstractFileShareDownloader::readyRead, q, &FileShareDownloader::readyRead);
        connect(downloader, &AbstractFileShareDownloader::activity, q, &FileShareDownloader::activity);
        connect(downloader, &AbstractFileShareDownloader::verificationStarted, q,
                &FileShareDownloader::verificationStarted);
        connect(downloader, &AbstractFileShareDownloader::fileMetadataReceived, q,
                &FileShareDownloader::fileMetadataReceived);
        connect(downloader, &AbstractFileShareDownloader::success, q, [this] {
            success = true;
            emit q->transferCompleted();
        });
        connect(downloader, &AbstractFileShareDownloader::disconnected, q, [this]() {
            if (!finished)
                checkCacheReady(); // TODO avoid double emit
            emit q->disconnected();
        });

        downloader->setMaximumSize(maximumSize);
        downloader->start();
    }
};

FileShareDownloader::FileShareDownloader(PsiAccount *acc, const QList<XMPP::Hash> &sums,
                                         const Jingle::FileTransfer::File &file, const QList<Jid> &jids,
                                         const QStringList &uris, QObject *parent) : QIODevice(parent), d(new Private)
{
    d->q    = this;
    d->acc  = acc;
    d->sums = sums;
    d->file = file;
    d->jids = jids;
    d->uris = FileSourceSelector::prioritized(uris);
}

FileShareDownloader::~FileShareDownloader()
{
    abort();
    qDebug("FSD destroyed");
}

std::optional<quint64> FileShareDownloader::responseSize() const { return d->actualSize; }

bool FileShareDownloader::isSuccess() const { return d->success; }
bool FileShareDownloader::exceededSizeLimit() const { return d->oversized; }
bool FileShareDownloader::hasIntegrityError() const { return d->integrityFailure; }

bool FileShareDownloader::isConnected() const { return d->downloader ? d->downloader->isConnected() : false; }

bool FileShareDownloader::open(QIODevice::OpenMode mode)
{
    if (!d->uris.size() && !(mode & QIODevice::ReadOnly)) {
        d->success = false;
        return false;
    }
    if (isOpen())
        return true;

    QIODevice::open(mode);
    d->startNextDownloader();

    return true;
}

void FileShareDownloader::abort()
{
    if (d->downloader) {
        qCDebug(mediaSourceLog) << "source abort" << this << "received" << d->bytesReceived << "completed"
                                << d->finished;
        d->downloader->abort();
    }
}

void FileShareDownloader::setRequestRange(const std::optional<Range> &range) { d->requestRange = range; }

void FileShareDownloader::setJingleSessionPool(FileSharingJingleSession *pool)
{
    Q_ASSERT(!isOpen());
    d->pool = pool;
}

const std::optional<FileShareDownloader::Range> &FileShareDownloader::requestRange() const { return d->requestRange; }

const std::optional<FileShareDownloader::Range> &FileShareDownloader::responseRange() const { return d->responseRange; }

QString FileShareDownloader::takeFile() const
{
    if (d->tmpFile) {
        d->tmpFile.reset(); // flush/close/clear ptr
    }
    auto f = d->dstFileName;
    d->dstFileName.clear();
    return f;
}

const Jingle::FileTransfer::File &FileShareDownloader::jingleFile() const { return d->file; }

qint64 FileShareDownloader::readData(char *data, qint64 maxSize)
{
    if (!maxSize || !d->downloader) // wtf?
        return 0;

    if (d->bytesLeft) {
        if (!*d->bytesLeft)
            return 0;
        maxSize = qint64(std::min<quint64>(quint64(maxSize), *d->bytesLeft));
    }
    qint64 bytesRead = d->downloader->read(data, maxSize);
    if (bytesRead <= 0)
        return bytesRead;
    if (!d->bytesReceived)
        qCDebug(mediaSourceLog) << "source first data" << this << "bytes" << bytesRead;
    if (d->tmpFile && d->tmpFile->write(data, bytesRead) != bytesRead) {
        // file engine tries to write everything unless it's a system error
        d->downloader->abort();
        d->lastError = d->tmpFile->errorString();
        return 0;
    }

    if (d->bytesLeft.has_value()) {
        *d->bytesLeft -= bytesRead;
    }
    d->bytesReceived += quint64(bytesRead);
    if (d->maximumSize && d->bytesReceived > *d->maximumSize) {
        d->oversized = true;
        // A response without a declared size ran past the limit.
        d->finishWithError(tr("The file is larger than the automatic download limit"));
        d->downloader->abort();
        return -1;
    }

    d->checkCacheReady();

    return bytesRead;
}

qint64 FileShareDownloader::writeData(const char *, qint64)
{
    return 0; // not supported
}

bool FileShareDownloader::isSequential() const { return true; }

qint64 FileShareDownloader::bytesAvailable() const
{
    return QIODevice::bytesAvailable() + (d->downloader ? d->downloader->bytesAvailable() : 0);
}

void FileShareDownloader::setSelfDelete(bool enable) { d->selfDelete = enable; }

void FileShareDownloader::setMaximumSize(std::optional<quint64> bytes)
{
    d->maximumSize = bytes;
    if (d->downloader)
        d->downloader->setMaximumSize(bytes);
    if (bytes && ((d->actualSize && *d->actualSize > *bytes) || d->bytesReceived > *bytes) && !d->failureSignalled) {
        d->oversized = true;
        const QPointer<FileShareDownloader> guard(this);
        d->finishWithError(tr("Media exceeds the requested size limit"));
        if (guard && d->downloader)
            d->downloader->abort();
    }
}

void FileShareDownloader::preferSource(const QString &uri)
{
    Q_ASSERT(!isOpen());
    if (d->uris.removeAll(uri))
        d->uris.append(uri);
}

#include "filesharingdownloader.moc"
