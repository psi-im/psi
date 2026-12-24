// Ported from MatterLeast Windows auto-update (with author permission).
#include "WindowsUpdateController.h"

#ifdef Q_OS_WIN
#include "WindowsZipInstaller.h"
#include "UpdateTrustPolicy.h"
#include "WindowsUpdateVersionPolicy.h"
#include "UpdateTrustConfig.h"
#include "win/WinUpdateHelpers.h"
#include <QLockFile>

#include <QCoreApplication>
#include <QDateTime>
#include <QSharedPointer>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThread>
#include <QUrlQuery>
#include <QVersionNumber>
#include <utility>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <appmodel.h>

namespace PsiUpdater {
namespace {
constexpr qint64 MaxPackage = 900LL * 1024 * 1024;
constexpr int MaxManifest = 128 * 1024;
// Metadata is tiny: never leave a manual check waiting for Qt's 120-second
// transfer stall timeout (or an indefinitely active TLS connection).
constexpr int MetadataTimeoutMs = 15000;
constexpr int Protocol = 1;

bool safeIdentity(const QString& identity)
{
    static const QRegularExpression re(QStringLiteral("^[a-zA-Z0-9][a-zA-Z0-9._-]{0,89}$"));
    return re.match(identity).hasMatch() && identity != QLatin1String("..");
}

bool isHttpSuccess(QNetworkReply* reply)
{
    return reply->error() == QNetworkReply::NoError
        && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200
        && reply->url().scheme() == QLatin1String("https");
}

QNetworkRequest requestFor(const QUrl& url)
{
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                         QNetworkRequest::AlwaysNetwork);
    request.setRawHeader("Cache-Control", "no-cache, no-store");
    request.setRawHeader("User-Agent", "Psi-Windows-Updater/1");
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    request.setTransferTimeout(120000);
#endif
    return request;
}

bool packagedByStore()
{
    UINT32 length = 0;
    const LONG result = GetCurrentPackageFamilyName(&length, nullptr);
    return result != APPMODEL_ERROR_NO_PACKAGE;
}

} // namespace

WindowsUpdateController::WindowsUpdateController(std::function<bool()> autoCheckEnabled,
                                                 std::function<QString()> activeProfile,
                                                 QObject* parent, std::function<bool()> autoDownload)
    : QObject(parent), _autoDownload(std::move(autoDownload)), _autoCheckEnabled(std::move(autoCheckEnabled)),
      _activeProfile(std::move(activeProfile))
{
    // .../versions/<id>/Psi/bin/psi.exe
    QDir path(QCoreApplication::applicationDirPath());
    const bool versioned = path.dirName() == QLatin1String("bin")
        && path.cdUp() && path.dirName() == QLatin1String("Psi")
        && path.cdUp() && safeIdentity(path.dirName());
    const QString runningIdentity = versioned ? path.dirName() : QString();
    const bool validRoot = versioned
        && path.cdUp() && path.dirName() == QLatin1String("versions")
        && path.cdUp();
    if (!validRoot || packagedByStore() || !updateChecksCompiled())
        return;

    _root = path.absolutePath();
    if (!installedLayout() || runningIdentity != QLatin1String(UpdateTrustConfig::installIdentity)
        || releaseVersion(runningIdentity).isNull()
        || currentIdentity().compare(runningIdentity, Qt::CaseInsensitive) != 0)
        return; // Do not update from an emergency rollback / stale runtime.

    _installLock = std::make_unique<QLockFile>(QDir(_root).filePath(QStringLiteral("update.lock")));
    _installLock->setStaleLockTime(0);
    if (!_installLock->tryLock(0)) return;
    setState(State::Idle);
    restorePrepared();

    _periodic.setInterval(6 * 60 * 60 * 1000);
    connect(&_periodic, &QTimer::timeout, this, [this] { check(true); });
    _periodic.start();
    QTimer::singleShot(20000, this, [this] { check(true); });
}

WindowsUpdateController::~WindowsUpdateController()
{
    if (_reply) {
        disconnect(_reply, nullptr, this, nullptr);
        _reply->abort();
    }
    if (_prepareThread) {
        disconnect(_prepareThread, nullptr, this, nullptr);
        _prepareThread->wait();
        delete _prepareThread;
    }
    if (_packageFile.isOpen()) _packageFile.close();
}

bool WindowsUpdateController::installedLayout() const
{
    return QFileInfo::exists(QDir(_root).filePath(QStringLiteral("PsiLauncher.exe")))
        && QFileInfo::exists(QDir(_root).filePath(QStringLiteral("versions")));
}

