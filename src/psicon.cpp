/*
 * psicon.cpp - core of Psi
 * Copyright (C) 2001-2002  Justin Karneges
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

#include "psicon.h"
#include "forwardselection.h"
#include "forwardbatch.h"
#include <QLabel>
#include "psiencryptioncontroller.h"
#include <QProgressDialog>
#include "fileutil.h"
#include <QPlainTextEdit>
#include <iris/xmpp_client.h>
#include <iris/xmpp_status.h>
#include <QSharedPointer>

#ifdef PSI_WINDOWS_AUTO_UPDATE
#include "update/WindowsUpdateController.h"
#endif
#include "accountadddlg.h"
#include "accountmanagedlg.h"
#include "accountmodifydlg.h"
#include "accountregdlg.h"
#include "accountscombobox.h"
#include "activeprofiles.h"
#include "filedatabase.h"
#include "alerticon.h"
#include "alertmanager.h"
#include "anim.h"
#include "applicationinfo.h"
#include "avcall/avcall.h"
#include "avcall/calldlg.h"
#include "avcall/mediadevices.h"
#include "bosskey.h"
#include "chatdlg.h"
#include "common.h"
#include "contactupdatesmanager.h"
#include "dbus.h"
#include "desktoputil.h"
#include "edbsqlite.h"
#include "eventdlg.h"
#include "globalshortcut/globalshortcutmanager.h"
#ifdef GROUPCHAT
#include "groupchatdlg.h"
#endif
#include "iconselect.h"
#include "idle/idle.h"
#include "iris/jingle-s5b.h"
#include "iris/processquit.h"
#include "iris/tcpportreserver.h"
#include "jidutil.h"
#include "mainwin.h"
#include "networkaccessmanager.h"
#include "options/opt_toolbars.h"
#include "options/optionsdlg.h"
#include "widgets/MediaViewer.h"
#ifdef HAVE_PGPUTIL
#include "pgputil.h"
#endif
#include "popupmanager.h"
#include "proxy.h"
#include "psiaccount.h"
#include "psiactionlist.h"
#include "psicapsregsitry.h"
#include "psicontact.h"
#include "psicontactlist.h"
#include "psievent.h"
#include "psiiconset.h"
#include "psirosterwidget.h"
#ifdef PSIMNG
#include "psimng.h"
#endif
#include "iris/s5b.h"
#include "nativechattheme.h"
#include "psioptions.h"
#include "uriaccount.h"
#include "psirichtext.h"
#include "psithememanager.h"
#include "psitoolbar.h"
#include "shortcutmanager.h"
#include "spellchecker/spellchecker.h"
#include "statusdlg.h"
#include "systemwatch/systemwatch.h"
#include "tabbablewidget.h"
#include "tabdlg.h"
#include "tabmanager.h"
#include "tunecontrollermanager.h"
#include "urlobject.h"
#include "userlist.h"
#ifdef HAVE_WEBSERVER
#include "webserver.h"
#endif
#include "xmlconsole.h"
#include "iris/xmpp_caps.h"
#include "iris/xmpp_xmlcommon.h"
#ifdef WHITEBOARDING
#include "whiteboarding/wbmanager.h"
#include <iris/jingle-session.h>
#include <iris/xmpp-im/jingle-sxe.h>
#endif
#ifdef FILETRANSFER
#include "filetransdlg.h"
#include "iris/filetransfer.h"
#include "multifiletransferdlg.h"
#endif
#ifdef PSI_PLUGINS
#include "filesharingmanager.h"
#include "filesharingproxy.h"
#include "pluginmanager.h"
#endif
#ifdef HAVE_SPARKLE
#include "AutoUpdater/SparkleAutoUpdater.h"
#endif
#ifdef Q_OS_MACOS
#include "mac_dock/mac_dock.h"
#endif

#include <QApplication>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QImage>
#include <QImageReader>
#include <QList>
#include <QMenuBar>
#include <QMessageBox>
#include <QNetworkReply>
#include <QPixmap>
#include <QPixmapCache>
#include <QPointer>
#include <QSessionManager>

static const char *tunePublishOptionPath          = "options.extended-presence.tune.publish";
static const char *tuneUrlFilterOptionPath        = "options.extended-presence.tune.url-filter";
static const char *tuneTitleFilterOptionPath      = "options.extended-presence.tune.title-filter";
static const char *tuneControllerFilterOptionPath = "options.extended-presence.tune.controller-filter";

//----------------------------------------------------------------------------
// PsiConObject
//----------------------------------------------------------------------------
class PsiConObject : public QObject {
    Q_OBJECT
public:
    PsiConObject(QObject *parent) : QObject(parent)
    {
        QDir p(ApplicationInfo::homeDir(ApplicationInfo::CacheLocation));
        QDir v(ApplicationInfo::homeDir(ApplicationInfo::CacheLocation) + "/tmp-sounds");
        if (!v.exists())
            p.mkdir("tmp-sounds");
        Iconset::setSoundPrefs(v.absolutePath(), this, SLOT(playSound(QString)));
        connect(URLObject::getInstance(), SIGNAL(openURL(QString)), SLOT(openURL(QString)));
    }

    ~PsiConObject()
    {
        // removing temp dirs
        [[maybe_unused]] QDir p(ApplicationInfo::homeDir(ApplicationInfo::CacheLocation));
        QDir                  v(ApplicationInfo::homeDir(ApplicationInfo::CacheLocation) + "/tmp-sounds");
        folderRemove(v);
    }

public slots:
    void playSound(QString file)
    {
        if (file.isEmpty() || !PsiOptions::instance()->getOption("options.ui.notifications.sounds.enable").toBool())
            return;

        soundPlay(file);
    }

    void openURL(QString url) { DesktopUtil::openUrl(url); }

private:
    // ripped from profiles.cpp
    bool folderRemove(const QDir &_d)
    {
        QDir d = _d;

        QStringList entries = d.entryList();
        for (QStringList::Iterator it = entries.begin(); it != entries.end(); ++it) {
            if (*it == "." || *it == "..")
                continue;
            QFileInfo info(d, *it);
            if (info.isDir()) {
                if (!folderRemove(QDir(info.filePath())))
                    return false;
            } else {
                // printf("deleting [%s]\n", info.filePath().latin1());
                d.remove(info.fileName());
            }
        }
        QString name = d.dirName();
        if (!d.cdUp())
            return false;
        // printf("removing folder [%s]\n", d.filePath(name).latin1());
        d.rmdir(name);

        return true;
    }
};

//----------------------------------------------------------------------------
// PsiCon::Private
//----------------------------------------------------------------------------

struct item_dialog {
    QWidget *widget;
    QString  className;
};

class PsiCon::Private : public QObject {
    Q_OBJECT
public:
    Private(PsiCon *parent) : QObject(parent), psi(parent), alertManager(parent) { }

    ~Private()
    {
        if (iconSelect)
            delete iconSelect;
    }

    void saveProfile(UserAccountList acc)
    {
        // clear it
        accountTree.removeOption("accounts", true);
        // save accounts with known base
        QSet<QString> cbases;
        QStringList   order;
        for (UserAccount ua : acc) {
            if (!ua.optionsBase.isEmpty()) {
                ua.toOptions(&accountTree);
                cbases += ua.optionsBase;
            }
            order.append(ua.id);
        }
        // save new accounts
        int idx = 0;
        for (UserAccount ua : acc) {
            if (ua.optionsBase.isEmpty()) {
                QString base;
                do {
                    base = "accounts.a" + QString::number(idx++);
                } while (cbases.contains(base));
                cbases += base;
                ua.toOptions(&accountTree, base);
            }
        }
        accountTree.setOption("order", order);
        QFile accountsFile(pathToProfile(activeProfile, ApplicationInfo::ConfigLocation) + "/accounts.xml");
        accountTree.saveOptions(accountsFile.fileName(), "accounts", ApplicationInfo::optionsNS(),
                                ApplicationInfo::version());
        ;
    }

    std::pair<PsiAccount *, QString> uriToShareSource(const QString &path)
    {
        auto pathParts = QStringView { path }.mid(sizeof("/psi/account")).split('/');
        if (pathParts.size() < 3 || pathParts[1] != QLatin1String("sharedfile")
            || pathParts[2].isEmpty()) // <acoount_uuid>/sharedfile/<file_hash>
            return { nullptr, QString() };

        for (PsiAccount *account : contactList->enabledAccounts()) {
            if (!account->isActive() || account->id() != pathParts[0])
                continue;

            return { account, pathParts[2].toString() };
        }
        return { nullptr, QString() };
    }

public slots:
    void updateIconSelect()
    {
        Iconset iss;
        for (const Iconset &iconset : std::as_const(PsiIconset::instance()->emoticons)) {
            iss += iconset;
        }

        iconSelect->setIconset(iss);
        QPixmapCache::clear();
    }

public:
    PsiCon               *psi         = nullptr;
    PsiContactList       *contactList = nullptr;
    OptionsMigration      optionsMigration;
    OptionsTree           accountTree;
    MainWin              *mainwin = nullptr;
    Idle                  idle;
    QList<item_dialog *>  dialogList;
    int                   eventId = 0;
    QStringList           recentNodeList; // FIXME move this to options system?
    EDB                  *edb                = nullptr;
    TcpPortReserver      *tcpPortReserver    = nullptr;
    IconSelectPopup      *iconSelect         = nullptr;
    NetworkAccessManager *nam                = nullptr;
    FileSharingManager   *fileSharingManager = nullptr;
    PsiThemeManager      *themeManager       = nullptr;
#ifdef HAVE_WEBSERVER
    WebServer *webServer = nullptr;
#endif
#ifdef FILETRANSFER
    FileTransDlg *ftwin = nullptr;
#endif
    PsiActionList *actionList = nullptr;
    // GlobalAccelManager *globalAccelManager;
    TuneControllerManager *tuneManager          = nullptr;
    QMenuBar              *defaultMenuBar       = nullptr;
    TabManager            *tabManager           = nullptr;
    bool                   quitting             = false;
    bool                   wakeupPending        = false;
    QTimer                *updatedAccountTimer_ = nullptr;
#ifdef HAVE_SPARKLE
    AutoUpdater           *autoUpdater          = nullptr;
#endif
    AlertManager           alertManager;
    BossKey               *bossKey         = nullptr;
    PopupManager          *popupManager    = nullptr;
    quint16                byteStreamsPort = 0;
    QString                externalByteStreamsAddress;

    struct IdleSettings {
        IdleSettings() = default;

        void update()
        {
            PsiOptions *o     = PsiOptions::instance();
            useOffline        = o->getOption("options.status.auto-away.use-offline").toBool();
            useNotAvailable   = o->getOption("options.status.auto-away.use-not-availible").toBool();
            useAway           = o->getOption("options.status.auto-away.use-away").toBool();
            offlineAfter      = o->getOption("options.status.auto-away.offline-after").toInt();
            notAvailableAfter = o->getOption("options.status.auto-away.not-availible-after").toInt();
            awayAfter         = o->getOption("options.status.auto-away.away-after").toInt();
            menuXA            = o->getOption("options.ui.menu.status.xa").toBool();
            useIdleServer     = o->getOption("options.service-discovery.last-activity").toBool();
        }

        bool useOffline = false, useNotAvailable = false, useAway = false, menuXA = false;
        int  offlineAfter = 0, notAvailableAfter = 0, awayAfter = 0;
        int  secondsIdle   = 0;
        bool useIdleServer = false;
    };

    IdleSettings idleSettings_;
};

//----------------------------------------------------------------------------
// PsiCon
//----------------------------------------------------------------------------

PsiCon::PsiCon() : QObject(nullptr)
{
    // pdb(DEBUG_JABCON, QString("%1 v%2\n By Justin Karneges\n
    // justin@karneges.com\n\n").arg(PROG_NAME).arg(PROG_VERSION));
    d             = new Private(this);
    d->tabManager = new TabManager(this);
    connect(QCoreApplication::instance(), SIGNAL(aboutToQuit()), SLOT(aboutToQuit()));
    connect(ProcessQuit::instance(), SIGNAL(quit()), SLOT(aboutToQuit()));

    d->defaultMenuBar = new QMenuBar(nullptr);

    auto *pcr = new PsiCapsRegistry(ApplicationInfo::homeDir(ApplicationInfo::CacheLocation)
                                       + QStringLiteral("/caps.xml"),
                                   this);
    XMPP::CapsRegistry::setInstance(pcr);
    pcr->load();
}

PsiCon::~PsiCon()
{
#ifdef PSI_WINDOWS_AUTO_UPDATE
    delete findChild<PsiUpdater::WindowsUpdateController*>();
#endif
    deinit();

#ifdef HAVE_SPARKLE
    delete d->autoUpdater;
#endif
    delete d->actionList;
    delete d->edb;
    delete d->defaultMenuBar;
    delete d->tabManager;
    delete d->popupManager;
    delete d;
}

bool PsiCon::init()
{
    // check active profiles
    if (!ActiveProfiles::instance()->setThisProfile(activeProfile))
        return false;
    MediaDevices::installAudioHooks();

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    qApp->setFallbackSessionManagementEnabled(false);
#endif
    connect(qApp, SIGNAL(commitDataRequest(QSessionManager &)), SLOT(forceSavePreferences(QSessionManager &)));

#ifdef HAVE_PGPUTIL
    // PGP initialization (needs to be before any gpg usage!)
    PGPUtil::instance();
#endif

    if (QGuiApplication::desktopFileName().isEmpty()) {
        QGuiApplication::setDesktopFileName(ApplicationInfo::desktopFileBaseName());
    }

    d->contactList = new PsiContactList(this);

    connect(d->contactList, &PsiContactList::accountAdded, this, &PsiCon::accountAdded);
    connect(d->contactList, &PsiContactList::accountRemoved, this, &PsiCon::accountRemoved);
    connect(d->contactList, SIGNAL(accountCountChanged()), SIGNAL(accountCountChanged()));
    connect(d->contactList, SIGNAL(accountActivityChanged()), SIGNAL(accountActivityChanged()));
    connect(d->contactList, SIGNAL(saveAccounts()), SLOT(saveAccounts()));
    connect(d->contactList, SIGNAL(queueChanged()), SLOT(queueChanged()));

    d->updatedAccountTimer_ = new QTimer(this);
    d->updatedAccountTimer_->setSingleShot(true);
    d->updatedAccountTimer_->setInterval(1000);
    connect(d->updatedAccountTimer_, SIGNAL(timeout()), SLOT(saveAccounts()));

    QString oldConfig = pathToProfileConfig(activeProfile);
    if (QFile::exists(oldConfig)) {
        QMessageBox::warning(d->mainwin, tr("Migration is impossible"),
                             tr("Found no more supported configuration file from some very old version:\n%1\n\n"
                                "Migration is possible with Psi-0.15")
                                 .arg(oldConfig));
    }

    // advanced widget
    GAdvancedWidget::setStickEnabled(false);   // until this is bugless
    GAdvancedWidget::setStickToWindows(false); // again
    GAdvancedWidget::setStickAt(5);

    PsiRichText::setAllowedImageDirs(QStringList() << ApplicationInfo::resourcesDir()
                                                   << ApplicationInfo::homeDir(ApplicationInfo::CacheLocation));

    // To allow us to upgrade from old hardcoded options gracefully, be careful about the order here
    PsiOptions *options = PsiOptions::instance();
    // load the system-wide defaults, if they exist
    QString systemDefaults = ApplicationInfo::resourcesDir();
    systemDefaults += "/options-default.xml";
    // qWarning(qPrintable(QString("Loading system defaults from %1").arg(systemDefaults)));
    options->load(systemDefaults);

    if (!PsiOptions::exists(optionsFile())) {
        if (!options->newProfile()) {
            qWarning("ERROR: Failed to new profile default options");
        }
    }

    // load the new profile
    options->load(optionsFile());
    XmlConsole::startProfileLogging(this);
    // Save every time an option is changed
    options->autoSave(true, optionsFile());

    // just set a dummy option to trigger saving
    options->setOption("trigger-save", false);
    options->setOption("trigger-save", true);

    // do some late migration work
    d->optionsMigration.lateMigration();

#ifdef USE_PEP
    // Create the tune controller
    d->tuneManager = new TuneControllerManager();
#endif

    // Auto updater initialization
#ifdef PSI_WINDOWS_AUTO_UPDATE
    auto* updater = new PsiUpdater::WindowsUpdateController(
        [] { return PsiOptions::instance()->getOption(
                    QStringLiteral("options.auto-update.check-on-startup")).toBool(); },
        [] { return activeProfile; }, this,
        [] { return PsiOptions::instance()->getOption(QStringLiteral("options.auto-update.download")).toBool(); });
    connect(updater, &PsiUpdater::WindowsUpdateController::restartRequested, this, &PsiCon::closeProgram);
#endif
#ifdef HAVE_SPARKLE
    d->autoUpdater = new SparkleAutoUpdater(ApplicationInfo::getAppCastURL());
    if (options->getOption("options.auto-update.check-on-startup").toBool()) {
        d->autoUpdater->checkForUpdates();
    }
#endif

    // calculate the small font size
    const int minimumFontSize = 7;
    common_smallFontSize      = qApp->font().pointSize();
    common_smallFontSize -= 2;
    if (common_smallFontSize < minimumFontSize)
        common_smallFontSize = minimumFontSize;
    FancyLabel::setSmallFontSize(common_smallFontSize);

    QFile accountsFile(pathToProfile(activeProfile, ApplicationInfo::ConfigLocation) + "/accounts.xml");
    bool  accountMigration = false;
    if (!accountsFile.exists()) {
        accountMigration = true;
        int idx          = 0;
        for (UserAccount a : std::as_const(d->optionsMigration.accMigration)) {
            QString base = "accounts.a" + QString::number(idx++);
            a.toOptions(&d->accountTree, base);
        }
    } else {
        d->accountTree.loadOptions(accountsFile.fileName(), "accounts", ApplicationInfo::optionsNS());
    }

    // proxy
    QNetworkProxyFactory::setUseSystemConfiguration(false); // we have qca-based own implementation
    ProxyManager *proxy = ProxyManager::instance();
    proxy->init(&d->accountTree);
    if (accountMigration)
        proxy->migrateItemList(d->optionsMigration.proxyMigration);
    connect(proxy, SIGNAL(settingsChanged()), SLOT(proxy_settingsChanged()));

    connect(options, &PsiOptions::optionChanged, this, &PsiCon::optionChanged);

    contactUpdatesManager_ = new ContactUpdatesManager(this);

    QDir profileDir(pathToProfile(activeProfile, ApplicationInfo::DataLocation));
    profileDir.rmdir("info"); // remove unused dir

    // first thing, try to load the iconset
    bool result = true;
    if (!PsiIconset::instance()->loadAll()) {
        // LEGOPTS.iconset = "stellar";
        // if(!is.load(LEGOPTS.iconset)) {
        QMessageBox::critical(nullptr, tr("Error"),
                              tr("Unable to load iconset!  Please make sure Psi is properly installed."));
        result = false;
        //}
    }

    d->iconSelect = new IconSelectPopup(nullptr);
    d->iconSelect->setEmojiSortingEnabled(true);
    connect(PsiIconset::instance(), SIGNAL(emoticonsChanged()), d, SLOT(updateIconSelect()));
    d->updateIconSelect();
    const auto rankingKey = QStringLiteral("options.ui.emoticons.ranking");
    d->iconSelect->restoreRanking(options->getOption(rankingKey).toString().toUtf8(),
        options->getOption("options.ui.emoticons.recent", QStringList()).toStringList());
    const auto saveRanking = [this, rankingKey] {
        PsiOptions::instance()->setOption(rankingKey, QString::fromUtf8(d->iconSelect->rankingData()));
    };
    saveRanking();
    connect(d->iconSelect, &IconSelectPopup::rankingChanged, this, saveRanking);

    const QString css = options->getOption("options.ui.chat.css").toString();
    if (!css.isEmpty())
        d->iconSelect->setStyleSheet(css);

    d->nam = new NetworkAccessManager(this);
    updateNAMOptions();
    d->fileSharingManager = new FileSharingManager(this);
#ifdef HAVE_WEBSERVER
    d->webServer = new WebServer(this);
    d->webServer->route("/psi/account",
                        [this](qhttp::server::QHttpRequest *req, qhttp::server::QHttpResponse *res) -> bool {
                            if (req->method() != qhttp::EHTTP_GET)
                                return false;
                            PsiAccount *acc;
                            QString     id;
                            std::tie(acc, id) = d->uriToShareSource(req->url().path());
                            if (!acc)
                                return false;
                            FileSharingProxy::proxify(acc, id, req, res);
                            return true;
                        });
#endif
    d->nam->route("/psi/account/", [this](const QNetworkRequest &req) -> QNetworkReply * {
        PsiAccount *acc;
        QString     id;
        std::tie(acc, id) = d->uriToShareSource(req.url().path());
        if (id.isNull() || !acc)
            return nullptr;
        return FileSharingProxy::proxify(acc, id, req);
    });

    d->themeManager = new PsiThemeManager(this);
    d->themeManager->registerProvider(new NativeChatViewThemeProvider(this, false), true);
    d->themeManager->registerProvider(new NativeChatViewThemeProvider(this, true), true);

    const auto reportThemeError = [this]() {
        QMessageBox::critical(nullptr, tr("Error"),
                              tr("Unable to load \"%1\" theme! Please make sure Psi is properly installed.")
                                  .arg(d->themeManager->failedId()));
    };
    auto themeLoadResult = d->themeManager->loadAll();
    if (themeLoadResult == PsiThemeProvider::LoadFailure) {
        reportThemeError();
        result = false;
    }
    if (themeLoadResult == PsiThemeProvider::LoadInProgress) {
        connect(d->themeManager, &PsiThemeManager::currentLoadFailed, this, [this, reportThemeError]() {
            reportThemeError();
            closeProgram();
        });
    }

    if (!d->actionList)
        d->actionList = new PsiActionList(this);

    PsiConObject *psiConObject = new PsiConObject(this);

    Anim::setMainThread(QThread::currentThread());

    // setup the main window
    d->mainwin = new MainWin(options->getOption("options.ui.contactlist.always-on-top").toBool(),
                             (options->getOption("options.ui.systemtray.enable").toBool()
                              && options->getOption("options.contactlist.use-toolwindow").toBool()),
                             this);
    d->mainwin->setUseDock(options->getOption("options.ui.systemtray.enable").toBool());
    d->bossKey = new BossKey(d->mainwin);

    Q_UNUSED(psiConObject);

    connect(d->mainwin, SIGNAL(closeProgram()), SLOT(closeProgram()));
    connect(d->mainwin, SIGNAL(changeProfile()), SLOT(changeProfile()));
    connect(d->mainwin, SIGNAL(statusChanged(XMPP::Status::Type)), SLOT(statusMenuChanged(XMPP::Status::Type)));
    connect(d->mainwin, SIGNAL(statusMessageChanged(QString)), SLOT(setStatusMessage(QString)));
    connect(d->mainwin, SIGNAL(doOptions()), SLOT(doOptions()));
    connect(d->mainwin, SIGNAL(doToolbars()), SLOT(doToolbars()));
    connect(d->mainwin, SIGNAL(doAccounts()), SLOT(doAccounts()));
    connect(d->mainwin, SIGNAL(doFileTransDlg()), SLOT(doFileTransDlg()));
    connect(d->mainwin, SIGNAL(recvNextEvent()), SLOT(recvNextEvent()));
    connect(this, SIGNAL(emitOptionsUpdate()), d->mainwin, SLOT(optionsUpdate()));

    d->mainwin->setGeometryOptionPath("options.ui.contactlist.saved-window-geometry");

    if (result
        && !(options->getOption("options.ui.systemtray.enable").toBool()
             && options->getOption("options.contactlist.hide-on-start").toBool())) {
        d->mainwin->show();
    }

    connect(&d->idle, &Idle::secondsIdle, this, &PsiCon::secondsIdle);
    connect(&d->idle, &Idle::idleUnavailable, this, [this] { d->idleSettings_.secondsIdle = 0; });

    // PopupDurationsManager
    d->popupManager = new PopupManager(this);

    // incoming bytestreams address
    int bsPort = PsiOptions::instance()->getOption(QString::fromLatin1("options.p2p.bytestreams.listen-port")).toInt();
    if (bsPort > 0 && bsPort < 65536) {
        d->byteStreamsPort = quint16(bsPort);
    }
    d->externalByteStreamsAddress
        = PsiOptions::instance()->getOption("options.p2p.bytestreams.external-address").toString();

    // general purpose tcp port reserver
    d->tcpPortReserver = new TcpPortReserver;
    connect(d->tcpPortReserver, &TcpPortReserver::newDiscoverer, this, [this](TcpPortDiscoverer *tpd) {
        // add external
        if (d->externalByteStreamsAddress.isEmpty() || d->byteStreamsPort) {
            return;
        }
        if (!tpd->setExternalHost(d->externalByteStreamsAddress, d->byteStreamsPort, QHostAddress(QHostAddress::Any),
                                  d->byteStreamsPort)) {
            QMessageBox::warning(nullptr, tr("Warning"),
                                 tr("Unable to bind to port %1 for Data Transfer.\n"
                                    "This may mean you are already running another instance of Psi. "
                                    "You may experience problems sending and/or receiving files.")
                                     .arg(d->byteStreamsPort));
        }
    });

    d->tcpPortReserver->registerScope(QString::fromLatin1("s5b"), new S5BServersProducer);

    // Connect to the system monitor
    SystemWatch *sw = SystemWatch::instance();
    connect(sw, SIGNAL(sleep()), this, SLOT(doSleep()));
    connect(sw, SIGNAL(wakeup()), this, SLOT(doWakeup()));

#ifdef PSI_PLUGINS
    // Plugin Manager
    connect(PluginManager::instance(), &PluginManager::pluginEnabled, this,
            [this](const QString &) { slotApplyOptions(); });
    PluginManager::instance()->initNewSession(this);
#endif

    // Global shortcuts
    setShortcuts();

    // load accounts
    {
        QList<UserAccount> accs;
        QStringList        bases = d->accountTree.getChildOptionNames("accounts", true, true);
        for (const QString &base : std::as_const(bases)) {
            UserAccount ua;
            ua.fromOptions(&d->accountTree, base);
            accs += ua;
        }
        QStringList order = d->accountTree.getOption("order", QStringList()).toStringList();
        int         start = 0;
        for (const QString &id : std::as_const(order)) {
            for (int i = start; i < accs.size(); ++i) {
                if (accs[i].id == id) {
                    accs.move(i, start);
                    start++;
                    break;
                }
            }
        }

        // Disable accounts if necessary, and overwrite locked properties
        bool    single = options->getOption("options.ui.account.single").toBool();
        QString domain = options->getOption("options.account.domain").toString();
        if (single || !domain.isEmpty()) {
            bool haveEnabled = false;
            for (UserAccountList::Iterator it = accs.begin(); it != accs.end(); ++it) {
                if (it->type == UserAccount::Type::Serverless)
                    continue;
                // With single accounts, only modify the first account
                if (single) {
                    if (!haveEnabled) {
                        haveEnabled = it->opt_enabled;
                        if (it->opt_enabled) {
                            if (!domain.isEmpty())
                                it->jid = JIDUtil::accountFromString(Jid(it->jid).node()).bare();
                        }
                    } else
                        it->opt_enabled = false;
                } else {
                    // Overwirte locked properties
                    if (!domain.isEmpty())
                        it->jid = JIDUtil::accountFromString(Jid(it->jid).node()).bare();
                }
            }
        }

        d->contactList->loadAccounts(accs);
    }

    checkAccountsEmpty();

    d->fileSharingManager->importLegacyCatalog(d->contactList->accounts());

    // These lived above the profile. Bits of Binary are only a cache of what peers can send again.
    const auto profiles = getProfilesList();
    FileDatabase::retireLegacyDirectory(ApplicationInfo::homeDir(ApplicationInfo::DataLocation)
                                            + QStringLiteral("/shares"),
                                        profiles, { QString(), QStringLiteral("publications") });
    FileDatabase::retireLegacyDirectory(ApplicationInfo::homeDir(ApplicationInfo::CacheLocation)
                                            + QStringLiteral("/avatars"),
                                        profiles);
    QDir(ApplicationInfo::homeDir(ApplicationInfo::CacheLocation) + QStringLiteral("/bob")).removeRecursively();

    // History belongs to the profile, including when every account starts
    // disabled. An account enabled/created later must be able to open a chat.
    {
        EDBSqLite *edb = new EDBSqLite(this);
        d->edb         = edb;
        if (!edb->init())
            return false;
        d->fileSharingManager->followHistory(edb);
        emit historyReady();
        connect(edb, &EDB::localMessagesDeleted, this,
                [this](const QString &owner, const QString &peer, const HistoryArchive::LocalDeletionResult &changes) {
                    if (auto *account = d->contactList->getAccount(owner))
                        account->forgetLocallyDeletedEvents(peer, changes.incomingIds, changes.outgoingIds);
                });
    }

#ifdef USE_DBUS
    addPsiConAdapter(this);
#endif

    connect(ActiveProfiles::instance(), SIGNAL(setStatusRequested(const QString &, const QString &)),
            SLOT(setStatusFromCommandline(const QString &, const QString &)));
    connect(ActiveProfiles::instance(), &ActiveProfiles::openUriRequested, this, &PsiCon::openUriFromCommandLine,
            Qt::QueuedConnection);
    connect(ActiveProfiles::instance(), SIGNAL(raiseRequested()), SLOT(raiseMainwin()));
    connect(ActiveProfiles::instance(), SIGNAL(quitRequested()), SLOT(closeProgram()));

    DesktopUtil::setUrlHandler("xmpp", this, "openUri");
    DesktopUtil::setUrlHandler("x-psi-atstyle", this, "openAtStyleUri");

#ifdef USE_PEP
    optionChanged(tuneControllerFilterOptionPath);
    optionChanged(tuneUrlFilterOptionPath);
#endif

    // init spellchecker
    optionChanged("options.ui.spell-check.langs");

    MediaViewer::setSizePersistence(
        [] { return PsiOptions::instance()->getOption("options.ui.save.image-viewer-size").toSize(); },
        [](const QSize &size) { PsiOptions::instance()->setOption("options.ui.save.image-viewer-size", size); });
    MediaViewer::setSavePathPersistence(
        [] { return PsiOptions::instance()->getOption("options.ui.save.image-viewer-save-path").toString(); },
        [](const QString &path) { PsiOptions::instance()->setOption("options.ui.save.image-viewer-save-path", path); });
    MediaViewer::setFilterPersistence(
        [] {
            auto *options = PsiOptions::instance();
            return MediaFilter {
                options->getOption("options.ui.save.media-viewer-types",
                                   int(MediaFilter::Images | MediaFilter::Videos)).toInt(),
                options->getOption("options.ui.save.media-viewer-availability",
                                   int(MediaFilter::Complete | MediaFilter::Partial)).toInt()
            };
        },
        [](MediaFilter filter) {
            auto *options = PsiOptions::instance();
            options->setOption("options.ui.save.media-viewer-types", filter.types);
            options->setOption("options.ui.save.media-viewer-availability", filter.availability);
        });

    // try autologin if needed
    for (PsiAccount *account : d->contactList->accounts()) {
        account->autoLogin();
    }
    if (d->contactList->defaultAccount())
        emit statusMessageChanged(d->contactList->defaultAccount()->status().status());

    return result;
}

bool PsiCon::haveAutoUpdater() const
{
#ifdef PSI_WINDOWS_AUTO_UPDATE
    if (auto* updater = findChild<PsiUpdater::WindowsUpdateController*>())
        return updater->state() != PsiUpdater::WindowsUpdateController::State::Unavailable;
#endif
#ifdef HAVE_SPARKLE
    return d->autoUpdater != nullptr;
#else
    return false;
#endif
}

void PsiCon::updateStatusPresets() { emit statusPresetsChanged(); }

void PsiCon::deinit()
{
    // this deletes all dialogs except for mainwin
    deleteAllDialogs();

#ifdef HAVE_WEBSERVER
    delete d->webServer;
    d->webServer = nullptr;
#endif

    d->idle.stop();

    // shut down all accounts
    UserAccountList acc;
    if (d->contactList) {
        acc = d->contactList->getUserAccountList();
        delete d->contactList; // also deletes all accounts
        d->contactList = nullptr;
    }

    // Accounts and their encryption providers may still need theme icons while
    // they are being destroyed, so the theme manager must outlive them.
    delete d->themeManager;
    d->themeManager = nullptr;
    d->nam->releaseHandlers();

    delete d->tcpPortReserver;

#ifdef FILETRANSFER
    delete d->ftwin;
    d->ftwin = nullptr;
#endif

    if (d->mainwin) {
        delete d->mainwin;
        d->mainwin = nullptr;
    }

    // TuneController
    delete d->tuneManager;

    // save profile
    d->saveProfile(acc);
#ifdef PSI_PLUGINS
    PluginManager::instance()->unloadAllPlugins();
#endif
    GlobalShortcutManager::clear();

    DesktopUtil::unsetUrlHandler("xmpp");
    DesktopUtil::unsetUrlHandler("x-psi-atstyle");
}

// will gracefully finish all network activity and other async stuff
void PsiCon::gracefulDeinit(std::function<void()> callback)
{
    qDebug("graceful deinit");
    if (d->contactList) {
        connect(d->contactList, &PsiContactList::gracefulDeinitFinished, this, callback);
        d->contactList->gracefulDeinit();
    } else {
        callback();
    }
}

void PsiCon::setShortcuts()
{
    // FIX-ME: GlobalShortcutManager::clear() is one big hack,
    // but people wanted to change global hotkeys without restarting in 0.11
    GlobalShortcutManager::clear();
    ShortcutManager::connect("global.event", this, SLOT(recvNextEvent()));
    ShortcutManager::connect("global.toggle-visibility", d->mainwin, SLOT(toggleVisible()));
    ShortcutManager::connect("global.bring-to-front", d->mainwin, SLOT(trayShow()));
    ShortcutManager::connect("global.new-blank-message", d->mainwin, SLOT(doNewBlankMessage()));
    ShortcutManager::connect("global.boss-key", d->bossKey, SLOT(shortCutActivated()));
#ifdef PSI_PLUGINS
    PluginManager::instance()->setShortcuts();
#endif
}

PsiContactList *PsiCon::contactList() const { return d->contactList; }

EDB *PsiCon::edb() const { return d->edb; }

FileTransDlg *PsiCon::ftdlg()
{
#ifdef FILETRANSFER
    if (!d->ftwin)
        d->ftwin = new FileTransDlg(this);
    return d->ftwin;
#else
    return 0;
#endif
}

PopupManager *PsiCon::popupManager() const { return d->popupManager; }

struct OptFeatureMap {
    OptFeatureMap(const QString &option, const QStringList &feature) : option(option), feature(feature) { }
    QString     option;
    QStringList feature;
};

QStringList PsiCon::xmppFatures() const
{
    QStringList features = QStringList() << "http://jabber.org/protocol/commands"
                                         << "http://jabber.org/protocol/rosterx"
#ifdef GROUPCHAT
                                         << "http://jabber.org/protocol/muc"
#endif
                                         << "http://jabber.org/protocol/mood"
                                         << "http://jabber.org/protocol/activity"
                                         << "http://jabber.org/protocol/tune"
                                         << "http://jabber.org/protocol/geoloc"
                                         << "urn:ietf:params:xml:ns:vcard-4.0"
                                         << "urn:xmpp:avatar:data"
                                         << "urn:xmpp:avatar:metadata"
                                         << "urn:xmpp:forward:0"
                                         << "urn:xmpp:bookmarks:1+notify";

    static QList<OptFeatureMap> fmap = QList<OptFeatureMap>()
        << OptFeatureMap("options.service-discovery.last-activity", QStringList() << "jabber:iq:last")
        << OptFeatureMap("options.html.chat.render", QStringList() << "http://jabber.org/protocol/xhtml-im")
        << OptFeatureMap("options.extended-presence.notify",
                         QStringList() << "http://jabber.org/protocol/nick+notify"
                                       << "urn:xmpp:vcard4+notify"
                                       << "http://jabber.org/protocol/mood+notify"
                                       << "http://jabber.org/protocol/activity+notify"
                                       << "http://jabber.org/protocol/tune+notify"
                                       << "http://jabber.org/protocol/geoloc+notify"
                                       << "urn:xmpp:avatar:metadata+notify"
                                       << "urn:xmpp:contacts+notify")
        << OptFeatureMap("options.messages.send-composing-events",
                         QStringList() << "http://jabber.org/protocol/chatstates")
        << OptFeatureMap("options.ui.notifications.send-receipts",
                         QStringList() << "urn:xmpp:receipts" << "urn:xmpp:chat-markers:0");

    for (const OptFeatureMap &f : std::as_const(fmap)) {
        if (PsiOptions::instance()->getOption(f.option).toBool()) {
            features << f.feature;
        }
    }

    return features;
}

TabManager *PsiCon::tabManager() const { return d->tabManager; }

NetworkAccessManager *PsiCon::networkAccessManager() const { return d->nam; }

FileSharingManager *PsiCon::fileSharingManager() const { return d->fileSharingManager; }

PsiThemeManager *PsiCon::themeManager() const { return d->themeManager; }

WebServer *PsiCon::webServer() const
{
#ifdef HAVE_WEBSERVER
    return d->webServer;
#else
    return nullptr;
#endif
}

TuneControllerManager *PsiCon::tuneManager() const { return d->tuneManager; }

AlertManager *PsiCon::alertManager() const { return &(d->alertManager); }

void PsiCon::closeProgram() { doQuit(QuitProgram); }

void PsiCon::changeProfile()
{
    ActiveProfiles::instance()->unsetThisProfile();
    if (d->contactList->haveActiveAccounts()) {
        QMessageBox  messageBox(QMessageBox::Information, CAP(tr("Error")),
                                tr("Please disconnect before changing the profile."));
        QPushButton *cancel     = messageBox.addButton(QMessageBox::Cancel);
        QPushButton *disconnect = messageBox.addButton(tr("&Disconnect"), QMessageBox::AcceptRole);
        messageBox.setDefaultButton(disconnect);
        messageBox.exec();
        if (messageBox.clickedButton() == cancel)
            return;

        setGlobalStatus(XMPP::Status::Offline, false, true);
    }

    doQuit(QuitProfile);
}

EventDlg *PsiCon::createMessageDlg(const QString &to, PsiAccount *pa)
{
    if (!PsiOptions::singleMessagesEnabled())
        return nullptr;

    return createEventDlg(to, pa);
}

// FIXME: smells fishy. Refactor! Probably create a common class for all dialogs and
// call optionsUpdate() automatically.
EventDlg *PsiCon::createEventDlg(const QString &to, PsiAccount *pa)
{
    EventDlg *w = new EventDlg(to, this, pa);
    connect(this, SIGNAL(emitOptionsUpdate()), w, SLOT(optionsUpdate()));
    return w;
}

// FIXME: WTF? Refactor! Refactor!
void PsiCon::updateContactGlobal(PsiAccount *pa, const Jid &j)
{
    for (item_dialog *i : std::as_const(d->dialogList)) {
        if (i->className == "EventDlg") {
            EventDlg *e = qobject_cast<EventDlg *>(i->widget);
            if (e->psiAccount() == pa)
                e->updateContact(j);
        }
    }
}

// FIXME: make it work like QObject::findChildren<ChildName>()
QWidget *PsiCon::dialogFind(const char *className)
{
    for (item_dialog *i : std::as_const(d->dialogList)) {
        // does the classname and jid match?
        if (i->className == className) {
            return i->widget;
        }
    }
    return nullptr;
}

QMenuBar *PsiCon::defaultMenuBar() const { return d->defaultMenuBar; }

void PsiCon::dialogRegister(QWidget *w)
{
    item_dialog *i = new item_dialog;
    i->widget      = w;
    i->className   = w->metaObject()->className();
    d->dialogList.append(i);
}

void PsiCon::dialogUnregister(QWidget *w)
{
    for (QList<item_dialog *>::Iterator it = d->dialogList.begin(); it != d->dialogList.end();) {
        item_dialog *i = *it;
        if (i->widget == w) {
            it = d->dialogList.erase(it);
            delete i;
        } else
            ++it;
    }
}

void PsiCon::deleteAllDialogs()
{
    while (!d->dialogList.isEmpty()) {
        item_dialog *i = d->dialogList.takeFirst();
        delete i->widget;
        delete i;
    }
    d->tabManager->deleteAll();
}

AccountsComboBox *PsiCon::accountsComboBox(QWidget *parent, bool online_only)
{
    AccountsComboBox *acb = new AccountsComboBox(parent);
    acb->setController(this);
    acb->setOnlineOnly(online_only);
    return acb;
}

PsiAccount *PsiCon::createAccount(const QString &name, const Jid &j, const QString &pass, bool opt_host,
                                  const QString &host, int port, UserAccount::SSLFlag ssl, QString proxy,
                                  const QString &tlsOverrideDomain, const QByteArray &tlsOverrideCert)
{
    return d->contactList->createAccount(name, j, pass, opt_host, host, port, ssl, proxy, tlsOverrideDomain,
                                         tlsOverrideCert);
}

PsiAccount *PsiCon::createAccount(const UserAccount &_acc)
{
    UserAccount acc = _acc;
    PsiAccount *pa  = new PsiAccount(acc, d->contactList, d->tabManager);
    //    connect(&d->idle, SIGNAL(secondsIdle(int)), pa, SLOT(secondsIdle(int)));
    connect(pa, SIGNAL(updatedActivity()), SLOT(pa_updatedActivity()));
    connect(pa, SIGNAL(updatedAccount()), SLOT(pa_updatedAccount()));
    connect(pa, SIGNAL(queueChanged()), SLOT(queueChanged()));
    connect(pa, SIGNAL(startBounce()), SLOT(startBounce()));
    connect(pa, SIGNAL(disconnected()), SLOT(proceedWithSleep()));
    pa->client()->setTcpPortReserver(d->tcpPortReserver);
    return pa;
}

void PsiCon::removeAccount(PsiAccount *pa) { d->contactList->removeAccount(pa); }

void PsiCon::setAccountsOrder(QList<PsiAccount *> accounts) { d->contactList->setAccountsOrder(accounts); }

void PsiCon::statusMenuChanged(XMPP::Status::Type x, bool forceDialog)
{
    QString optionName;
    if (!forceDialog) {
        switch (x) {
        case STATUS_OFFLINE:
            optionName = "offline";
            break;
        case STATUS_ONLINE:
            optionName = "online";
            break;
        case STATUS_CHAT:
            optionName = "chat";
            break;
        case STATUS_AWAY:
            optionName = "away";
            break;
        case STATUS_XA:
            optionName = "xa";
            break;
        case STATUS_DND:
            optionName = "dnd";
            break;
        default:
            break;
        }
    }
    PsiOptions *o = PsiOptions::instance();
    // If option name is not empty (it is empty for Invisible) and option is set to ask for message, show dialog
    if (forceDialog
        || (!optionName.isEmpty() && o->getOption("options.status.ask-for-message-on-" + optionName).toBool())) {
        StatusSetDlg *w = new StatusSetDlg(this, makeLastStatus(x), lastPriorityNotEmpty());
        connect(w, SIGNAL(set(const XMPP::Status &, bool, bool, const PresetPresence &)),
                SLOT(setGlobalStatus(const XMPP::Status &, bool, bool, const PresetPresence &)));
        connect(w, SIGNAL(cancelled()), SLOT(updateMainwinStatus()));
        if (o->getOption("options.ui.systemtray.enable").toBool())
            connect(w, SIGNAL(set(const XMPP::Status &, bool, bool, const PresetPresence &)), d->mainwin,
                    SLOT(setTrayToolTip(const XMPP::Status &, bool, bool)));
        w->show();
    } else {
        Status status;
        switch (x) {
        case STATUS_OFFLINE:
            status = PsiAccount::loggedOutStatus();
            break;
        case STATUS_INVISIBLE:
            status = Status("", "", 0, true);
            status.setIsInvisible(true);
            break;
        default:
            status = Status(XMPP::Status::Type(x), "", 0);
            break;
        }
        if (o->getOption("options.status.last-overwrite.by-status").toBool()) {
            o->setOption("options.status.last-priority", "");
            o->setOption("options.status.last-message", "");
            o->setOption("options.status.last-status", status.typeString());
        }
        setGlobalStatus(status, false, true);
    }
}

XMPP::Status::Type PsiCon::currentStatusType() const
{
    // bool active = false;
    bool               loggedIn = false;
    XMPP::Status::Type state    = XMPP::Status::Online;
    for (PsiAccount *account : d->contactList->enabledAccounts()) {
        //        if(account->isActive())
        //            active = true;
        if (account->loggedIn()) {
            loggedIn = true;
            state    = account->status().type();
        }
    }

    if (!loggedIn) {
        state = XMPP::Status::Offline;
    }

    return state;
}

QString PsiCon::currentStatusMessage() const
{
    QString message = "";
    for (PsiAccount *account : d->contactList->enabledAccounts()) {
        if (account->loggedIn()) {
            message = account->status().status();
            break;
        }
    }
    return message;
}

void PsiCon::setStatusFromCommandline(const QString &status, const QString &message)
{
    bool isManualStatus = true; // presume that this will always be a manual user action
    if (isManualStatus) {
        PsiOptions::instance()->setOption("options.status.last-message", message);
    }
    XMPP::Status s;
    s.setType(status);
    s.setStatus(message); // yes, a bit different naming convention..
    setGlobalStatus(s, false, isManualStatus);
}

void PsiCon::setGlobalStatus(const Status &s, bool withPriority, bool isManualStatus, const PresetPresence &presence)
{
    // Check whether all accounts are logged off
    bool allOffline = true;

    for (PsiAccount *account : d->contactList->enabledAccounts()) {
        if (account->isActive()) {
            allOffline = false;
            break;
        }
    }

    // globally set each account which is logged in
    for (PsiAccount *account : d->contactList->enabledAccounts())
        if ((allOffline || account->isActive())
            && (!account->accountOptions().ignore_global_actions || s.type() == Status::Offline))
            account->setStatus(s, withPriority, isManualStatus, presence);

    emit statusMessageChanged(s.status());
}

void PsiCon::showStatusDialog(const QString &presetName)
{
    StatusPreset preset;
    preset.fromOptions(PsiOptions::instance(), presetName);
    int           priority = preset.priority().hasValue() ? preset.priority().value() : 0;
    Status        status(preset.status(), preset.message(), priority);
    StatusSetDlg *w = new StatusSetDlg(this, status, preset.priority().hasValue());
    w->selectPreset(presetName);
    connect(w, &StatusSetDlg::set, this, &PsiCon::setGlobalStatus);
    connect(w, &StatusSetDlg::cancelled, this, &PsiCon::updateMainwinStatus);
    if (PsiOptions::instance()->getOption("options.ui.systemtray.enable").toBool())
        connect(w, &StatusSetDlg::set, d->mainwin,
                [this](const XMPP::Status &s, bool withPriority, bool isManualStatus) {
                    d->mainwin->setTrayToolTip(s, withPriority, isManualStatus);
                });
    w->show();
}

void PsiCon::setStatusMessage(QString message)
{
    XMPP::Status s;
    s.setType(currentStatusType());
    s.setStatus(message);
    setGlobalStatus(s, false, true);
}

void PsiCon::pa_updatedActivity()
{
    PsiAccount *pa = static_cast<PsiAccount *>(sender());
    emit        accountUpdated(pa);

    updateMainwinStatus();
}

void PsiCon::pa_updatedAccount()
{
    PsiAccount *pa = static_cast<PsiAccount *>(sender());
    emit        accountUpdated(pa);

    d->updatedAccountTimer_->start();
}

void PsiCon::saveAccounts()
{
    d->updatedAccountTimer_->stop();

    UserAccountList acc = d->contactList->getUserAccountList();
    d->saveProfile(acc);
}

void PsiCon::updateMainwinStatus()
{
    bool active   = false;
    bool loggedIn = false;
    int  state    = STATUS_ONLINE;
    for (PsiAccount *account : d->contactList->enabledAccounts()) {
        if (account->isActive())
            active = true;
        if (account->isAvailable()) {
            loggedIn = true;
            state    = makeSTATUS(account->status());
        }
    }
    if (loggedIn)
        d->mainwin->decorateButton(state);
    else {
        if (active)
            d->mainwin->decorateButton(-1);
        else
            d->mainwin->decorateButton(STATUS_OFFLINE);
    }
}

void PsiCon::doOptions()
{
    OptionsDlg *w = qobject_cast<OptionsDlg *>(dialogFind("OptionsDlg"));
    if (w)
        bringToFront(w);
    else {
        w = new OptionsDlg(this);
        connect(w, SIGNAL(applyOptions()), SLOT(slotApplyOptions()));
        w->show();
    }
}

void PsiCon::doFileTransDlg()
{
#ifdef FILETRANSFER
    bringToFront(ftdlg());
#endif
}

void PsiCon::checkAccountsEmpty()
{
    if (d->contactList->accounts().count() == 0) {
        promptUserToCreateAccount();
    }
}

void PsiCon::openUriFromCommandLine(const QString &uri, const QString &account)
{
    const QUrl url(uri, account.isEmpty() ? QUrl::TolerantMode : QUrl::StrictMode);
    if (account.isEmpty()) {
        openUri(url);
        return;
    }
    if (!url.isValid() || url.scheme() != QLatin1String("xmpp") || !url.authority().isEmpty()) {
        QMessageBox::warning(nullptr, tr("Invalid URI"), tr("Use an XMPP link without an account in the URL."));
        return;
    }

    const Jid requested(account);
    auto *pa = UriAccount::find(d->contactList->enabledAccounts(), requested);
    if (!pa || account.contains('/')) {
        QMessageBox::warning(nullptr, tr("Account unavailable"),
                             tr("Specify the bare JID of exactly one enabled account."));
        return;
    }

    if (pa->isAvailable()) {
        pa->openUri(url, true);
        return;
    }
    // A cold start may still be logging in. Never redirect the request to another identity.
    auto *wait = new QTimer(pa);
    wait->setSingleShot(true);
    connect(wait, &QTimer::timeout, wait, [wait] {
        wait->deleteLater();
        QMessageBox::warning(nullptr, tr("Account offline"), tr("The selected account did not come online."));
    });
    connect(pa, &PsiAccount::updatedActivity, wait, [this, pa, wait, requested, url] {
        if (!wait->isActive() || !pa->isAvailable())
            return;
        wait->stop();
        wait->deleteLater();
        if (UriAccount::find(d->contactList->enabledAccounts(), requested) == pa)
            pa->openUri(url, true);
    }, Qt::QueuedConnection);
    wait->start(60000);
}

void PsiCon::openUri(const QUrl &uri)
{
    if (!uri.isValid() || uri.scheme() != QLatin1String("xmpp")) {
        QMessageBox::critical(nullptr, tr("Unsupported URI type"), tr("Expected an XMPP link."));
        return;
    }

    // External links cannot select the local identity.
    auto *tab = findActiveTab();
    auto *pa  = tab ? tab->account() : nullptr;
    if (!pa)
        pa = d->contactList->defaultAccount();
    if (!pa) {
        QMessageBox::critical(nullptr, tr("Error"),
                              tr("You need to have an account configured and enabled to open URIs (links)."));
        return;
    }
    pa->openUri(uri);
}

void PsiCon::openAtStyleUri(const QUrl &uri)
{
    QUrl u(uri);
    u.setScheme("mailto");
    DesktopUtil::openUrl(u);
}

void PsiCon::doToolbars()
{
    // TODO try to remember source toolbar to open correct settings in the toolbars dialog
    OptionsDlg *w = qobject_cast<OptionsDlg *>(dialogFind("OptionsDlg"));
    if (w) {
        w->openTab("toolbars");
        bringToFront(w);
    } else {
        w = new OptionsDlg(this);
        connect(w, SIGNAL(applyOptions()), SLOT(slotApplyOptions()));
        w->openTab("toolbars");
        w->show();
    }
}

void PsiCon::doAccounts()
{
    OptionsDlg *w = qobject_cast<OptionsDlg *>(dialogFind("OptionsDlg"));
    if (w) {
        w->openTab("accounts");
        bringToFront(w);
    } else {
        w = new OptionsDlg(this);
        connect(w, SIGNAL(applyOptions()), SLOT(slotApplyOptions()));
        w->openTab("accounts");
        w->show();
    }
}

void PsiCon::doStatusPresets()
{
    OptionsDlg *w = qobject_cast<OptionsDlg *>(dialogFind("OptionsDlg"));
    if (w) {
        w->openTab("status");
        bringToFront(w);
    } else {
        w = new OptionsDlg(this);
        connect(w, SIGNAL(applyOptions()), SLOT(slotApplyOptions()));
        w->openTab("status");
        w->show();
    }
}

void PsiCon::optionChanged(const QString &option)
{
    // The picker owns this persistent UI state. Its initial seed is saved
    // before the network manager exists; later uses must not reconfigure
    // unrelated application services either.
    if (option == QLatin1String("options.ui.emoticons.ranking"))
        return;

    if (option == QLatin1String("options.ui.spell-check.langs")
        || option == QLatin1String("options.ui.spell-check.enabled")) {
        auto *checker = SpellChecker::instance();
        auto *options = PsiOptions::instance();
        if (options->getOption("options.ui.spell-check.enabled").toBool()) {
            const auto configured = options->getOption("options.ui.spell-check.langs").toString();
            checker->setActiveLanguages(SpellChecker::selectedLanguages(checker->getAllLanguages(), configured));
        } else {
            checker->setActiveLanguages({});
        }
        return;
    }

    // bool notifyRestart = true;

    // Global shortcuts
    setShortcuts();

    // Idle server
    d->idleSettings_.update();
    if (d->idleSettings_.useAway || d->idleSettings_.useNotAvailable || d->idleSettings_.useOffline
        || d->idleSettings_.useIdleServer)
        d->idle.start();
    else if (d->idle.isActive()) {
        d->idle.stop();
        secondsIdle(0);
    }

    if (option == QString::fromLatin1("options.ui.notifications.alert-style")) {
        alertIconUpdateAlertStyle();
    }

    if (option == QString::fromLatin1("options.ui.tabs.use-tabs")
        || option == QString::fromLatin1("options.ui.tabs.grouping")
        || option == QString::fromLatin1("options.ui.tabs.show-tab-buttons")) {
        QMessageBox::information(nullptr, tr("Information"),
                                 tr("Some of the options you changed will only have full effect upon restart."));
        // notifyRestart = false;
    }

    // update s5b
    QString checkOpt = QString::fromLatin1("options.p2p.bytestreams.listen-port");
    if (option == checkOpt) {
        int port = PsiOptions::instance()->getOption(checkOpt).toInt();
        if (port > 0 && port < 65536) {
            d->byteStreamsPort = quint16(port);
        }
    }

    checkOpt = QString::fromLatin1("options.p2p.bytestreams.external-address");
    if (option == checkOpt) {
        d->externalByteStreamsAddress = PsiOptions::instance()->getOption(checkOpt).toString();
    }

    if (option == "options.ui.chat.css") {
        QString css = PsiOptions::instance()->getOption(option).toString();
        if (!css.isEmpty())
            d->iconSelect->setStyleSheet(css);
        return;
    }

#ifdef USE_PEP
    if (option == tuneUrlFilterOptionPath || option == tuneTitleFilterOptionPath) {
        d->tuneManager->setTuneFilters(
            PsiOptions::instance()->getOption(tuneUrlFilterOptionPath).toString().split(QRegularExpression("\\W+")),
            PsiOptions::instance()->getOption(tuneTitleFilterOptionPath).toString());
    }
    if (option == tuneControllerFilterOptionPath || option == tunePublishOptionPath) {
        if (PsiOptions::instance()->getOption(tunePublishOptionPath).toBool()) {
            d->tuneManager->updateControllers(PsiOptions::instance()
                                                  ->getOption(tuneControllerFilterOptionPath)
                                                  .toString()
                                                  .split(QRegularExpression("[,]\\s*")));
        } else {
            d->tuneManager->updateControllers(d->tuneManager->controllerNames());
        }
    }
#endif
    updateNAMOptions();
}

void PsiCon::updateNAMOptions()
{
    auto proxyItem = ProxyManager::instance()->getItemForObject("Default");
    if (!proxyItem.type.isEmpty()) {
        QNetworkProxy netProxy(proxyItem.type == "socks" ? QNetworkProxy::Socks5Proxy : QNetworkProxy::HttpProxy,
                               proxyItem.settings.host, proxyItem.settings.port, proxyItem.settings.user,
                               proxyItem.settings.pass);
        d->nam->setProxy(netProxy);
    } else {
        d->nam->setProxy(QNetworkProxy::NoProxy);
    }
}

void PsiCon::slotApplyOptions()
{
    PsiIconset::instance()->reloadRoster();
    PsiOptions *o = PsiOptions::instance();

#ifndef Q_OS_MACOS
    if (!o->getOption("options.ui.contactlist.show-menubar").toBool()) {
        // check if all toolbars are disabled
        bool        toolbarsVisible = false;
        auto const &directChildren  = o->getChildOptionNames("options.ui.contactlist.toolbars", true, true);
        for (const QString &base : directChildren) {
            if (o->getOption(base + QLatin1String(".visible")).toBool()) {
                toolbarsVisible = true;
                break;
            }
        }

        // Check whether it is legal to disable the menubar
        if (!toolbarsVisible) {
            QMessageBox::warning(nullptr, tr("Warning"),
                                 tr("You can not disable <i>all</i> toolbars <i>and</i> the menubar. If you do so, you "
                                    "will be unable to enable them back, when you'll change your mind."),
                                 QMessageBox::Ok);
            o->setOption("options.ui.contactlist.show-menubar", true);
        }
    }
#endif

    // mainwin stuff
    d->mainwin->setWindowOpts(o->getOption("options.ui.contactlist.always-on-top").toBool(),
                              (o->getOption("options.ui.systemtray.enable").toBool()
                               && o->getOption("options.contactlist.use-toolwindow").toBool()));
    d->mainwin->setUseDock(o->getOption("options.ui.systemtray.enable").toBool());
    d->mainwin->buildToolbars();
    d->mainwin->setUseAvatarFrame(o->getOption("options.ui.contactlist.show-avatar-frame").toBool());
    d->mainwin->reinitAutoHide();

    // notify about options change
    emit emitOptionsUpdate();
}

void PsiCon::queueChanged()
{
    PsiIcon    *nextAnim   = nullptr;
    int         nextAmount = d->contactList->queueCount();
    PsiAccount *pa         = d->contactList->queueLowestEventId();
    if (pa)
        nextAnim = PsiIconset::instance()->event2icon(pa->eventQueue()->peekNext());

#ifdef Q_OS_MACOS
    if (!nextAmount)
        MacDock::stopBounce();
#endif

    d->mainwin->updateReadNext(nextAnim, nextAmount);
}

void PsiCon::startBounce()
{
#ifdef Q_OS_MACOS
    QString bounce = PsiOptions::instance()->getOption("options.ui.notifications.bounce-dock").toString();
    if (bounce != "never") {
        MacDock::startBounce();
        if (bounce == "once") {
            MacDock::stopBounce();
        }
    }
#endif
}

void PsiCon::proceedWithSleep()
{
    for (PsiAccount *account : d->contactList->enabledAccounts()) {
        if (account->loggedIn()) {
            return; // we need all disconnedted to proceed with sleep
        }
    }
    SystemWatch::instance()->proceedWithSleep();
}

void PsiCon::recvNextEvent()
{
    /*printf("--- Queue Content: ---\n");
    PsiAccountListIt it(d->list);
    for(PsiAccount *pa; (pa = it.current()); ++it) {
        printf(" Account: [%s]\n", pa->name().latin1());
        pa->eventQueue()->printContent();
    }*/
    PsiAccount *pa = d->contactList->queueLowestEventId();
    if (pa)
        pa->openNextEvent(UserAction);
}

