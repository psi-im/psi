#include "opt_messages_common.h"

#include "filesharingmanager.h"
#include "mediadownloadpolicy.h"

#include "psioptions.h"
#include "ui_opt_messages_common.h"

#include <QLocale>
#include <QWidget>

static QString autoDownloadText(quint64 size)
{
    if (!size)
        return OptionsTabMsgCommon::tr("Never, only when asked");
    // Whole units for the offered sizes, exact ones for a size set by hand.
    const int precision = MediaDownloadPolicy::choices().contains(size) ? 0 : 2;
    return OptionsTabMsgCommon::tr("Up to %1").arg(QLocale().formattedDataSize(qint64(size), precision));
}

class OptMsgCommonUI : public QWidget, public Ui::OptMsgCommon {
public:
    OptMsgCommonUI() : QWidget() { setupUi(this); }
};

OptionsTabMsgCommon::OptionsTabMsgCommon(QObject *parent) :
    OptionsTab(parent, "common", "", tr("Common"), tr("Сommon options for messages section"), "psi/advanced"),
    w_(nullptr), psi_(nullptr)
{
}

OptionsTabMsgCommon::~OptionsTabMsgCommon() { }

QWidget *OptionsTabMsgCommon::widget()
{
    if (w_) {
        return nullptr;
    }

    w_ = new OptMsgCommonUI();

    OptMsgCommonUI *d = static_cast<OptMsgCommonUI *>(w_);

    connect(d->ck_tabChats, &QCheckBox::toggled, d->cb_tabGrouping, &QComboBox::setEnabled);
    connect(d->ck_tabChats, &QCheckBox::toggled, d->cb_tabMdlClick, &QComboBox::setEnabled);
    connect(d->ck_tabChats, &QCheckBox::toggled, d->cb_tabDblClick, &QComboBox::setEnabled);
    const auto updateTabControls = [d]() {
        const bool combined = d->ck_tabChats->isChecked() && d->cb_tabGrouping->currentIndex() == 4;
        d->ck_tabsInRoster->setEnabled(combined);
        const bool showTabBar = d->ck_tabChats->isChecked() && !(combined && d->ck_tabsInRoster->isChecked());
        d->ck_showTabButtons->setEnabled(showTabBar);
        d->tabWidths->setEnabled(showTabBar);
    };
    connect(d->ck_tabChats, &QCheckBox::toggled, d, updateTabControls);
    connect(d->ck_tabsInRoster, &QCheckBox::toggled, d, updateTabControls);
    connect(d->cb_tabGrouping, qOverload<int>(&QComboBox::currentIndexChanged), d, updateTabControls);
    updateTabControls();
    connect(d->ck_tabChats, &QCheckBox::toggled, d->ck_minimizeOnClose, &QCheckBox::setEnabled);
    connect(d->ck_tabChats, &QCheckBox::toggled, d->ck_tabShortcuts, &QCheckBox::setEnabled);

    connect(d->pb_clearPartial, &QPushButton::clicked, this, [this, d] {
        if (!psi_)
            return;
        d->pb_clearPartial->setEnabled(false);
        d->lb_partialResult->setText(tr("Deleting incomplete files…"));
        const QPointer<OptMsgCommonUI> guard(d);
        psi_->fileSharingManager()->removeIncomplete([guard](quint64 freed, const QString &error) {
            if (!guard)
                return;
            guard->pb_clearPartial->setEnabled(true);
            guard->lb_partialResult->setText(error.isEmpty()
                                                 ? OptionsTabMsgCommon::tr("Freed %1. Files in use were kept.")
                                                       .arg(QLocale().formattedDataSize(qint64(freed)))
                                                 : error);
        });
    });
    d->ck_tabChats->setToolTip(tr("Makes Psi open chats in a tabbed window."));
    const QString previewHint = tr("Show images and inline audio and video players."
                                   " When disabled, media is shown as file cards and downloaded only on request.");
    d->ck_showPreviews->setToolTip(previewHint);
    d->ck_showGroupchatPreviews->setToolTip(previewHint);
    for (auto *combo : { d->cb_autoDownloadChats, d->cb_autoDownloadGroupchats }) {
        for (const quint64 size : MediaDownloadPolicy::choices())
            combo->addItem(autoDownloadText(size), qulonglong(size));
    }
    connect(d->ck_showPreviews, &QCheckBox::toggled, d->cb_autoDownloadChats, &QComboBox::setEnabled);
    connect(d->ck_showPreviews, &QCheckBox::toggled, d->lb_autoDownloadChats, &QLabel::setEnabled);
    connect(d->ck_showGroupchatPreviews, &QCheckBox::toggled, d->cb_autoDownloadGroupchats, &QComboBox::setEnabled);
    connect(d->ck_showGroupchatPreviews, &QCheckBox::toggled, d->lb_autoDownloadGroupchats, &QLabel::setEnabled);
    d->cb_autoDownloadChats->setToolTip(
        tr("Pictures, voice messages and other media from contacts in your roster, and from your other"
           " devices, are downloaded and shown right away up to this size. Larger files and files from"
           " anyone else are downloaded only when you ask."));
    d->cb_autoDownloadGroupchats->setToolTip(
        tr("Media in group chats is downloaded and shown right away up to this size, whoever sent it."
           " Larger files are downloaded only when you ask."));
    d->ck_showCounter->setToolTip(tr("Show the number of characters in your message."
                                     " This can be useful when using an SMS transport."));
    d->ck_contactsMessageFormatting->setToolTip(
        tr("If enabled, Psi will display incoming messages using the contact's formatting, provided through "
           "the deprecated XHTML-IM extension (XEP-0071)."));
    d->ck_sendHtmlsMessageFormatting->setToolTip(
        tr("If enabled, Psi will include formatting in outgoing messages using XHTML-IM (XEP-0071). "
           "This extension is deprecated and poorly supported."));

    for (auto *combo : { d->cb_tabMdlClick, d->cb_tabDblClick }) {
        combo->addItem(tr("Do nothing"), QStringLiteral("none"));
        combo->addItem(tr("Hide tab"), QStringLiteral("hide"));
        combo->addItem(tr("Close tab"), QStringLiteral("close"));
        combo->addItem(tr("Detach tab"), QStringLiteral("detach"));
    }

    return w_;
}