QString WindowsUpdateController::currentIdentity() const
{
    QFile pointer(QDir(_root).filePath(QStringLiteral("current.version")));
    if (!pointer.open(QIODevice::ReadOnly)) return {};
    const QString id = QString::fromUtf8(pointer.read(256)).trimmed();
    return safeIdentity(id) ? id : QString();
}

void WindowsUpdateController::setState(State state, const QString& error)
{
    _state = state;
    _error = error;
    emit stateChanged(state);
    if (state == State::Failed && !_automatic)
        emit errorOccurred(error);
}

QString WindowsUpdateController::skippedBuild() const
{
    QFile file(QDir(_root).filePath(QStringLiteral("skipped.version")));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.read(256)).trimmed() : QString();
}

void WindowsUpdateController::dismiss(bool skip)
{
    if (_identity.isEmpty() || _restarting) return;
    if (skip) {
        QSaveFile file(QDir(_root).filePath(QStringLiteral("skipped.version")));
        const auto bytes = _identity.toUtf8();
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            emit errorOccurred(tr("Cannot save the skipped build."));
            return;
        }
    }
    _later = _identity;
    if (_state == State::Downloading && _reply) {
        disconnect(_reply, nullptr, this, nullptr);
        _reply->abort();
        _reply->deleteLater();
        _reply.clear();
        _packageFile.remove();
    }
    setState(State::Idle);
}

void WindowsUpdateController::downloadOffer()
{
    if (_state == State::Available) beginPackageDownload();
}

void WindowsUpdateController::checkNow()
{
    check(false);
}

void WindowsUpdateController::check(bool automatic)
{
    if (_prepareThread || _restarting || (automatic && !_autoCheckEnabled())) return;

    if (!updateChecksCompiled() || !installedLayout() || _state == State::Unavailable) {
        if (!automatic) {
            emit errorOccurred(tr("Updates are unavailable for this installation. "
                                  "Launch Psi via PsiLauncher.exe "
                                  "from a versioned installation. Windows Store builds "
                                  "and legacy installations cannot self-update."));
        }
        return;
    }
    if (_state == State::Ready && automatic) return;
    if (_state == State::Checking || _state == State::Downloading
        || _state == State::Preparing || _reply) {
        if (!automatic)
            emit errorOccurred(tr("An update check or download is already in progress."));
        return;
    }

    {
        PsiUpdate::SwitchLock switching(QDir::toNativeSeparators(_root).toStdWString());
        if (!switching.acquired()) {
            if (!automatic) emit errorOccurred(tr("An update is currently being installed."));
            return;
        }
    }
    _automatic = automatic;
    _received = 0;
    _size = 0;
    setState(State::Checking);
    if (!automatic)
        emit manualCheckStarted();
    const QUrl original(updateManifestUrl());
    if (!original.isValid() || original.scheme() != QLatin1String("https")) {
        setState(State::Failed, tr("No safe update URL is configured"));
        return;
    }

    QUrl url = original;
    // GitHub Release assets are mutable: force a fresh pointer instead of a
    // cached asset URL from a previous update-channel promotion.
    if (url.host() == QLatin1String("github.com")) {
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("nocache"),
            QString::number(QDateTime::currentMSecsSinceEpoch()));
        url.setQuery(query);
    }
    downloadBytes(url, MaxManifest, [this](QByteArray json) {
        manifestReceived(json);
    });
}