void PsiCon::playSound(const QString &str)
{
    if (str.isEmpty() || !PsiOptions::instance()->getOption("options.ui.notifications.sounds.enable").toBool())
        return;

    soundPlay(str);
}

void PsiCon::raiseMainwin() { d->mainwin->showNoFocus(); }

bool PsiCon::mainWinVisible() const { return d->mainwin->isVisible(); }

QStringList PsiCon::recentGCList() const
{
    return PsiOptions::instance()->getOption("options.muc.recent-joins.jids").toStringList();
}

void PsiCon::recentGCAdd(const QString &str)
{
    QStringList recentList = recentGCList();
    // remove it if we have it
    for (const QString &s : std::as_const(recentList)) {
        if (s == str) {
            recentList.removeAll(s);
            break;
        }
    }

    // put it in the front
    recentList.prepend(str);

    // trim the list if bigger than 10
    int max = PsiOptions::instance()->getOption("options.muc.recent-joins.maximum").toInt();
    while (recentList.count() > max) {
        recentList.takeLast();
    }

    PsiOptions::instance()->setOption("options.muc.recent-joins.jids", recentList);
}

void PsiCon::recentGCRemove(const QString &str)
{
    QStringList recentList = recentGCList();
    // remove it if we have it
    for (const QString &s : std::as_const(recentList)) {
        if (s == str) {
            recentList.removeAll(s);
            break;
        }
    }
    PsiOptions::instance()->setOption("options.muc.recent-joins.jids", recentList);
}

