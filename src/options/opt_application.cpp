#include "opt_application.h"

#include "applicationinfo.h"
#include "common.h"
#include "proxy.h"
#include "psioptions.h"
#include "translationmanager.h"
#include "ui_opt_application.h"
#include "varlist.h"

#ifdef Q_OS_MACOS
#include "CocoaUtilities/cocoacommon.h"
#include <QPushButton>
#endif

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QLineEdit>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>

#ifdef Q_OS_WIN
static const QString regString = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
#elif defined(HAVE_FREEDESKTOP)
#define xstr(a) str(a)
#define str(a) #a
static const QString psiAutoStart("/autostart/" xstr(APP_BIN_NAME) ".desktop");
#endif

class OptApplicationUI : public QWidget, public Ui::OptApplication {
public:
    OptApplicationUI() : QWidget() { setupUi(this); }
};

//----------------------------------------------------------------------------
// OptionsTabApplication
//----------------------------------------------------------------------------

OptionsTabApplication::OptionsTabApplication(QObject *parent) :
    OptionsTab(parent, "application", "", tr("Application"), tr("General application options"), "psi/main")
{
#ifdef HAVE_FREEDESKTOP
    configPath_ = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
#endif
}

OptionsTabApplication::~OptionsTabApplication() { }

QWidget *OptionsTabApplication::widget()
{
    if (w)
        return nullptr;

    w                   = new OptApplicationUI();
    OptApplicationUI *d = static_cast<OptApplicationUI *>(w);

    // docklet
    d->ck_docklet->setToolTip(tr("Makes Psi use a docklet icon, also known as system tray icon."));
#ifdef Q_OS_WIN
    connect(d->ck_dockDCstyle, &QCheckBox::toggled, d, [d](bool doubleClick) {
        d->ck_dockOpenEvent->setEnabled(d->ck_docklet->isChecked() && !doubleClick);
    });
    d->ck_dockDCstyle->setToolTip(tr("Normally, single-clicking on the Psi docklet icon brings the main window to"
                                     " the foreground.  Check this option if you would rather use a double-click."));
#else
    d->ck_dockDCstyle->setVisible(false);
#endif
    d->ck_dockHideMW->setToolTip(tr("Starts Psi with only the docklet icon visible."));
    d->ck_dockToolMW->setToolTip(tr("Prevents Psi from taking up a slot on the taskbar and makes the main "
                                    "window use a small titlebar."));

#ifdef Q_OS_MACOS
    auto *handler = new QPushButton(tr("Make %1 the default for XMPP links").arg(ApplicationInfo::name()), d);
    d->layout()->addWidget(handler);
    connect(handler, &QPushButton::clicked, d, &macosSetDefaultXmppHandler);
    d->gb_docklet->hide();
    d->ck_auto_load->hide();
#endif

#ifdef PSI_WINDOWS_AUTO_UPDATE
    d->ck_autoDownload->setVisible(haveAutoUpdater_);
#else
    d->ck_autoDownload->hide();
#endif
    if (!haveAutoUpdater_) {
        d->ck_autoUpdate->hide();
    }

    // Proxy

    ProxyChooser *pc = ProxyManager::instance()->createProxyChooser(w);
    d->gb_proxy->layout()->addWidget(ProxyManager::instance()->proxyForObject()->getComboBox(pc, w));
    d->gb_proxy->layout()->addWidget(pc);

    connect(d->le_dtPort, &QLineEdit::textChanged, this, [this]() {
        if (!w)
            return;

        OptApplicationUI *d = static_cast<OptApplicationUI *>(w);

        if (d->le_dtPort->text().isEmpty()) {
            d->label->clear();
            return;
        }

        int port = d->le_dtPort->text().toInt();
        if (port < 0 || port > 65532) {
            d->label->clear();
            return;
        }

        if (port == 0) {
            d->label->setText(tr("(TCP: Disabled, UDP: Auto)"));
        } else {
            d->label->setText(tr("(TCP: %1, UDP: %1-%2)").arg(port).arg(port + 3));
        }
    });
#if QT_VERSION < QT_VERSION_CHECK(6, 7, 0)
    connect(d->ck_docklet, &QCheckBox::stateChanged, this, &OptionsTabApplication::doEnableQuitOnClose);
#else
    connect(d->ck_docklet, &QCheckBox::checkStateChanged, this, &OptionsTabApplication::doEnableQuitOnClose);
#endif
    connect(d->ck_auto_load, &QCheckBox::toggled, this, [this]() { autostartOptChanged_ = true; });

    return w;
}

void OptionsTabApplication::setHaveAutoUpdater(bool b) { haveAutoUpdater_ = b; }