void OptionsTabMsgCommon::applyOptions()
{
    if (!w_) {
        return;
    }

    OptMsgCommonUI *d = static_cast<OptMsgCommonUI *>(w_);
    PsiOptions     *o = PsiOptions::instance();
    o->setOption("options.ui.message.show-character-count", d->ck_showCounter->isChecked());
    o->setOption("options.html.chat.render", d->ck_contactsMessageFormatting->isChecked());
    o->setOption("options.html.chat.send", d->ck_sendHtmlsMessageFormatting->isChecked());
    o->setOption("options.media.audio-message", d->ck_audioMessage->isChecked());
    if (d->ck_tabsInRoster->isEnabled())
        o->setOption("options.ui.tabs.in-roster", d->ck_tabsInRoster->isChecked());
    if (d->ck_showTabButtons->isEnabled())
        o->setOption("options.ui.tabs.show-tab-buttons", d->ck_showTabButtons->isChecked());

    if (!d->tabWidths->isHidden() && d->tabWidths->isEnabled()) {
        o->setOption("options.ui.tabs.pinned-width", d->sb_pinnedWidth->value());
        o->setOption("options.ui.tabs.max-label-length", d->sb_normalLimit->value());
    }
    o->setOption("options.ui.tabs.use-tabs", d->ck_tabChats->isChecked());
    if (d->cb_tabGrouping->isEnabled()) {
        QString tabGrouping;
        int     idx = d->cb_tabGrouping->currentIndex();
        switch (idx) {
        case 0:
            tabGrouping = "C";
            break;
        case 1:
            tabGrouping = "M";
            break;
        case 2:
            tabGrouping = "C:M";
            break;
        case 3:
            tabGrouping = "CM";
            break;
        case 4:
            tabGrouping = "ACM";
            break;
        }
        if (!tabGrouping.isEmpty()) {
            o->setOption("options.ui.tabs.grouping", tabGrouping);
        } else {
            if (d->cb_tabGrouping->count() == 6) {
                d->cb_tabGrouping->removeItem(5);
            }
        }
    }

    o->setOption("options.ui.tabs.minimize-on-close", d->ck_minimizeOnClose->isChecked());
    if (d->ck_tabShortcuts->isEnabled())
        o->setOption("options.ui.tabs.use-tab-shortcuts", d->ck_tabShortcuts->isChecked());
    o->setOption("options.media.incomplete-max-age-days", d->sb_partialDays->value());
    o->setOption("options.ui.muc.show-previews", d->ck_showGroupchatPreviews->isChecked());
    o->setOption("options.ui.chat.show-previews", d->ck_showPreviews->isChecked());
    // The options tree stores these as int, as declared in default.xml
    o->setOption("options.ui.chat.auto-download-size", d->cb_autoDownloadChats->currentData().toInt());
    o->setOption("options.ui.muc.auto-download-size", d->cb_autoDownloadGroupchats->currentData().toInt());
    if (d->cb_tabMdlClick->isEnabled())
        o->setOption("options.ui.tabs.mouse-middle-button", d->cb_tabMdlClick->currentData());
    if (d->cb_tabDblClick->isEnabled())
        o->setOption("options.ui.tabs.mouse-doubleclick-action", d->cb_tabDblClick->currentData());
}