QStringList PsiCon::recentBrowseList() const
{
    return PsiOptions::instance()->getOption("options.ui.service-discovery.recent-jids").toStringList();
}

void PsiCon::recentBrowseAdd(const QString &str)
{
    QStringList recentList = recentBrowseList();
    // remove it if we have it
    for (const QString &s : std::as_const(recentList)) {
        if (s == str) {
            recentList.removeAll(s);
            break;
        }
    }

    // put it in the front
    recentList.prepend(str);

    // trim the list if bigger than 10
    while (recentList.count() > 10) {
        recentList.takeLast();
    }

    PsiOptions::instance()->setOption("options.ui.service-discovery.recent-jids", recentList);
}

const QStringList &PsiCon::recentNodeList() const { return d->recentNodeList; }

void PsiCon::recentNodeAdd(const QString &str)
{
    // remove it if we have it
    for (const QString &s : std::as_const(d->recentNodeList)) {
        if (s == str) {
            d->recentNodeList.removeAll(s);
            break;
        }
    }

    // put it in the front
    d->recentNodeList.prepend(str);

    // trim the list if bigger than 10
    while (d->recentNodeList.count() > 10)
        d->recentNodeList.takeLast();
}

void PsiCon::proxy_settingsChanged() { saveAccounts(); }