void OptionsTabApplication::applyOptions()
{
    if (!w)
        return;

    OptApplicationUI *d = static_cast<OptApplicationUI *>(w);

    PsiOptions::instance()->setOption("options.client-info.share-version", d->ck_shareVersion->isChecked());
    PsiOptions::instance()->setOption("options.client-info.share-os", d->ck_shareOS->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.quit-on-close", d->ck_quitOnClose->isChecked());
    if (!ApplicationInfo::isPortable()) {
        PsiOptions::instance()->setOption("options.keychain.enabled", d->ck_useKeychain->isChecked());
    }

    // Auto-update
#ifdef PSI_WINDOWS_AUTO_UPDATE
    PsiOptions::instance()->setOption("options.auto-update.download", d->ck_autoDownload->isChecked());
#endif
    PsiOptions::instance()->setOption("options.auto-update.check-on-startup", d->ck_autoUpdate->isChecked());

    // docklet
    PsiOptions::instance()->setOption("options.ui.systemtray.open-event-on-single-click",
                                      d->ck_dockOpenEvent->isChecked());
    PsiOptions::instance()->setOption("options.ui.systemtray.show-details", d->ck_dockDetails->isChecked());
    PsiOptions::instance()->setOption("options.ui.systemtray.enable", d->ck_docklet->isChecked());
#ifdef Q_OS_WIN
    PsiOptions::instance()->setOption("options.ui.systemtray.use-double-click", d->ck_dockDCstyle->isChecked());
#endif
    PsiOptions::instance()->setOption("options.contactlist.hide-on-start", d->ck_dockHideMW->isChecked());
    PsiOptions::instance()->setOption("options.contactlist.use-toolwindow", d->ck_dockToolMW->isChecked());

    // data transfer
    PsiOptions::instance()->setOption("options.p2p.bytestreams.listen-port", d->le_dtPort->text().toInt());
    PsiOptions::instance()->setOption("options.p2p.bytestreams.external-address", d->le_dtExternal->text().trimmed());

    // Proxy
    ProxyManager::instance()->proxyForObject()->save();

    // Language
    QString     curLang = TranslationManager::instance()->currentLanguage();
    QString     lang    = d->cb_lang->currentText();
    QString     itemData;
    const auto &items = TranslationManager::instance()->availableTranslations();
    for (const VarListItem &it : items) {
        if (it.data() == lang) {
            itemData = it.key();
            break;
        }
    }
    if (curLang != itemData && !itemData.isEmpty()) {
        TranslationManager::instance()->loadTranslation(itemData);
        QMessageBox::information(nullptr, tr("Information"),
                                 tr("Some of the options you changed will only have full effect upon restart."));
    }
    QSettings s(ApplicationInfo::homeDir(ApplicationInfo::ConfigLocation) + "/psirc", QSettings::IniFormat);
    s.setValue("last_lang", itemData);

    // Auto-load
    if (autostartOptChanged_) {
#ifdef Q_OS_WIN
        QSettings set(regString, QSettings::NativeFormat);
        if (d->ck_auto_load->isChecked()) {
            set.setValue(ApplicationInfo::name(), QDir::toNativeSeparators(qApp->applicationFilePath()));
        } else {
            set.remove(ApplicationInfo::name());
        }
#elif defined(HAVE_FREEDESKTOP)
        QDir home(configPath_);
        home.mkpath("autostart");
        // Create APP_BIN_NAME.desktop file if not exists
        QFile         f(home.absolutePath() + psiAutoStart);
        const QString fContents = "[Desktop Entry]\nVersion=1.1\nType=Application\n"
            + QString("Name=%1\n").arg(ApplicationInfo::name()) + QString("Icon=%1\n").arg(xstr(APP_BIN_NAME))
            + QString("Exec=%1\n").arg(qApp->applicationFilePath())
            + QString("Hidden=%1\n").arg(d->ck_auto_load->isChecked() ? "false" : "true");
        if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
            f.write(fContents.toUtf8());
        }
#endif
    }
}

