/*
 * main.cpp - initialization and profile/settings handling
 * Copyright (C) 2001-2003  Justin Karneges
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

#include "main.h"

#ifdef Q_OS_MACOS
#include "CocoaUtilities/CocoaInitializer.h"
#endif
#include "activeprofiles.h"
#include "applicationinfo.h"
#ifdef USE_CRASH
#include "crash.h"
#endif
#include "profiledlg.h"
#include "psiapplication.h"
#include "psicli.h"
#include "psicon.h"
#include "psiiconset.h"
#include "psioptions.h"
#include "qcaproviderpolicy.h"
#include "translationmanager.h"
#include "xmlconsole.h"

#include <QBitmap>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QHashIterator>
#include <QImage>
#include <QLibraryInfo>
#include <QMessageBox>
#include <QProcess>
#include <QSettings>
#include <QTime>
#include <QTimer>
#include <QTranslator>
#include <QtCrypto>
#include <stdlib.h>
#ifdef Q_OS_WIN
#ifdef PSI_WINDOWS_AUTO_UPDATE
#include "update/win/WinShellIdentity.h"
#include <QSaveFile>
#include <QEvent>
#include <QWidget>
#endif
#include <qt_windows.h> // for RegDeleteKey
#endif
#include <time.h>

#ifdef HAVE_X11
extern "C" int XInitThreads(void);
#endif

#ifdef Q_OS_WIN
#define URI_RESTART
#endif

#if defined(Q_OS_WIN) && !defined(_MSC_VER)
// Fix of vulnerability in MS Windows in builds using mingw-w64
// See: https://www.kb.cert.org/vuls/id/307144/
#define PSI_EXPORT_FUNC __declspec(dllexport)
#else
#define PSI_EXPORT_FUNC
#endif

using namespace XMPP;

#ifdef PSI_WINDOWS_AUTO_UPDATE
namespace {
// Native handle recreation (theme/window flags) must retain Shell identity.
// No forced winId(), polling, or changes to transient tool/pop-up windows.
class WindowsShellWindowIdentity final : public QObject
{
public:
    explicit WindowsShellWindowIdentity(std::wstring launcher)
        : launcher_(std::move(launcher)) {}
protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::WinIdChange || event->type() == QEvent::Show) {
            auto* widget = qobject_cast<QWidget*>(watched);
            if (widget && widget->isWindow() && widget->internalWinId()
                && (widget->windowType() == Qt::Window || widget->windowType() == Qt::Dialog)) {
                const auto result = PsiUpdate::setWindowShellIdentity(
                    reinterpret_cast<HWND>(widget->internalWinId()), launcher_);
                if (FAILED(result))
                    qWarning() << "Cannot set Windows Shell window identity:" << Qt::hex << result;
            }
        }
        return false;
    }
private:
    std::wstring launcher_;
};
} // namespace
#endif

/** \mainpage Psi API Documentation
 *
 *    \section intro_sec Indroduction
 *        Let's write an introduction to go here
 *
 *    \section Installation
 *        For installation details, please see the INSTALL file
 *
 *    \section Contact Details
 *        And here we might put our contact details
 */

PsiMain::PsiMain(const QHash<QString, QString> &commandline, QObject *par) : QObject(par), cmdline(commandline)
{
    pcon = nullptr;

    // migrate old (pre 0.11) registry settings...
    QSettings sUser(QSettings::UserScope, "psi-im.org", "Psi");
    lastProfile = sUser.value("last_profile").toString();
    lastLang    = sUser.value("last_lang").toString();
    autoOpen    = sUser.value("auto_open", QVariant(false)).toBool();

    QSettings s(ApplicationInfo::homeDir(ApplicationInfo::ConfigLocation) + "/psirc", QSettings::IniFormat);
    lastProfile = s.value("last_profile", lastProfile).toString();
    lastLang    = s.value("last_lang", lastLang).toString();
    autoOpen    = s.value("auto_open", autoOpen).toBool();
}

PsiMain::~PsiMain() { delete pcon; }

/**
 * \brief Try to use already existing Psi instance to handle given commandline
 * Don't call after useLocalInstance()
 * \returns true if this instance is no longer needed and should terminate
 */
