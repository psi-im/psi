/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "filesharingresponder.h"
#include "mediadownloadpolicy.h"
#include <QObject>
#include <QPointer>
#include <QFile>
#include <functional>
#include <iris/jingle.h>
#include <iris/jingle-ft.h>
#include <iris/xmpp_features.h>
#include <iris/xmpp_file-sharing.h>
#include <iris/xmpp_reference.h>
#include <iris/xmpp_url.h>
class QTemporaryDir;
struct ForwardFile;
namespace XMPP {
class Client;
class HttpFileUpload;
}

// Registers an owner-side Jingle factory and announces it in the owner's private
// PEP catalog. Local SIMS hash requests remain usable if PEP is unsupported.
bool publishSharedFile(XMPP::Client *client, const XMPP::Jingle::FileTransfer::File &file,
                       const FileSharingResponder::Lookup &lookup,
                       QObject *context, std::function<void(bool, const QString &)> announced);

// Construct a SIMS reference from an attempt's own sources, not a merged
// file-cache entry. The caller is responsible for protected key delivery.
XMPP::Reference fileSharingReference(const XMPP::Jingle::FileTransfer::File &file, const QStringList &sources);

XMPP::Jingle::TransportFeatures fileShareTransportFeatures();

// Advisory only. A different resource may still be able to download the file.
bool fileShareNeedsConfirmation(const XMPP::Jid &recipient, const QStringList &sources,
                                const XMPP::Features &peer, const QList<XMPP::Jingle::TransportProfile> &profiles);

// One attempt gathers all usable sources before the caller sends a SIMS message.
class FileSharingPublication : public QObject {
    Q_OBJECT
public:
    enum class Mode { Plain, Aes256Gcm, Aes256GcmWithExtension };
    FileSharingPublication(XMPP::Client *client, const XMPP::Jingle::FileTransfer::File &file, const QString &path,
                           const XMPP::Jid &selfJid, QObject *parent = nullptr, Mode mode = Mode::Plain);
    static void publishCopy(XMPP::Client *client, const ForwardFile &file, const QString &localPath,
                            const std::shared_ptr<QTemporaryDir> &directory, MediaDownloadPolicy::DownloadBudget::Lease lease,
                            QObject *owner, std::function<bool()> current,
                            std::function<void(const XMPP::Reference &, const QString &)> complete,
                            const QString &savePath = {});
    void               start(const QStringList &cachedSources, const FileSharingResponder::Lookup &lookup = {},
                             const QByteArray &omemoId = {});
    const QStringList &sources() const { return _sources; }
    XMPP::Reference reference() const { return fileSharingReference(_file, _sources); }
    QString errorString() const { return _errorString; }

signals:
    void finished();
    void progress(qint64 bytes);
    void logMessage(const QString &message);

private:
    void checkHttpSources(const QStringList &sources);
    void upload();
    void checkFinished();

    QPointer<XMPP::Client>           _client;
    XMPP::Jingle::FileTransfer::File _file;
    QString                          _path;
    XMPP::Jid                        _selfJid;
    QStringList                      _sources;
    Mode                             _mode = Mode::Plain;
    QString                          _errorString;
    QFile                           *_plaintext = nullptr; // children of this publication
    XMPP::StatelessFileSharing::EncryptingDevice *_ciphertext = nullptr;
    int                              _pendingHeads   = 0;
    bool                             _started        = false;
    bool                             _httpFinished   = false;
    bool                             _jingleFinished = false;
    bool                             _notified       = false;
};

// XEP-0066 compatibility for the HTTP sources of outgoing SIMS messages.
XMPP::UrlList fileSharingHttpUrls(const QList<XMPP::Reference> &references);
