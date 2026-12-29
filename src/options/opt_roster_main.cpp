#include "opt_roster_main.h"

#include "common.h"
#include "iconwidget.h"
#include "psioptions.h"
#include "ui_opt_roster_main.h"

class OptRosterMainUI : public QWidget, public Ui::OptRosterMain {
public:
    OptRosterMainUI() : QWidget() { setupUi(this); }
};

//----------------------------------------------------------------------------
// OptionsTabRosterMain
//----------------------------------------------------------------------------

OptionsTabRosterMain::OptionsTabRosterMain(QObject *parent) :
    OptionsTab(parent, "roster_main", "", tr("Roster"), tr("Roster window options"), "psi/roster_icon"), w(nullptr)
{
}

OptionsTabRosterMain::~OptionsTabRosterMain() { }

QWidget *OptionsTabRosterMain::widget()
{
    if (w)
        return nullptr;

    w                  = new OptRosterMainUI();
    OptRosterMainUI *d = static_cast<OptRosterMainUI *>(w);

    d->ck_alwaysOnTop->setToolTip(tr("Makes the main Psi window always be in front of other windows."));
    d->ck_autoRosterSize->setToolTip(tr("Makes the main Psi window resize automatically to fit all contacts."));
    d->ck_useleft->setToolTip(tr("Normally, right-clicking with the mouse on a contact will activate the context-menu."
                                 "  Check this option if you'd rather use a left-click."));
    d->ck_showMenubar->setToolTip(tr("Shows the menubar in the application window."));

    connect(d->ck_showClientIcons, SIGNAL(toggled(bool)), d->cb_showAllClientIcons, SLOT(setEnabled(bool)));
#ifdef Q_OS_MACOS
    d->ck_alwaysOnTop->hide();
    d->ck_showMenubar->hide();
#endif

    return w;
}

void OptionsTabRosterMain::applyOptions()
{
    if (!w)
        return;

    OptRosterMainUI *d = static_cast<OptRosterMainUI *>(w);

    PsiOptions::instance()->setOption("options.ui.contactlist.always-on-top", d->ck_alwaysOnTop->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.automatically-resize-roster",
                                      d->ck_autoRosterSize->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.pending-events-first", d->ck_pendingFirst->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.use-left-click", d->ck_useleft->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.show-menubar", d->ck_showMenubar->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.show-avatar-frame", d->ck_roster_avatar->isChecked());
    PsiOptions::instance()->setOption("options.contactlist.autohide-interval", d->sb_hideInterval->value());

    PsiOptions::instance()->setOption("options.ui.contactlist.show-recent-chats", d->ck_recentChats->isChecked());

    // enabled icons
    PsiOptions::instance()->setOption("options.ui.contactlist.avatars.show", d->ck_showAvatarIcons->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.show-mood-icons", d->ck_showMoodIcons->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.show-activity-icons",
                                      d->ck_showActivityIcons->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.show-geolocation-icons",
                                      d->ck_showGeoLocationIcons->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.show-tune-icons", d->ck_showTuneIcons->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.show-client-icons", d->ck_showClientIcons->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.show-all-client-icons",
                                      (d->cb_showAllClientIcons->currentIndex() == 0) ? true : false);

    // avatars settings
    PsiOptions::instance()->setOption("options.ui.contactlist.avatars.size", d->sb_avatarsSize->value());
    PsiOptions::instance()->setOption("options.ui.contactlist.avatars.radius", d->sb_avatarsRadius->value());
    PsiOptions::instance()->setOption("options.ui.contactlist.avatars.avatars-at-left",
                                      d->ck_avatarsAtLeft->isChecked());
    PsiOptions::instance()->setOption("options.ui.contactlist.status-icon-over-avatar",
                                      d->ck_iconOverAvatar->isChecked());
}

void OptionsTabRosterMain::restoreOptions()
{
    if (!w)
        return;

    OptRosterMainUI *d = static_cast<OptRosterMainUI *>(w);

    d->ck_alwaysOnTop->setChecked(PsiOptions::instance()->getOption("options.ui.contactlist.always-on-top").toBool());
    d->ck_autoRosterSize->setChecked(
        PsiOptions::instance()->getOption("options.ui.contactlist.automatically-resize-roster").toBool());
    d->ck_pendingFirst->setChecked(PsiOptions::instance()->getOption("options.ui.contactlist.pending-events-first").toBool());
    d->ck_useleft->setChecked(PsiOptions::instance()->getOption("options.ui.contactlist.use-left-click").toBool());
    d->ck_useleft->setVisible(false);
    d->ck_showMenubar->setChecked(PsiOptions::instance()->getOption("options.ui.contactlist.show-menubar").toBool());
    d->ck_roster_avatar->setChecked(
        PsiOptions::instance()->getOption("options.ui.contactlist.show-avatar-frame").toBool());
    d->sb_hideInterval->setValue(PsiOptions::instance()->getOption("options.contactlist.autohide-interval").toInt());

    // enabled icons
    d->ck_recentChats->setChecked(PsiOptions::instance()->getOption("options.ui.contactlist.show-recent-chats").toBool());
    d->ck_showAvatarIcons->setChecked(
        PsiOptions::instance()->getOption("options.ui.contactlist.avatars.show").toBool());
    d->ck_showMoodIcons->setChecked(
        PsiOptions::instance()->getOption("options.ui.contactlist.show-mood-icons").toBool());
    d->ck_showActivityIcons->setChecked(
        PsiOptions::instance()->getOption("options.ui.contactlist.show-activity-icons").toBool());
    d->ck_showGeoLocationIcons->setChecked(
        PsiOptions::instance()->getOption("options.ui.contactlist.show-geolocation-icons").toBool());
    d->ck_showTuneIcons->setChecked(
        PsiOptions::instance()->getOption("options.ui.contactlist.show-tune-icons").toBool());
    d->ck_showClientIcons->setChecked(
        PsiOptions::instance()->getOption("options.ui.contactlist.show-client-icons").toBool());
    d->cb_showAllClientIcons->setEnabled(
        PsiOptions::instance()->getOption("options.ui.contactlist.show-client-icons").toBool());
    d->cb_showAllClientIcons->setCurrentIndex(
        PsiOptions::instance()->getOption("options.ui.contactlist.show-all-client-icons").toBool() ? 0 : 1);
    // avatars settings
    d->sb_avatarsSize->setValue(PsiOptions::instance()->getOption("options.ui.contactlist.avatars.size").toInt());
    d->sb_avatarsRadius->setValue(PsiOptions::instance()->getOption("options.ui.contactlist.avatars.radius").toInt());
    d->ck_avatarsAtLeft->setChecked(
        PsiOptions::instance()->getOption("options.ui.contactlist.avatars.avatars-at-left").toBool());
    d->ck_iconOverAvatar->setChecked(
        PsiOptions::instance()->getOption("options.ui.contactlist.status-icon-over-avatar").toBool());
}