bool PsiMain::useActiveInstance()
{
    if (!autoOpen && cmdline.isEmpty()) {
        return false;
    } else if (!cmdline.contains("help") && !cmdline.contains("version") && !cmdline.contains("choose-profile")
               && ActiveProfiles::instance()->isAnyActive()
               && ((cmdline.contains("profile") && ActiveProfiles::instance()->isActive(cmdline["profile"]))
                   || !cmdline.contains("profile"))) {

        bool raise = true;
        if (cmdline.contains("uri")) {
            ActiveProfiles::instance()->openUri(cmdline.value("profile"), cmdline.value("uri"),
                                                cmdline.value("account"));
            raise = false;
        }
        if (cmdline.contains("status")) {
            ActiveProfiles::instance()->setStatus(cmdline.value("profile"), cmdline.value("status"),
                                                  cmdline.value("status-message"));
            raise = false;
        }
        if (cmdline.contains("receive-next-event")) {
            ActiveProfiles::instance()->recvNextEvent(cmdline.value("profile"));
        }

        if (raise) {
            ActiveProfiles::instance()->raise(cmdline.value("profile"), true);
        }

        if (cmdline.contains("quit")) {
            ActiveProfiles::instance()->quit(cmdline.value("profile"));
        }

        return true;
    } else
        return cmdline.contains("remote");
}

/**
 * \brief Initialize this Psi instance
 */
void PsiMain::useLocalInstance()
{
    if (lastLang.isEmpty()) {
        lastLang = QLocale().name().section('_', 0, 0);
        // printf("guessing locale: [%s]\n", lastLang.latin1());
    }

    TranslationManager::instance()->loadTranslation(lastLang);

    if (cmdline.contains("help")) {
        PsiCli().showHelp();
        QTimer::singleShot(0, this, SLOT(bail()));
    } else if (cmdline.contains("version")) {
        PsiCli().showVersion();
        QTimer::singleShot(0, this, SLOT(bail()));
    } else if (cmdline.contains("choose-profile")) {
        // Select a profile
        QTimer::singleShot(0, this, SLOT(chooseProfile()));
    } else if (cmdline.contains("profile") && profileExists(cmdline["profile"])) {
        // Open profile from commandline
        activeProfile = lastProfile = cmdline["profile"];
        QTimer::singleShot(0, this, SLOT(sessionStart()));
    } else if (autoOpen && !lastProfile.isEmpty() && profileExists(lastProfile)) {
        // Auto-open the last profile
        activeProfile = lastProfile;
        QTimer::singleShot(0, this, SLOT(sessionStart()));
    } else if (!lastProfile.isEmpty() && !getProfilesList().isEmpty()) {
        // Select a profile
        QTimer::singleShot(0, this, SLOT(chooseProfile()));
    } else if (getProfilesList().count() == 1) {
        // Open the (only) profile
        activeProfile = getProfilesList().at(0);
        QTimer::singleShot(0, this, SLOT(sessionStart()));
    } else if (!getProfilesList().isEmpty()) {
        // Select a profile
        QTimer::singleShot(0, this, SLOT(chooseProfile()));
    } else {
        // Create & open the default profile
        if (!profileExists("default") && !profileNew("default")) {
            QMessageBox::critical(nullptr, tr("Error"), tr("There was an error creating the default profile."));
            QTimer::singleShot(0, this, SLOT(bail()));
        } else {
            // options.xml will be created by PsiCon::init
            lastProfile = activeProfile = "default";
            autoOpen                    = true;
            QTimer::singleShot(0, this, SLOT(sessionStart()));
        }
    }
}