IconSelectPopup *PsiCon::iconSelectPopup() const { return d->iconSelect; }

bool PsiCon::filterEvent(const PsiAccount *acc, const PsiEvent::Ptr &e) const
{
    Q_UNUSED(acc);
    Q_UNUSED(e);
    return false;
}

void PsiCon::answerCallEvent(const PsiEvent::Ptr &e, CallEventAction action)
{
    PsiAccount *account = e ? e->account() : nullptr;
    if (!account || (e->type() != PsiEvent::AvCallType && e->type() != PsiEvent::Sxe))
        return;
    // A notification can outlive its event: only a queued invitation is answered.
    if (!account->eventQueue()->contains(e))
        return;
    account->eventQueue()->dequeue(e);
    emit account->queueChanged();
    if (auto u = account->find(e->jid()))
        account->cpUpdate(*u);

    CallDlg *w = nullptr;
    if (e->type() == PsiEvent::AvCallType) {
        AvCall *sess = e.staticCast<AvCallEvent>()->takeAvCall();
        if (!sess)
            return;
        if (sess->jid().isEmpty()) {
            if (action == CallEventAction::Open)
                QMessageBox::information(nullptr, tr("Call ended"), tr("Other party canceled call."));
            delete sess;
            return;
        }
        if (action == CallEventAction::Decline) {
            sess->reject();
            sess->unlink();
            sess->deleteLater();
            return;
        }
        w = new CallDlg(account, nullptr);
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->setIncoming(sess);
    }
#ifdef WHITEBOARDING
    else {
        const auto request = account->wbManager()->takeRequest(e.staticCast<SxeEvent>()->id());
        if (!request.application && request.proposalId.isEmpty())
            return; // withdrawn meanwhile
        if (action == CallEventAction::Decline) {
            if (request.application)
                request.application->pad()->session()->terminate(XMPP::Jingle::Reason::Decline);
            else
                account->wbManager()->reject(request.proposalId);
            return;
        }
        w = new CallDlg(account, nullptr);
        w->setAttribute(Qt::WA_DeleteOnClose);
        if (request.application)
            w->setIncomingWhiteboard(request.application);
        else
            w->setIncomingWhiteboardProposal(request.peer, request.proposalId);
    }
#endif
    if (!w)
        return;
    bringToFront(w);
    if (action == CallEventAction::Accept)
        w->acceptIncoming();
}

