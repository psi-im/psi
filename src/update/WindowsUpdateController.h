// Ported from MatterLeast Windows auto-update (with author permission).
#pragma once

// Q_OS_WIN is defined by QtGlobal, not by the compiler. Include it *before*
// testing the platform macro so AUTMOC and the implementation see the class.
#include <QtGlobal>
#ifdef Q_OS_WIN

#include <QObject>
#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <functional>
#include <memory>
class QLockFile;
class QThread;

class QNetworkReply;

namespace PsiUpdater {
class WindowsUpdateController final : public QObject
{
    Q_OBJECT
public:
    enum class State { Unavailable, Idle, Checking, Available, Downloading, Preparing, Ready, Failed };
    Q_ENUM(State)

    explicit WindowsUpdateController(std::function<bool()> autoCheckEnabled,
                                     std::function<QString()> activeProfile,
                                     QObject* parent = nullptr,
                                     std::function<bool()> autoDownload = [] { return true; });
    ~WindowsUpdateController() override;

    State state() const { return _state; }
    QString availableVersion() const { return _identity; }
    QString lastError() const { return _error; }
    bool canApply() const { return _state == State::Ready && !_restarting; }
    bool manualCheckActive() const { return !_automatic; }
    bool isBusy() const
    {
        return _state == State::Checking || _state == State::Downloading
            || _state == State::Preparing;
    }
    qint64 downloadedBytes() const { return _received; }
    qint64 downloadTotalBytes() const { return _size; }

public slots:
    void checkNow();
    void dismiss(bool skip);
    void downloadOffer();
    void startUpdateAndRestart();

signals:
    void stateChanged(State state);
    void progressChanged(qint64 received, qint64 total);
    void updatePrepared(const QString& identity);
    void errorOccurred(const QString& description);
    void manualCheckStarted();
    void noUpdateAvailable(const QString& description);
    void restartRequested();

private:
    void check(bool automatic);
    void downloadBytes(const QUrl& url, int limit,
                       const std::function<void(QByteArray)>& done);
    void manifestReceived(const QByteArray& raw);
    void authenticatedManifest(const QByteArray& raw);
    void beginPackageDownload();
    void startPreparing(const QString& verifiedPackagePath);
    void restorePrepared();
    void setState(State state, const QString& error = {});
    QString currentIdentity() const;
    bool installedLayout() const;

    std::function<bool()> _autoDownload;
    QString _later;
    QString skippedBuild() const;
    std::function<bool()> _autoCheckEnabled;
    std::function<QString()> _activeProfile;
    std::unique_ptr<QLockFile> _installLock;
    QThread* _prepareThread = nullptr;
    QNetworkAccessManager _network;
    QTimer _periodic;
    QPointer<QNetworkReply> _reply;
    QFile _packageFile;
    QCryptographicHash _digest { QCryptographicHash::Sha256 };
    QByteArray _rawManifest;
    QString _root;
    QString _identity;
    QString _sha256;
    QUrl _packageUrl;
    qint64 _size = 0;
    qint64 _received = 0;
    State _state = State::Unavailable;
    QString _error;
    bool _automatic = true;
    bool _restarting = false;
};
} // namespace PsiUpdater
#endif // Q_OS_WIN
