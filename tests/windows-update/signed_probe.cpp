// Adapted from MatterLeast's signed update smoke. Exercise the production
// downloader, QCA verifier, ZIP installer and the native version switcher.
#include "../../src/update/WindowsUpdateController.h"
#include <QCoreApplication>
#include <QDebug>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QTimer>
#include <QtCrypto>
#ifdef QCA_STATIC
#include <QtPlugin>
Q_IMPORT_PLUGIN(qca_wincrypto)
#endif

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationVersion(QStringLiteral("2.0"));
    QCA::Initializer qca;
    using Controller = PsiUpdater::WindowsUpdateController;
    const QString expected = qEnvironmentVariable("PSI_SIGNED_SMOKE_EXPECT");
    Controller updater([] { return false; }, [] { return QStringLiteral("Synthetic"); }, nullptr,
                       [&] { return expected != QLatin1String("skip"); });
    if (expected == QLatin1String("unavailable")) {
        int errors = 0, started = 0;
        QObject::connect(&updater, &Controller::errorOccurred, &app, [&](const QString& error) {
            if (error.contains(QStringLiteral("versioned installation"))) ++errors;
        });
        QObject::connect(&updater, &Controller::manualCheckStarted, &app, [&] { ++started; });
        updater.checkNow();
        updater.checkNow();
        return updater.state() == Controller::State::Unavailable && errors == 2 && started == 0 ? 0 : 9;
    }
    auto certs = QSslCertificate::fromPath(qEnvironmentVariable("PSI_SIGNED_SMOKE_TLS_CERT"));
    if (certs.size() != 1 || updater.state() != Controller::State::Idle) {
        qCritical() << "Signed smoke installation or certificate is invalid";
        return 10;
    }
    auto ssl = QSslConfiguration::defaultConfiguration();
    auto trusted = ssl.caCertificates();
    trusted.append(certs.first());
    ssl.setCaCertificates(trusted);
    QSslConfiguration::setDefaultConfiguration(ssl);

    bool downloaded = false;
    int offers = 0;
    QObject::connect(&updater, &Controller::stateChanged, &app, [&](Controller::State state) {
        if (state != Controller::State::Available) return;
        if (expected != QLatin1String("skip") || downloaded) { app.exit(16); return; }
        // Manual checks must surface even a previously skipped build.
        updater.dismiss(++offers == 1);
        if (offers == 1) QTimer::singleShot(0, &updater, &Controller::checkNow);
        else app.exit(0);
    });
    QObject::connect(&updater, &Controller::progressChanged, &app,
                     [&](qint64 count, qint64) { if (count > 0) downloaded = true; });
    QObject::connect(&updater, &Controller::restartRequested, &app, &QCoreApplication::quit);
    QObject::connect(&updater, &Controller::updatePrepared, &app, [&](const QString& id) {
        if (expected != QLatin1String("apply") || !downloaded || id != QLatin1String("2.1")) {
            qCritical() << "Unexpected preparation" << id << expected;
            app.exit(11);
            return;
        }
        qInfo() << "Signed update prepared:" << id;
        updater.startUpdateAndRestart();
        if (updater.state() == Controller::State::Failed) app.exit(12);
    });
    QObject::connect(&updater, &Controller::noUpdateAvailable, &app, [&](const QString&) {
        app.exit(expected == QLatin1String("no-update") && !downloaded ? 0 : 13);
    });
    QObject::connect(&updater, &Controller::errorOccurred, &app, [&](const QString& error) {
        qInfo().noquote() << error;
        QString match;
        if (expected == QLatin1String("signature")) match = QStringLiteral("signature verification failed");
        else if (expected == QLatin1String("metadata")) match = QStringLiteral("Could not fetch update metadata");
        else if (expected == QLatin1String("sha")) match = QStringLiteral("SHA-256 mismatch");
        else if (expected == QLatin1String("manifest")) match = QStringLiteral("Unsupported or unsafe update manifest");
        app.exit(!match.isEmpty() && error.contains(match, Qt::CaseInsensitive) ? 0 : 14);
    });
    QTimer::singleShot(0, &updater, &Controller::checkNow);
    QTimer::singleShot(60000, &app, [&] { qCritical() << "Signed update timed out"; app.exit(15); });
    return app.exec();
}