void PsiCon::processEvent(const PsiEvent::Ptr &e, ActivationType activationType)
{
    if (!e->account()) {
        return;
    }

    if (e->type() == PsiEvent::PGP) {
        e->account()->eventQueue()->dequeue(e);
        emit e->account()->queueChanged();
        return;
    }

    UserListItem *u = e->account()->find(e->jid());
    if (!u) {
        qWarning("SYSTEM MESSAGE: Bug #1. Contact the developers and tell them what you did to make this message "
                 "appear. Thank you.");
        e->account()->eventQueue()->dequeue(e);
        emit e->account()->queueChanged();
        return;
    }

#ifdef FILETRANSFER
    if (e->type() == PsiEvent::File) {
        FileEvent::Ptr fe   = e.staticCast<FileEvent>();
        FileTransfer  *ft   = fe->takeFileTransfer();
        auto          *sess = fe->takeJingleSession();
        e->account()->eventQueue()->dequeue(e);
        emit e->account()->queueChanged();
        e->account()->cpUpdate(*u);
        if (ft) {
            FileRequestDlg *w = new FileRequestDlg(fe->timeStamp(), ft, e->account());
            bringToFront(w);
        }
        if (sess) {
            // TODO design dialog for Jingle file transfer
            auto w = new MultiFileTransferDlg(e->account());
            w->initIncoming(sess);
            bringToFront(w);
        }
        return;
    }
#endif

    if (e->type() == PsiEvent::AvCallType) {
        answerCallEvent(e, CallEventAction::Open);
        return;
    }

    bool isChat = false;
#ifdef GROUPCHAT
    bool isMuc = false;
#endif
    bool sentToChatWindow = false;
    if (e->type() == PsiEvent::Message) {
        MessageEvent::Ptr me = e.staticCast<MessageEvent>();
        const Message     dm = me->message().displayMessage();
#ifdef GROUPCHAT
        if (dm.type() == Message::Type::Groupchat) {
            isMuc = true;
        } else {
#endif
            bool emptyForm = dm.getForm().fields().empty();
            // FIXME: Refactor this, PsiAccount and PsiEvent out
            if (dm.type() == Message::Type::Chat && emptyForm) {
                isChat           = true;
                sentToChatWindow = me->sentToChatWindow();
            }
#ifdef GROUPCHAT
        }
#endif
    }

    if (isChat) {
        PsiAccount *account = e->account();
        XMPP::Jid   from    = e->from();

        if (PsiOptions::instance()->getOption("options.ui.chat.alert-for-already-open-chats").toBool()
            && sentToChatWindow) {
            // Message already displayed, need only to pop up chat dialog, so that
            // it will be read (or marked as read)
            ChatDlg *c = account->findChatDialogEx(from);
            if (!c)
                c = account->findChatDialogEx(e->jid());
            if (!c)
                return; // should never happen

            account->processChats(from); // this will delete all events, corresponding to that chat dialog
        }

        // as the event could be deleted just above, we're using cached account and from values
        account->openChat(from, activationType);
    }
#ifdef WHITEBOARDING
    else if (e->type() == PsiEvent::Sxe) {
        answerCallEvent(e, CallEventAction::Open);
        return;
    }
#endif
    else {
#ifdef GROUPCHAT
        if (isMuc) {
            PsiAccount *account = e->account();
            GCMainDlg  *c       = account->findDialog<GCMainDlg *>(e->from());
            if (c) {
                c->ensureTabbedCorrectly();
                c->bringToFront(true);
                // A notification can select an already active tab, or Windows
                // may decline focus. Neither guarantees a new activation event.
                if (activationType == UserAction && account->eventQueue()->contains(e))
                    removeEvent(e);
                return;
            }
        }
#endif
        // search for an already opened eventdlg
        EventDlg *w = e->account()->findDialog<EventDlg *>(u->jid());

        if (!w) {
            // create the eventdlg
            w = e->account()->createEventDlg(u->jid());

            // load next message
            e->account()->processReadNext(*u);
        }

        if (w)
            bringToFront(w);
    }
}