void PsiMain::chooseProfile()
{
    if (pcon) {
        delete pcon;
        pcon = nullptr;
    }

    // The profile chooser also handles creating, renaming, and deleting profiles.
    PsiIconset::instance()->loadSystem();

    while (true) {
        std::unique_ptr<ProfileOpenDlg> dialog(
            new ProfileOpenDlg(lastProfile, TranslationManager::instance()->availableTranslations(),
                               TranslationManager::instance()->currentLanguage()));
        dialog->ck_auto->setChecked(autoOpen);

        const int result = dialog->exec();
        // Filesystem changes take effect even when the chooser is closed.
        if (lastProfile != dialog->preferredProfile()) {
            lastProfile = dialog->preferredProfile();
            saveSettings();
        }
        if (result != QDialog::Accepted) {
            emit quit();
            return;
        }

        const QString profile = dialog->selectedProfile();
        if (profile.isEmpty())
            continue;

        if (!ActiveProfiles::instance()->setThisProfile(profile)) {
            QMessageBox mb(
                QMessageBox::Question, CAP(tr("Profile already in use")),
                tr("The \"%1\" profile is already in use.\nWould you like to activate that session now?").arg(profile),
                QMessageBox::Cancel);
            QPushButton *activate = mb.addButton(tr("Activate"), QMessageBox::AcceptRole);
            mb.exec();
            if (mb.clickedButton() == activate) {
                lastProfile = profile;
                autoOpen    = dialog->ck_auto->isChecked();
                saveSettings();
                ActiveProfiles::instance()->raise(profile, true);
                emit quit();
                return;
            }
            continue;
        }

        autoOpen               = dialog->ck_auto->isChecked();
        const QString language = dialog->selectedLanguage();
        if (!language.isEmpty() && language != TranslationManager::instance()->currentLanguage()) {
            TranslationManager::instance()->loadTranslation(language);
            lastLang = TranslationManager::instance()->currentLanguage();
        }

        lastProfile = activeProfile = profile;
        saveSettings();
        sessionStart();
        return;
    }
}

void PsiMain::sessionStart()
{
    if (!ActiveProfiles::instance()->setThisProfile(activeProfile)) { // already running
        if (!ActiveProfiles::instance()->raise(activeProfile, true)) {
            QMessageBox::critical(nullptr, tr("Error"),
                                  tr("Cannot open this profile - it is already running, but not responding"));
        }
        emit quit();
        return;
    }

    // make sure we have clean PsiOptions and PsiIconset
    PsiOptions::reset();
    // get a PsiCon
    pcon = new PsiCon();
    if (!pcon->init()) {
        delete pcon;
        pcon = nullptr;
        emit quit();
        return;
    }
    connect(pcon, SIGNAL(quit(int)), SLOT(sessionQuit(int)));

#ifdef Q_OS_MACOS
    auto *app = static_cast<PsiApplication *>(qApp);
    auto deliverLinks = [app] {
        const auto links = app->takeXmppLinks();
        for (const auto &link : links)
            emit ActiveProfiles::instance()->openUriRequested(link, QString());
    };
    connect(app, &PsiApplication::xmppLinkReceived, pcon, deliverLinks);
    deliverLinks();
#endif

    if (cmdline.contains("uri")) {
        emit ActiveProfiles::instance()->openUriRequested(cmdline.value("uri"), cmdline.take("account"));
        cmdline.remove("uri");
    }
    if (cmdline.contains("status") || cmdline.contains("status-message")) {
        emit ActiveProfiles::instance() -> setStatusRequested(cmdline.value("status"), cmdline.value("status-message"));
        cmdline.remove("status");
        cmdline.remove("status-message");
    }
}

void PsiMain::sessionQuit(int x)
{
    if (x == PsiCon::QuitProgram) {
        QTimer::singleShot(0, this, SLOT(bail()));
    } else if (x == PsiCon::QuitProfile) {
        QTimer::singleShot(0, this, SLOT(chooseProfile()));
    }
}

void PsiMain::bail()
{
    if (pcon) {
        pcon->gracefulDeinit([this]() {
            pcon->deleteLater();
            pcon = nullptr;
            qDebug("graceful deinit finished");
            emit quit();
        });
    } else {
        emit quit();
    }
}

void PsiMain::saveSettings()
{
    QSettings s(ApplicationInfo::homeDir(ApplicationInfo::ConfigLocation) + "/psirc", QSettings::IniFormat);
    s.setValue("last_profile", lastProfile);
    s.setValue("last_lang", lastLang);
    s.setValue("auto_open", autoOpen);
}