void OptionsTabApplication::restoreOptions()
{
    if (!w)
        return;

    OptApplicationUI *d = static_cast<OptApplicationUI *>(w);

    d->ck_autoDownload->setChecked(PsiOptions::instance()->getOption("options.auto-update.download").toBool());
    d->ck_autoUpdate->setChecked(PsiOptions::instance()->getOption("options.auto-update.check-on-startup").toBool());
    d->ck_shareVersion->setChecked(PsiOptions::instance()->getOption("options.client-info.share-version").toBool());
    d->ck_shareOS->setChecked(PsiOptions::instance()->getOption("options.client-info.share-os").toBool());
    d->ck_quitOnClose->setChecked(PsiOptions::instance()->getOption("options.ui.contactlist.quit-on-close").toBool());
    if (!ApplicationInfo::isPortable()) {
        d->ck_useKeychain->setChecked(PsiOptions::instance()->getOption("options.keychain.enabled").toBool());
    }

    // docklet
    d->ck_dockOpenEvent->setChecked(
        PsiOptions::instance()->getOption("options.ui.systemtray.open-event-on-single-click").toBool());
    d->ck_dockDetails->setChecked(PsiOptions::instance()->getOption("options.ui.systemtray.show-details").toBool());
    d->ck_docklet->setChecked(PsiOptions::instance()->getOption("options.ui.systemtray.enable").toBool());
#ifdef Q_OS_WIN
    d->ck_dockDCstyle->setChecked(PsiOptions::instance()->getOption("options.ui.systemtray.use-double-click").toBool());
#endif
    d->ck_dockHideMW->setChecked(PsiOptions::instance()->getOption("options.contactlist.hide-on-start").toBool());
    d->ck_dockToolMW->setChecked(PsiOptions::instance()->getOption("options.contactlist.use-toolwindow").toBool());
#if QT_VERSION < QT_VERSION_CHECK(6, 7, 0)
    doEnableQuitOnClose(d->ck_docklet->isChecked() ? 1 : 0);
#else
    doEnableQuitOnClose(d->ck_docklet->checkState());
#endif

    // data transfer
    d->le_dtPort->setText(
        QString::number(PsiOptions::instance()->getOption("options.p2p.bytestreams.listen-port").toInt()));
    d->le_dtExternal->setText(PsiOptions::instance()->getOption("options.p2p.bytestreams.external-address").toString());

    // Language
    VarList     vList = TranslationManager::instance()->availableTranslations();
    QStringList lang  = vList.varsToStringList();
    d->cb_lang->addItem(tr("Default"));
    for (const QString &item : std::as_const(lang)) {
        d->cb_lang->addItem(vList.get(item));
    }
    QString   curLang = TranslationManager::instance()->currentLanguage();
    QSettings s(ApplicationInfo::homeDir(ApplicationInfo::ConfigLocation) + "/psirc", QSettings::IniFormat);
    QString   curL = s.value("last_lang", "").toString();
    if (curL.isEmpty())
        d->cb_lang->setCurrentIndex(0);
    else if (!curLang.isEmpty() && lang.contains(curLang))
        d->cb_lang->setCurrentIndex(d->cb_lang->findText(vList.get(curLang)));

    // Auto-load
    autostartOptChanged_ = false;
#ifdef Q_OS_WIN
    QSettings     set(regString, QSettings::NativeFormat);
    const QString path = set.value(ApplicationInfo::name()).toString();
    d->ck_auto_load->blockSignals(true);
    d->ck_auto_load->setChecked((path == QDir::toNativeSeparators(qApp->applicationFilePath())));
    d->ck_auto_load->blockSignals(false);
#elif defined(HAVE_FREEDESKTOP)
    QFile desktop(configPath_ + psiAutoStart);
    d->ck_auto_load->blockSignals(true);
    d->ck_auto_load->setChecked(
        desktop.open(QIODevice::ReadOnly)
        && QString(desktop.readAll())
               .contains(QRegularExpression("\\bhidden\\s*=\\s*false", QRegularExpression::CaseInsensitiveOption)));
    d->ck_auto_load->blockSignals(false);
#endif
#ifdef HAVE_KEYCHAIN
    d->ck_useKeychain->setVisible(!ApplicationInfo::isPortable());
#else
    d->ck_useKeychain->setVisible(false);
#endif
}

#if QT_VERSION < QT_VERSION_CHECK(6, 7, 0)
void OptionsTabApplication::doEnableQuitOnClose(int state)
#else
void OptionsTabApplication::doEnableQuitOnClose(Qt::CheckState state)
#endif
{
    if (!w)
        return;

#if QT_VERSION < QT_VERSION_CHECK(6, 7, 0)
    const auto enabled = state > 0;
#else
    const auto enabled = state != Qt::Unchecked;
#endif
    OptApplicationUI *d = static_cast<OptApplicationUI *>(w);
    // d->ck_quitOnClose->setEnabled(enabled);
    d->ck_dockToolMW->setEnabled(enabled);
#ifdef Q_OS_WIN
    d->ck_dockDCstyle->setEnabled(enabled);
    d->ck_dockOpenEvent->setEnabled(enabled && !d->ck_dockDCstyle->isChecked());
#else
    d->ck_dockOpenEvent->setEnabled(enabled);
#endif
    d->ck_dockDetails->setEnabled(enabled);
    d->ck_dockHideMW->setEnabled(enabled);
}