void PsiCon::removeEvent(const PsiEvent::Ptr &e)
{
    PsiAccount *account = e->account();
    if (!account)
        return;
    UserListItem *u = account->find(e->jid());
    account->eventQueue()->dequeue(e);
    emit account->queueChanged();
    if (u)
        account->cpUpdate(*u);
}

void PsiCon::doSleep() { setGlobalStatus(Status(Status::Offline, tr("Computer went to sleep"), 0)); }

void PsiCon::doWakeup()
{
    // TODO: Restore the status from before the log out. Make it an (hidden) option for people with a bad wireless
    // connection.
    // setGlobalStatus(Status());

    d->wakeupPending = true; // and wait for signal till network session is opened (proved to work on gentoo+nm+xfce)

    // TODO QNetworkSession was deprecated and removed. Think again how we can live with it
    QTimer::singleShot(3000, this, SLOT(networkSessionOpened())); // a fallback if QNetworkSession doesn't signal
    // if 5secs is not enough to connect to the network then it isn't considered a wakeup anymore but a regular
    // reconnect.
}

void PsiCon::networkSessionOpened()
{
    if (d->wakeupPending) {
        d->wakeupPending = false;
        for (PsiAccount *account : d->contactList->enabledAccounts()) {
            account->doWakeup();
        }

        if (d->contactList && d->contactList->defaultAccount())
            emit statusMessageChanged(d->contactList->defaultAccount()->status().status());
    }
}