#ifdef URI_RESTART
// all printable chars except for space, dash, and double-quote are
//   backslash-escaped.
static QByteArray encodeUri(const QByteArray &in)
{
    QByteArray out;
    for (int n = 0; n < in.size(); ++n) {
        unsigned char c = (unsigned char)in[n];
        if (c == '\\') {
            out += "\\\\";
        } else if (c >= 0x21 && c < 0x7f && c != '-' && c != '\"') {
            out += in[n];
        } else {
            char hex[5];
            std::snprintf(hex, sizeof(hex), "\\x%02x", static_cast<unsigned char>(c));
            out += QByteArray::fromRawData(hex, 4);
        }
    }
    return out;
}

static QString decodeUri(const QString &in)
{
    // note that the input is an 8-bit text encoding which is then escaped,
    //   and the result is a latin1-compatible string.  to decode this, we
    //   need to first unescape back to 8-bit, and then decode the 8-bit
    //   into unicode

    QByteArray dec;
    for (int n = 0; n < in.length(); ++n) {
        if (in[n] == '\\') {
            if (n + 1 < in.length()) {
                ++n;
                if (in[n] == '\\') {
                    dec += '\\';
                } else if (in[n] == 'x') {
                    if (n + 2 < in.length()) {
                        ++n;
                        QString xs = in.mid(n, 2);
                        ++n;
                        bool ok = false;
                        int  x  = xs.toInt(&ok, 16);
                        if (ok) {
                            unsigned char c = (unsigned char)x;
                            dec += c;
                        }
                    }
                }
            }
        } else
            dec += in[n].toLatin1();
    }

    return QString::fromLocal8Bit(dec);
}

// NOTE: this function is called without qapp existing
static int restart_process(int argc, char **argv, const QByteArray &uri)
{
    // FIXME: in the future we should use CreateProcess instead, but for
    //   now it is easier to use qprocess, and it should be safe if
    //   qcoreapp is used instead of qapp which i believe does not read
    //   args
    /*BOOL ret;
    QT_WA(
        ret = CreateProcessW();
    ,
        ret = CreateProcessA();
    )*/

    // re-run ourself, with encoded uri
    QCoreApplication qapp(argc, argv);
    QString          selfExe = QCoreApplication::applicationFilePath();

    // don't use QCoreApplication::arguments(), because that calls
    //   GetCommandLine which is not clipped.  instead, use the provided
    //   argc/argv.
    QStringList args;
    for (int n = 1; n < argc; ++n) {
        args += QString::fromLocal8Bit(argv[n]);
    }

    if (!uri.isEmpty()) {
        args += QString("--encuri=") + QString::fromLatin1(encodeUri(uri));
    }

    if (QProcess::startDetached(selfExe, args)) {
        return 0;
    } else {
        return 1;
    }
}
#endif

QStringList getQtPluginPathEnvVar()
{
    QStringList out;

    QByteArray val = qgetenv("QT_PLUGIN_PATH");
    if (!val.isEmpty()) {
#if defined(Q_OS_WIN) || defined(Q_OS_SYMBIAN)
        QLatin1Char pathSep(';');
#else
        QLatin1Char pathSep(':');
#endif
        QStringList paths = QString::fromLatin1(val).split(pathSep, Qt::SkipEmptyParts);
        for (const QString &path : std::as_const(paths)) {
            QString canonicalPath = QDir(path).canonicalPath();
            if (!canonicalPath.isEmpty() && !out.contains(canonicalPath))
                out += canonicalPath;
        }
    }

    return out;
}