void OptionsTabMsgCommon::restoreOptions()
{
    if (!w_) {
        return;
    }

    OptMsgCommonUI *d = static_cast<OptMsgCommonUI *>(w_);
    PsiOptions     *o = PsiOptions::instance();
    d->sb_partialDays->setValue(o->getOption("options.media.incomplete-max-age-days").toInt());
    d->ck_showCounter->setChecked(o->getOption("options.ui.message.show-character-count").toBool());
    d->ck_contactsMessageFormatting->setChecked(o->getOption("options.html.chat.render", true).toBool());
    d->ck_sendHtmlsMessageFormatting->setChecked(o->getOption("options.html.chat.send", true).toBool());
    d->ck_tabsInRoster->setChecked(o->getOption("options.ui.tabs.in-roster").toBool());
    d->ck_showTabButtons->setChecked(o->getOption("options.ui.tabs.show-tab-buttons").toBool());
    d->ck_tabChats->setChecked(o->getOption("options.ui.tabs.use-tabs").toBool());
    d->cb_tabGrouping->setEnabled(o->getOption("options.ui.tabs.use-tabs").toBool());
    d->ck_audioMessage->setChecked(o->getOption("options.media.audio-message").toBool());
    QString tabGrouping = o->getOption("options.ui.tabs.grouping").toString();
    bool    custom      = false;
    if (tabGrouping == "C") {
        d->cb_tabGrouping->setCurrentIndex(0);
    } else if (tabGrouping == "M") {
        d->cb_tabGrouping->setCurrentIndex(1);
    } else if (tabGrouping == "C:M") {
        d->cb_tabGrouping->setCurrentIndex(2);
    } else if (tabGrouping == "CM") {
        d->cb_tabGrouping->setCurrentIndex(3);
    } else if (tabGrouping == "ACM") {
        d->cb_tabGrouping->setCurrentIndex(4);
    } else {
        if (d->cb_tabGrouping->count() == 6) {
            d->cb_tabGrouping->setCurrentIndex(5);
        } else {
            d->cb_tabGrouping->setCurrentIndex(-1);
        }
        custom = true;
    }
    if (!custom && d->cb_tabGrouping->count() == 6) {
        d->cb_tabGrouping->removeItem(5);
    }
    d->ck_minimizeOnClose->setEnabled(d->ck_tabChats->isChecked());
    d->ck_minimizeOnClose->setChecked(o->getOption("options.ui.tabs.minimize-on-close").toBool());
    d->tabWidths->setVisible(o->getOption("options.ui.tabs.multi-rows").toBool());
    d->sb_pinnedWidth->setValue(o->getOption("options.ui.tabs.pinned-width").toInt());
    d->sb_normalLimit->setValue(o->getOption("options.ui.tabs.max-label-length").toInt());
    d->ck_tabShortcuts->setChecked(o->getOption("options.ui.tabs.use-tab-shortcuts").toBool());
    d->ck_showPreviews->setChecked(o->getOption("options.ui.chat.show-previews").toBool());
    d->ck_showGroupchatPreviews->setChecked(o->getOption("options.ui.muc.show-previews").toBool());
    const auto selectSize = [](QComboBox *combo, qulonglong size) {
        int at = combo->findData(size);
        if (at < 0) { // a size set by hand in the options tree
            combo->addItem(autoDownloadText(size), size);
            at = combo->count() - 1;
        }
        combo->setCurrentIndex(at);
    };
    selectSize(d->cb_autoDownloadChats, o->getOption("options.ui.chat.auto-download-size").toULongLong());
    selectSize(d->cb_autoDownloadGroupchats,
               o->getOption("options.ui.muc.auto-download-size").toULongLong());
    const bool previews = d->ck_showPreviews->isChecked();
    d->lb_autoDownloadChats->setEnabled(previews);
    d->cb_autoDownloadChats->setEnabled(previews);
    const bool groupchatPreviews = d->ck_showGroupchatPreviews->isChecked();
    d->lb_autoDownloadGroupchats->setEnabled(groupchatPreviews);
    d->cb_autoDownloadGroupchats->setEnabled(groupchatPreviews);

    const auto selectAction = [](QComboBox *combo, const QString &action) {
        const int index = combo->findData(action);
        if (index >= 0)
            combo->setCurrentIndex(index);
    };
    selectAction(d->cb_tabMdlClick, o->getOption("options.ui.tabs.mouse-middle-button").toString());
    selectAction(d->cb_tabDblClick, o->getOption("options.ui.tabs.mouse-doubleclick-action").toString());
}

void OptionsTabMsgCommon::setData(PsiCon *psi, QWidget *) { psi_ = psi; }

bool OptionsTabMsgCommon::stretchable() const { return true; }