PsiActionList *PsiCon::actionList() const { return d->actionList; }

/**
 * Prompts user to create new account, if none are currently present in system.
 */
void PsiCon::promptUserToCreateAccount()
{
    QMessageBox  msgBox(QMessageBox::Question, tr("Account setup"),
                        tr("You need to set up an account to start. Would you like to register a new account, or use an "
                            "existing account?"));
    QPushButton *registerButton = msgBox.addButton(tr("Register new account"), QMessageBox::AcceptRole);
    QPushButton *existingButton = msgBox.addButton(tr("Use existing account"), QMessageBox::AcceptRole);
    msgBox.addButton(QMessageBox::Cancel);
    msgBox.exec();
    if (msgBox.clickedButton() == existingButton) {
        AccountModifyDlg w(this);
        w.exec();
    } else if (msgBox.clickedButton() == registerButton) {
        AccountRegDlg w(this);
        int           n = w.exec();
        if (n == QDialog::Accepted) {
            contactList()->createAccount(w.jid().node(), w.jid(), w.pass(), w.useHost(), w.host(), w.port(), w.ssl(),
                                         w.proxy(), w.tlsOverrideDomain(), w.tlsOverrideCert());
        }
    }
}

QString PsiCon::optionsFile() const
{
    return pathToProfile(activeProfile, ApplicationInfo::ConfigLocation) + "/options.xml";
}

void PsiCon::forceSavePreferences(QSessionManager &session)
{
    session.setRestartHint(QSessionManager::RestartIfRunning);
    PsiOptions::instance()->save(optionsFile());
    // TODO save any other options
    // TODO warn about unfinished stuff like file transfer
}

void PsiCon::doQuit(int quitCode)
{
    d->quitting = true;
    emit quit(quitCode);
}

void PsiCon::aboutToQuit() { doQuit(QuitProgram); }

void PsiCon::secondsIdle(int sec)
{
    d->idleSettings_.secondsIdle = sec;
    int                  minutes = sec / 60;
    PsiAccount::AutoAway aa;

    if (d->idleSettings_.useOffline && d->idleSettings_.offlineAfter > 0 && minutes >= d->idleSettings_.offlineAfter)
        aa = PsiAccount::AutoAway_Offline;
    else if (d->idleSettings_.useNotAvailable && d->idleSettings_.menuXA && d->idleSettings_.notAvailableAfter > 0
             && minutes >= d->idleSettings_.notAvailableAfter)
        aa = PsiAccount::AutoAway_XA;
    else if (d->idleSettings_.useAway && d->idleSettings_.awayAfter > 0 && minutes >= d->idleSettings_.awayAfter)
        aa = PsiAccount::AutoAway_Away;
    else
        aa = PsiAccount::AutoAway_None;

    for (PsiAccount *pa : d->contactList->enabledAccounts()) {
        if (pa->accountOptions().ignore_global_actions)
            continue;

        pa->setAutoAwayStatus(aa);
    }
}

int PsiCon::idle() const { return d->idleSettings_.secondsIdle; }

ContactUpdatesManager *PsiCon::contactUpdatesManager() const { return contactUpdatesManager_; }

namespace {
struct ForwardTarget {
    QPointer<PsiAccount> account;
    Jid to, peer, sender;
    QString label;