void WindowsUpdateController::downloadBytes(
    const QUrl& url, int limit, const std::function<void(QByteArray)>& done)
{
    QNetworkReply* reply = _network.get(requestFor(url));
    _reply = reply;
    const auto collected = QSharedPointer<QByteArray>::create();
    // A hard wall-clock timeout is necessary for a usable manual check:
    // transferTimeout() only covers inactivity and the connection may never
    // finish when a proxy/TLS handshake stalls.
    QTimer::singleShot(MetadataTimeoutMs, reply, [reply] {
        if (!reply->isFinished()) {
            reply->setProperty("psiTimedOut", true);
            reply->abort();
        }
    });
    connect(reply, &QIODevice::readyRead, this, [reply, collected, limit] {
        collected->append(reply->readAll());
        if (collected->size() > limit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, collected, limit, done] {
        collected->append(reply->readAll());
        if (_reply == reply) _reply.clear();
        const bool valid = isHttpSuccess(reply) && collected->size() <= limit;
        const bool timedOut = reply->property("psiTimedOut").toBool();
        const int httpStatus = reply->attribute(
            QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString networkError = reply->errorString();
        const QString host = reply->url().host();
        reply->deleteLater();
        if (!valid) {
            if (timedOut) {
                setState(State::Failed,
                    tr("Update server %1 did not respond within %2 seconds. "
                       "Check your connection, proxy or firewall.")
                        .arg(host).arg(MetadataTimeoutMs / 1000));
            } else if (collected->size() > limit) {
                setState(State::Failed, tr("Update metadata exceeds the size limit."));
            } else {
                setState(State::Failed,
                    tr("Could not fetch update metadata from %1 "
                       "(HTTP %2): %3")
                        .arg(host).arg(httpStatus).arg(networkError));
            }
            return;
        }
        done(*collected);
    });
}

void WindowsUpdateController::manifestReceived(const QByteArray& raw)
{
    if (raw.isEmpty()) {
        setState(State::Failed, tr("Empty update manifest"));
        return;
    }
    if (!updateManifestSignatureRequired()) {
        authenticatedManifest(raw);
        return;
    }
    _rawManifest = raw;
    const QUrl signatureUrl(updateManifestUrl() + QStringLiteral(".sig"));
    downloadBytes(signatureUrl, 1024, [this](QByteArray signature) {
        if (!authenticateUpdateManifest(_rawManifest, signature)) {
            setState(State::Failed, tr("Update manifest signature verification failed"));
            return;
        }
        authenticatedManifest(_rawManifest);
        _rawManifest.clear();
    });
}

void WindowsUpdateController::authenticatedManifest(const QByteArray& raw)
{
    QJsonParseError parseError {};
    const QJsonDocument json = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError || !json.isObject()) {
        setState(State::Failed, tr("Invalid update manifest JSON"));
        return;
    }
    const QJsonObject doc = json.object();
    const QString version = doc.value(QStringLiteral("version")).toString();
    const QString tag = doc.value(QStringLiteral("releaseTag")).toString();
    const QString id = tag;
    const QJsonObject package = doc.value(QStringLiteral("package")).toObject();
    const QString format = package.value(QStringLiteral("format")).toString();
    const QString urlText = package.value(QStringLiteral("url")).toString();
    const QString sha = package.value(QStringLiteral("sha256")).toString();
    const double size = package.value(QStringLiteral("size")).toDouble(-1);
    const QUrl packageUrl(urlText);
    static const QRegularExpression hash(QStringLiteral("^[a-f0-9]{64}$"));
    if (doc.value(QStringLiteral("schema")).toInt(-1) != 1
        || doc.value(QStringLiteral("platform")).toString() != QLatin1String("windows-x64")
        || doc.value(QStringLiteral("channel")).toString() != QLatin1String(updateChannel)
        || releaseVersion(version).isNull()
        || doc.value(QStringLiteral("minimumLauncherProtocol")).toInt(999) > Protocol
        || doc.value(QStringLiteral("minimumLauncherProtocol")).toInt(0) < 1
        || !safeIdentity(id)
        || tag != version
        || format != QLatin1String("portable-zip")
        || !packageUrl.isValid() || packageUrl.scheme() != QLatin1String("https")
        || !packageUrl.userInfo().isEmpty() || packageUrl.hasFragment()
        || !hash.match(sha).hasMatch() || size < 1024 || size > MaxPackage
        || size != qint64(size)) {
        setState(State::Failed, tr("Unsupported or unsafe update manifest"));
        return;
    }
    // Public updates may only use the exact immutable release asset.
#ifdef PSI_NIGHTLY_UPDATE
    if (doc.value(QStringLiteral("commit")).toString() != id.section(QLatin1Char('-'), 1)
        || urlText != QStringLiteral("https://github.com/psi-im/psi/releases/download/updates-nightly/psi-plus-%1-%2.zip").arg(id, sha)) {
        setState(State::Failed, tr("Unexpected nightly package or revision"));
        return;
    }
#endif
    const QString expectedUrl = QStringLiteral(
        "https://github.com/psi-im/psi/releases/download/%1/psi-%1-win10-x64-update-%2.zip").arg(tag, sha);
    if (!updateManifestSignatureRequired() && urlText != expectedUrl) {
        setState(State::Failed, tr("Public updates must use the trusted GitHub release namespace"));
        return;
    }
    const QString installed = currentIdentity();
    if (installed.isEmpty()) {
        setState(State::Failed, tr("Missing installed version pointer"));
        return;
    }
    const auto noUpdate = [this, version] {
        const QString description = tr(
            "No updates available.\n"
            "Installed version: %1\n"
            "Latest published version: %2")
            .arg(QCoreApplication::applicationVersion(), version);
        setState(State::Idle);
        if (!_automatic)
            emit noUpdateAvailable(description);
    };
    // Never reapply the same or an older release, or an update that rolled back.
    QFile failed(QDir(_root).filePath(QStringLiteral("failed.version")));
    const bool rejected = failed.open(QIODevice::ReadOnly)
        && QString::fromUtf8(failed.read(256)).trimmed() == id;
    if (!newerRelease(installed, id) || rejected) {
        noUpdate();
        return;
    }
    if (_automatic && (id == _later || id == skippedBuild())) {
        setState(State::Idle);
        return;
    }
    _identity = id;
    _size = qint64(size);
    _sha256 = sha;
    _packageUrl = packageUrl;
    // Only a completed, verified staging transaction can be reused.
    QFile prepared(QDir(_root).filePath(QStringLiteral("staging/prepared.json")));
    if (prepared.open(QIODevice::ReadOnly)) {
        const auto object = QJsonDocument::fromJson(prepared.read(4096)).object();
        if (object.value(QStringLiteral("identity")).toString() == id
            && object.value(QStringLiteral("sha256")).toString() == sha
            && QFileInfo::exists(QDir(_root).filePath(
                QStringLiteral("versions/%1/Psi/bin/PsiUpdater.exe").arg(id)))) {
            setState(State::Ready);
            emit updatePrepared(id);
            return;
        }
    }
    if (_autoDownload())
        beginPackageDownload();
    else
        setState(State::Available);
}

void WindowsUpdateController::beginPackageDownload()
{
    const QString folder = QDir(_root).filePath(QStringLiteral("staging"));
    if (!QDir().mkpath(folder)) {
        setState(State::Failed, tr("Cannot create update staging directory"));
        return;
    }
    const QString finalPath = QDir(folder).filePath(_identity + QStringLiteral(".zip"));
    _packageFile.setFileName(finalPath + QStringLiteral(".part"));
    if (QFileInfo::exists(_packageFile.fileName())
        && !QFile::remove(_packageFile.fileName())) {
        setState(State::Failed, tr("Cannot remove interrupted package download"));
        return;
    }
    if (!_packageFile.open(QIODevice::WriteOnly)) {
        setState(State::Failed, tr("Cannot write downloaded update package"));
        return;
    }
    _received = 0;
    _digest.reset();
    setState(State::Downloading);
    QNetworkReply* reply = _network.get(requestFor(_packageUrl));
    _reply = reply;

    connect(reply, &QIODevice::readyRead, this, [this, reply] {
        const QByteArray data = reply->readAll();
        _received += data.size();
        if (_received > _size || _packageFile.write(data) != data.size()) {
            reply->abort();
            return;
        }
        _digest.addData(data);
        emit progressChanged(_received, _size);
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, finalPath] {
        if (_reply == reply) _reply.clear();
        const QByteArray last = reply->readAll();
        if (!last.isEmpty()) {
            _received += last.size();
            if (_received <= _size && _packageFile.write(last) == last.size())
                _digest.addData(last);
        }
        const bool httpOk = isHttpSuccess(reply);
        const int httpStatus = reply->attribute(
            QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString networkError = reply->errorString();
        const QString actualSha256 = QString::fromLatin1(_digest.result().toHex());
        const bool sizeOk = _received == _size;
        const bool digestOk = actualSha256 == _sha256;
        const bool ioOk = _packageFile.error() == QFileDevice::NoError
            && _packageFile.flush();
        const QString fileError = _packageFile.errorString();
        reply->deleteLater();
        _packageFile.close();

        QString failure;
        if (!httpOk) {
            failure = tr("Update download failed (HTTP %1): %2")
                .arg(httpStatus).arg(networkError);
        } else if (!sizeOk) {
            failure = tr("Incomplete update download: received %1 of %2 bytes.")
                .arg(_received).arg(_size);
        } else if (!digestOk) {
            failure = tr("Downloaded ZIP SHA-256 mismatch: expected %1, received %2.")
                .arg(_sha256, actualSha256);
        } else if (!ioOk) {
            failure = tr("Cannot write downloaded update ZIP: %1").arg(fileError);
        } else {
            // The ZIP may be left behind by an earlier successful download
            // followed by failed extraction (e.g. Wine without tar.exe).
            // QFile::rename() never overwrites an existing file on Windows.
            // Replace it only *after* verifying the new archive's digest.
            if (QFileInfo::exists(finalPath) && !QFile::remove(finalPath)) {
                failure = tr("Cannot replace previously downloaded ZIP: %1")
                    .arg(finalPath);
            } else if (!QFile::rename(_packageFile.fileName(), finalPath)) {
                failure = tr("Cannot finalize verified update ZIP: %1")
                    .arg(finalPath);
            }
        }
        if (!failure.isEmpty()) {
            QFile::remove(_packageFile.fileName());
            setState(State::Failed, failure);
            return;
        }
        startPreparing(finalPath);
    });
}

void WindowsUpdateController::startPreparing(const QString& verifiedPackagePath)
{
    setState(State::Preparing);
    const QString root = _root, identity = _identity;
    _prepareThread = QThread::create([this, verifiedPackagePath, root, identity] {
        QString reason;
        const bool ok = prepareWindowsUpdateZip(verifiedPackagePath, root, identity, &reason);
        if (ok) QFile::remove(verifiedPackagePath);
        QMetaObject::invokeMethod(this, [this, identity, ok, reason] {
            if (_identity != identity || _state != State::Preparing) return;
            if (!ok) {
                setState(State::Failed, reason);
                return;
            }
            const QJsonObject manifest {
                { QStringLiteral("identity"), identity },
                { QStringLiteral("sha256"), _sha256 }
            };
            const auto bytes = QJsonDocument(manifest).toJson(QJsonDocument::Compact);
            QSaveFile output(QDir(_root).filePath(QStringLiteral("staging/prepared.json")));
            if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size()
                || !output.commit()) {
                setState(State::Failed, tr("Cannot preserve prepared update state"));
                return;
            }
            setState(State::Ready);
            emit updatePrepared(identity);
        }, Qt::QueuedConnection);
    });
    auto* const thread = _prepareThread;
    connect(thread, &QThread::finished, this, [this, thread] {
        if (_prepareThread == thread) _prepareThread = nullptr;
        thread->deleteLater();
    });
    _prepareThread->start();
}

void WindowsUpdateController::restorePrepared()
{
    QFile file(QDir(_root).filePath(QStringLiteral("staging/prepared.json")));
    if (!file.open(QIODevice::ReadOnly)) return;
    const QJsonDocument doc = QJsonDocument::fromJson(file.read(4096));
    if (!doc.isObject()) return;
    const QString id = doc.object().value(QStringLiteral("identity")).toString();
    QFile failed(QDir(_root).filePath(QStringLiteral("failed.version")));
    if (failed.open(QIODevice::ReadOnly) && QString::fromUtf8(failed.read(256)).trimmed() == id) return;
    if (id == skippedBuild() || !newerRelease(currentIdentity(), id)
        || !QRegularExpression(QStringLiteral("^[a-f0-9]{64}$")).match(
            doc.object().value(QStringLiteral("sha256")).toString()).hasMatch()) return;
    if (!QFileInfo::exists(QDir(_root).filePath(
            QStringLiteral("versions/%1/Psi/bin/PsiUpdater.exe").arg(id)))) return;
    _identity = id;
    setState(State::Ready);
    emit updatePrepared(id);
}

void WindowsUpdateController::startUpdateAndRestart()
{
    if (!canApply() || !newerRelease(currentIdentity(), _identity)
        || _root.isEmpty()) return;
    const QString exe = QDir(_root).filePath(
        QStringLiteral("versions/%1/Psi/bin/PsiUpdater.exe").arg(_identity));
    if (!QFileInfo::exists(exe)) {
        setState(State::Failed, tr("Prepared update helper has disappeared"));
        return;
    }
    const QStringList args = {
        QStringLiteral("--root"), _root,
        QStringLiteral("--target"), _identity,
        QStringLiteral("--profile"), _activeProfile(),
        QStringLiteral("--wait-pid"),
        QString::number(QCoreApplication::applicationPid())
    };
    if (!QProcess::startDetached(exe, args, QFileInfo(exe).absolutePath())) {
        setState(State::Failed, tr("Could not launch version switcher"));
        return;
    }
    _restarting = true;
    emit restartRequested();
}

} // namespace PsiUpdater
#endif // Q_OS_WIN