PSI_EXPORT_FUNC int main(int argc, char *argv[])
{
    // If Psi runs as uri handler the commandline might contain
    // almost arbitary network supplied data after the "--uri" argument.
    // To prevent any potentially dangerous options in Psi or
    // Qt to be triggered by this, filter out the uri and any following
    // data as early as possible.  We even filter before qca init, just in
    // case qca ever decides to check commandline arguments in a future
    // version.
    // see http://www.mozilla.org/security/announce/2007/mfsa2007-23.html
    // for how this problem affected firefox on windows.
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    const QString appPath = QFileInfo(QString::fromLocal8Bit(argv[0])).absoluteDir().absolutePath();
#endif

#ifdef PSI_WINDOWS_AUTO_UPDATE
    const auto install = PsiUpdate::versionedInstall();
    if (const int redirected = PsiUpdate::redirectStaleVersion(install); redirected >= 0)
        return redirected;
    if (!install.root.empty())
        SetCurrentProcessExplicitAppUserModelID(PsiUpdate::AppUserModelId);
    const QString probe = qEnvironmentVariable("PSI_UPDATE_PROBE_FILE");
    qunsetenv("PSI_UPDATE_PROBE_FILE");
#endif
    PsiCli cli;

    QHash<QByteArray, QByteArray> cmdline = cli.parse(argc, argv, QList<QByteArray>() << "uri", &argc);

    if (cmdline.contains("account")
        && (cmdline.value("account").trimmed().isEmpty()
            || (!cmdline.contains("uri") && !cmdline.contains("encuri")))) {
        qWarning("--account requires a bare JID and must precede --uri");
        return 1;
    }

    if (cmdline.contains("uri")) {
#ifdef URI_RESTART
        // for windows, we have to restart the process
        return restart_process(argc, argv, cmdline["uri"]);
#else
        // otherwise, it should enough to modify argc/argv
        argv[argc] = nullptr;
#endif
    }

#if (defined(Q_OS_MACOS) || defined(Q_OS_WIN)) && !defined(ALLOW_QT_PLUGINS_DIR)
    // remove qt's own plugin path on these platforms, to enable safe
    //   distribution
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QString defaultPluginPath = QLibraryInfo::location(QLibraryInfo::PluginsPath);
#else
    QString defaultPluginPath = QLibraryInfo::path(QLibraryInfo::PluginsPath);
#endif
#ifdef Q_OS_MACOS
    // macdeployqt's qt.conf points to the bundle's own PlugIns directory.
    const auto bundledPluginPath = QDir(appPath + QStringLiteral("/../PlugIns")).absolutePath();
    if (QDir(bundledPluginPath).exists()) {
        if (QDir(defaultPluginPath).absolutePath() != bundledPluginPath
            && !getQtPluginPathEnvVar().contains(defaultPluginPath))
            QCoreApplication::removeLibraryPath(defaultPluginPath);
        QCoreApplication::addLibraryPath(bundledPluginPath);
    }
#else
    if (!getQtPluginPathEnvVar().contains(defaultPluginPath))
        QCoreApplication::removeLibraryPath(defaultPluginPath);
#endif
#endif

    QCA::Initializer init;

#ifdef Q_OS_MACOS
    CocoaInitializer cocoaInitializer;
#endif

    // it must be initialized first in order for ApplicationInfo::resourcesDir() to work
    qSetMessagePattern("[%{time yyyyMMdd h:mm:ss}] "
                       "%{if-info}I:%{endif}%{if-warning}W:%{endif}%{if-critical}C:%{endif}%{if-fatal}F:%{endif}"
                       "%{message} (%{file}:%{line}, %{function})");
#ifdef Q_OS_WIN
    QCoreApplication::addLibraryPath(appPath);
#endif

#ifdef HAVE_X11
    // GStreamer desktop capture uses Xlib from a worker thread. This must run
    // before Qt opens its X connection, rather than when sharing first starts.
    XInitThreads();
#endif
    PsiApplication app(argc, argv);
#ifdef PSI_WINDOWS_AUTO_UPDATE
    WindowsShellWindowIdentity shellIdentity(PsiUpdate::join(install.root, L"PsiLauncher.exe"));
    if (!install.root.empty())
        app.installEventFilter(&shellIdentity);
#endif
    QApplication::setApplicationName(ApplicationInfo::name());
    QApplication::setApplicationVersion(ApplicationInfo::version());
    QObject diagnosticSession;
    if (!cmdline.contains("help") && !cmdline.contains("version") && !cmdline.contains("remote")
        && !XmlConsole::startCommandLineLogging(&diagnosticSession, cmdline))
        return 1;
    QApplication::addLibraryPath(ApplicationInfo::resourcesDir());
#ifdef Q_OS_WIN
    QApplication::addLibraryPath(QCoreApplication::applicationDirPath() + QStringLiteral("/qtplugins"));
#endif
    QApplication::addLibraryPath(ApplicationInfo::homeDir(ApplicationInfo::DataLocation));
    QApplication::setQuitOnLastWindowClosed(false);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QCoreApplication::setAttribute(Qt::AA_DisableWindowContextHelpButton, true);
#endif

#ifdef Q_OS_MACOS
    QDir dir(QApplication::applicationDirPath());
    dir.cdUp();
    dir.cd("Plugins");
    QApplication::addLibraryPath(dir.absolutePath());
#endif

    // Initialize QCA
    QCA::setProperty("pgp-always-trust", true);
    QCA::KeyStoreManager keystoremgr;
    if (!PsiCrypto::preferNativeProvider())
        QCA::KeyStoreManager::start("qca-ossl");
#ifndef BUNDLED_QCA
    // non-bundled has a bug which causes hard-lock w/o gnupg
    QCA::KeyStoreManager::start("qca-gnupg");
#endif
    if (keystoremgr.isBusy()) {
        // Yes, this is an ugly thing, but it works, and it works fine.
        // If it ain't broke, don't fix it please.
        keystoremgr.waitForBusyFinished();
    }

#ifdef USE_CRASH
    int useCrash = !cmdline.contains("nocrash");

    if (useCrash)
        Crash::registerSigsegvHandler(argv[0]);
#endif

#ifdef PSI_AVATAR_CACHE_BENCHMARK
    if (qEnvironmentVariableIsSet("PSI_AVATAR_CACHE_BENCHMARK")) {
        extern int runAvatarCacheLookupBenchmark();
        return runAvatarCacheLookupBenchmark();
    }
#endif

    // seed the random number generator
    srand(uint(time(nullptr)));

    // dtcp_port = 8000;

    // now when QApplication created and text codecs initiaized we can convert
    // command line arguments to strings
    QHash<QString, QString>               cmdlines;
    QHashIterator<QByteArray, QByteArray> clIt(cmdline);
    while (clIt.hasNext()) {
        clIt.next();
#ifdef URI_RESTART
        if (clIt.key() == "encuri") {
            cmdlines.insert("uri", decodeUri(QString::fromLatin1(clIt.value())));
            continue;
        }
#endif
        cmdlines.insert(QString::fromLocal8Bit(clIt.key().constData()),
                        QString::fromLocal8Bit(clIt.value().constData()));
    }

    PsiMain *psi = new PsiMain(cmdlines);
    // check if we want to remote-control other psi instance
    if (psi->useActiveInstance()) {
        delete psi;
        return 0;
    }

    // if(link_test)
    //    printf("Link test enabled\n");

    // silly winsock workaround
    // QSocketDevice *d = new QSocketDevice;
    // delete d;

    // Initialize translations
    TranslationManager::instance();

    // need SHA1 for Iconset sound
    // if(!QCA::isSupported(QCA::CAP_SHA1))
    //    QCA::insertProvider(XMPP::createProviderHash());

    QObject::connect(psi, &PsiMain::quit, &app, &PsiApplication::quit, Qt::QueuedConnection);
    psi->useLocalInstance();
#ifdef PSI_WINDOWS_AUTO_UPDATE
    if (!install.root.empty() && !probe.isEmpty()) {
        const QDir staging(QString::fromStdWString(PsiUpdate::join(install.root, L"staging")));
        const QFileInfo marker(probe);
        if (QDir(marker.absolutePath()) == staging
            && marker.fileName().startsWith(QStringLiteral("startup-"))
            && marker.fileName().endsWith(QStringLiteral(".ok"))) {
            QTimer::singleShot(60000, &app, [probe] {
                QSaveFile file(probe);
                if (file.open(QIODevice::WriteOnly)) {
                    file.write("healthy\n");
                    file.commit();
                }
            });
        }
    }
#endif
    int returnValue = QCoreApplication::exec();
    delete psi;

    return returnValue;
}

#ifdef QCA_STATIC
#include <QtPlugin>
#ifdef Q_OS_WIN
Q_IMPORT_PLUGIN(qca_wincrypto)
#else
Q_IMPORT_PLUGIN(qca_ossl)
#endif
#endif

// #if defined(Q_OS_WIN) && defined(QT_STATICPLUGIN)
//     Q_IMPORT_PLUGIN(qjpeg)
//     Q_IMPORT_PLUGIN(qgif)
// #endif