    bool available() const
    {
        auto *controller = account ? account->encryptionController() : nullptr;
        return controller && account->isAvailable() && account->jid().compare(sender, false)
            && controller->selectedMethod(to).isEmpty()
            && controller->capabilityJid(to) == peer;
    }
};

class ForwardProgress : public QProgressDialog {
public:
    ForwardProgress(QWidget *parent, FileSharingManager *manager, const ForwardSelection &selection,
                    const Jid &from, PsiAccount *source) :
        QProgressDialog(QString(), PsiCon::tr("Cancel"), 0, 0, parent), manager(manager), selection(selection),
        from(from), source(source)
    {
        setWindowTitle(PsiCon::tr("Forward file"));
        auto *label = new QLabel(this);
        label->setTextFormat(Qt::PlainText);
        setLabel(label);
        connect(this, &QProgressDialog::canceled, this, &QObject::deleteLater);
        connect(this, &QDialog::rejected, this, [this] {
            cancel();
            deleteLater();
        });
        connect(source, &QObject::destroyed, this, &QObject::deleteLater);
    }

    void confirm(const QList<PsiContact *> &contacts)
    {
        QStringList recipients, prompts;
        QMap<PsiAccount *, int> accounts;
        for (auto *contact : contacts) {
            auto *account = contact->account();
            auto *controller = account ? account->encryptionController() : nullptr;
            const auto to = contact->jid();
            if (!controller || !to.isValid() || to.isEmpty() || contact->isConference() || contact->isPrivate()
                || !controller->selectedMethod(to).isEmpty()) {
                QMessageBox::warning(parentWidget(), windowTitle(), PsiCon::tr(
                    "Choose direct contacts without encryption. The encryption settings were left unchanged."));
                deleteLater();
                return;
            }
            const auto label = PsiCon::tr("%1 using %2").arg(to.full(), account->jid().bare());
            if (recipients.contains(label))
                continue;
            recipients.append(label);
            targets.append(ForwardTarget { account, to, controller->capabilityJid(to), account->jid(), label });
            if (!accounts.contains(account))
                accounts.insert(account, accounts.size());
            batch.add(accounts.value(account));
        }
        bool external = false;
        for (const auto &file : selection.files->items) {
            const auto state = manager->forwardSource(file, source);
            if (state == FileSharingManager::ForwardSource::Unavailable) {
                QMessageBox warning(QMessageBox::Warning, windowTitle(), PsiCon::tr("File unavailable — %1").arg(file.name),
                                    QMessageBox::Ok, parentWidget());
                warning.setTextFormat(Qt::PlainText);
                warning.exec();
                deleteLater();
                return;
            }
            const bool download = state == FileSharingManager::ForwardSource::Remote;
            downloads.append(download);
            auto prompt = download
                ? PsiCon::tr("Download %1 (%2 bytes) and upload a new unencrypted copy")
                : PsiCon::tr("Upload a new unencrypted copy of %1 (%2 bytes)");
            prompts.append(prompt.arg(file.name, QString::number(file.size)));
            external |= MediaDownloadPolicy::needsDestination(file.size);
        }
        prompts.append(PsiCon::tr("Share with the following recipients?"));
        prompts.append(recipients);
        if (external)
            prompts.append(PsiCon::tr("Choose a new file outside the cache for each large upload. "
                                      "The copy will be saved after upload."));
        auto *box = new QMessageBox(QMessageBox::Question, windowTitle(), prompts.join(QLatin1Char('\n')),
                                    QMessageBox::Yes | QMessageBox::Cancel, parentWidget());
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setTextFormat(Qt::PlainText);
        box->setDefaultButton(QMessageBox::Cancel);
        connect(box, &QMessageBox::finished, this, [this](int result) {
            if (result == QMessageBox::Yes)
                next();
            else
                deleteLater();
        });
        connect(this, &QObject::destroyed, box, &QObject::deleteLater);
        box->open();
    }

private:
    void next() { QTimer::singleShot(0, this, [this] { step(); }); }

    void step()
    {
        if (wasCanceled())
            return;
        if (batch.done()) {
            hide();
            if (batch.errors().isEmpty()) {
                deleteLater();
                return;
            }
            QStringList lines { PsiCon::tr("Not submitted. Retry only these recipients?") };
            for (auto it = batch.errors().cbegin(); it != batch.errors().cend(); ++it)
                lines.append(targets.at(it.key()).label + QLatin1Char('\n') + it.value());
            auto *box = new QMessageBox(QMessageBox::Warning, windowTitle(), lines.join(QLatin1Char('\n')),
                                        QMessageBox::Retry | QMessageBox::Cancel, parentWidget());
            box->setAttribute(Qt::WA_DeleteOnClose);
            box->setTextFormat(Qt::PlainText);
            box->setDefaultButton(QMessageBox::Cancel);
            connect(box, &QMessageBox::finished, this, [this](int result) {
                if (result == QMessageBox::Retry) {
                    batch.retry();
                    next();
                } else {
                    deleteLater();
                }
            });
            connect(this, &QObject::destroyed, box, &QObject::deleteLater);
            box->open();
            return;
        }
        const auto target = targets.at(batch.destination());
        if (!source || !selection.current() || !target.available()) {
            batch.finish(PsiCon::tr("The account is offline or the conversation changed."));
            next();
            return;
        }
        if (!batch.publicationError().isEmpty()) {
            batch.finish(batch.publicationError());
            next();
            return;
        }
        const int index = batch.nextFile();
        if (index == selection.files->items.size()) {
            const bool submitted = target.account->sendForwardedMessage(target.to, from, selection, batch.uploads());
            batch.finish(submitted ? QString() : PsiCon::tr("The message could not be submitted."));
            next();
            return;
        }
        const auto &file = selection.files->items.at(index);
        QString path;
        if (MediaDownloadPolicy::needsDestination(file.size)) {
            hide();
            QPointer<ForwardProgress> guard(this);
            path = FileUtil::getSaveFileName(parentWidget(), PsiCon::tr("Forward file — Save a new copy"),
                                             QFileInfo(file.name).fileName());
            if (!guard)
                return;
            if (path.isEmpty()) {
                deleteLater();
                return;
            }
            if (!source || !target.available() || !selection.current()) {
                batch.finish(PsiCon::tr("The conversation changed."));
                next();
                return;
            }
        }
        setLabelText(PsiCon::tr("Verifying and uploading %1 (%2/%3)\n%4")
                         .arg(file.name, QString::number(index + 1), QString::number(selection.files->items.size()), target.label));
        show();
        auto *owner = new QObject(this);
        active = owner;
        auto interrupted = [this, owner] {
            if (active == owner) {
                active = nullptr;
                owner->deleteLater();
                batch.finish(PsiCon::tr("The account disconnected."));
                next();
            }
        };
        connect(target.account, &PsiAccount::disconnected, owner, interrupted);
        connect(target.account, &QObject::destroyed, owner, interrupted);
        auto valid = [this, owner, target] {
            return active == owner && !wasCanceled() && source && selection.current() && target.available();
        };
        manager->publishCopy(file, source, target.account, downloads.at(index), path, owner, valid,
            [this, owner, target, file](const XMPP::Reference &ref, const QString &error) {
                if (active != owner || wasCanceled())
                    return;
                active = nullptr;
                owner->deleteLater();
                if (!target.available())
                    batch.finish(PsiCon::tr("The conversation changed."));
                else if (!error.isEmpty() || !ref.isValid())
                    batch.failPublication(file.name + QLatin1Char('\n') + error);
                else
                    batch.published(ref);
                next();
            });
    }

    FileSharingManager *manager;
    ForwardSelection selection;
    Jid from;
    QPointer<PsiAccount> source;
    QList<ForwardTarget> targets;
    QList<bool> downloads;
    ForwardBatch<XMPP::Reference> batch;
    QObject *active = nullptr;
};
} // namespace

void PsiCon::invokeForwardMessage(ForwardSelection selection, const Jid &from, PsiAccount *source)
{
    auto dlg = new QDialog(d->mainwin);
    if (!from.resource().isEmpty()) {
        // A room nickname can be reused. Keep this watch alive through a trust prompt.
        struct Watch : QObject {
            bool departed = false;
        };
        auto watch = QSharedPointer<Watch>::create();
        auto *token = watch.data();
        connect(source->client(), &XMPP::Client::groupChatPresence, token,
                [token, from](const Jid &occupant, const XMPP::Status &status) {
                    if (occupant == from && !status.isAvailable())
                        token->departed = true;
                });
        connect(source->client(), &XMPP::Client::groupChatLeft, token, [token, from](const Jid &room) {
            if (room.compare(from, false))
                token->departed = true;
        });
        selection.current = [watch, current = selection.current] {
            return !watch->departed && current();
        };
    }
    auto sender = [this, selection, from, dlg, source = QPointer<PsiAccount>(source)](const QList<PsiContact *> &contacts) {
        if (!source || !selection.current || !selection.current()) {
            QMessageBox::warning(dlg, tr("Forward"), tr("Message changed or unavailable. Select it again."));
            return;
        }
        if (selection.files) {
            auto *progress = new ForwardProgress(d->mainwin, fileSharingManager(), selection, from, source);
            progress->confirm(contacts);
            return;
        }
        for (auto *contact : contacts) {
            auto *account = contact->account();
            if (account->isAvailable())
                account->sendForwardedMessage(contact->jid(), from, selection);
        }
    };

    dlg->resize(340, 600);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->setWindowIcon(IconsetFactory::icon("psi/action_contacts_manager").icon());
    dlg->setWindowTitle(tr("Forward..."));
    auto layout = new QVBoxLayout(dlg);
    // The picker shows exactly what is being shared, including any explicit reply excerpt.
    auto *preview = new QPlainTextEdit(dlg);
    preview->setObjectName(QStringLiteral("forwardSourcePreview"));
    preview->setReadOnly(true);
    if (selection.files) {
        QStringList lines;
        for (const auto &file : selection.files->items)
            lines.append(tr("%1 (%2 bytes)").arg(file.name, QString::number(file.size)));
        lines.append(selection.files->caption);
        preview->setPlainText(lines.join(QLatin1Char('\n')));
    } else {
        preview->setPlainText(selection.text);
    }
    preview->setMaximumHeight(preview->fontMetrics().lineSpacing() * 6 + 12);
    layout->addWidget(preview);

    auto roster = new PsiRosterWidget(d->mainwin);
    roster->setContactList(d->contactList);
    roster->setPickContactMode(true);
    connect(roster, &PsiRosterWidget::contactPick, this, [roster, sender, dlg](PsiContact *c) {
        sender(QList<PsiContact *> { c });
        roster->deleteLater();
        dlg->close();
    });

    auto btn = new QPushButton(tr("Forward"));
    connect(btn, &QPushButton::clicked, dlg, [roster, sender, dlg](bool) {
        const auto contacts = roster->selectedContacts();
        if (!contacts.isEmpty()) {
            sender(contacts);
            roster->deleteLater();
            dlg->close();
        }
    });

    layout->addWidget(roster);
    layout->addWidget(btn);
    dlg->show();
}

#include "psicon.moc"
