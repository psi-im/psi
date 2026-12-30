#include "opt_chat.h"
#include "ChatToolbarIcons.h"
#include "chattimestamp.h"

#include "common.h"
#include "psioptions.h"
#include "shortcutmanager.h"
#include "ui_opt_chat.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>

class OptChatUI : public QWidget, public Ui::OptChat {
public:
    OptChatUI() : QWidget() { setupUi(this); }
};

//----------------------------------------------------------------------------
// OptionsTabChat
//----------------------------------------------------------------------------

OptionsTabChat::OptionsTabChat(QObject *parent) :
    OptionsTab(parent, "chat", "", tr("Chat"), tr("Configure the chat dialog"), "psi/start-chat"), w(nullptr),
    bg_defAct(nullptr)
{
}

OptionsTabChat::~OptionsTabChat()
{
    if (bg_defAct)
        delete bg_defAct;
}

QWidget *OptionsTabChat::widget()
{
    if (w)
        return nullptr;

    w            = new OptChatUI();
    OptChatUI *d = static_cast<OptChatUI *>(w);

    bg_defAct = new QButtonGroup;
    bg_defAct->setExclusive(true);
    bg_defAct->addButton(d->rb_defActMsg);
    bg_defAct->addButton(d->rb_defActChat);

    d->rb_defActMsg->setToolTip(tr("Make the default action open a normal message window."));
    d->rb_defActChat->setToolTip(tr("Make the default action open a chat window."));
    d->ck_chatSoftReturn->setToolTip(tr("<P>When checked, pressing Enter in a chat window will send your message."
                                        "  You must use Shift+Enter in order to create a newline in the chat message."
                                        "  If unchecked, messages are sent by pressing Alt-S or Control-Enter, just "
                                        "as they are with regular messages.</P>"));
    d->ck_alertOpenChats->setToolTip(tr("Normally, Psi will not alert you when a new chat message"
                                        " is received in a chat window that is already open."
                                        "  Check this option if you want to receive these alerts anyway."));
    d->ck_raiseChatWindow->setToolTip(
        tr("Makes Psi bring an open chat window to the front of your screen when you receive a new message."
           " It does not take the keyboard focus, so it will not interfere with your work."));
    d->ck_switchTabOnMessage->setToolTip(
        tr("Makes Psi switch tab on active tabbed window when you receive a new message."
           " It does not take the keyboard focus, so it will not interfere with your work."));
    d->ck_smallChats->setToolTip(tr("Makes Psi open chat windows in compact mode."));
    d->cb_chatIconSize->addItem(tr("Automatic"), 0);
    for (int size : { 16, 20, 24, 28, 32, 40, 48, 64 })
        d->cb_chatIconSize->addItem(tr("%1 px").arg(size), size);
    d->cb_timestampMode->addItem(tr("Time (HH:mm)"), ChatTimestamp::optionValue(ChatTimestamp::Mode::Clock));
    d->cb_timestampMode->addItem(tr("Relative (5 minutes ago)"), ChatTimestamp::optionValue(ChatTimestamp::Mode::Relative));
    d->cb_timestampMode->setToolTip(tr("Use one timestamp format in chats, group chats and reply previews, regardless of the message theme."));

    return w;
}

void OptionsTabChat::applyOptions()
{
    if (!w)
        return;

    OptChatUI *d = static_cast<OptChatUI *>(w);

    PsiOptions *o = PsiOptions::instance();
    if (d->rb_defActMsg->isEnabled())
        o->setOption("options.messages.default-outgoing-message-type", d->rb_defActMsg->isChecked() ? "message" : "chat");
    o->setOption("options.ui.chat.alert-for-already-open-chats", d->ck_alertOpenChats->isChecked());
    o->setOption("options.ui.chat.raise-chat-windows-on-new-messages", d->ck_raiseChatWindow->isChecked());
    o->setOption("options.ui.chat.switch-tab-on-new-messages", d->ck_switchTabOnMessage->isChecked());
    o->setOption(ChatToolbarIcons::OptionKey, d->cb_chatIconSize->currentData().toInt());
    o->setOption("options.ui.chat.open-links-on-click", d->ck_openLinksOnClick->isChecked());
    o->setOption("options.ui.chat.smooth-scrolling", d->ck_smoothScrolling->isChecked());
    o->setOption("options.ui.chat.show-reactions", d->ck_showReactions->isChecked());
    o->setOption("options.ui.chat.use-small-chats", d->ck_smallChats->isChecked());
    o->setOption(QString::fromLatin1(ChatTimestamp::OptionKey), d->cb_timestampMode->currentData().toString());
    o->setOption("options.ui.chat.show-status-changes", d->ck_showStatusChanges->isChecked());
    o->setOption("options.ui.chat.status-with-priority", d->ck_showStatusPriority->isChecked());

    // Soft return.
    // Only update this if the value actually changed, or else custom presets
    // might go lost.
    bool soft = ShortcutManager::instance()->shortcuts("chat.send").contains(QKeySequence(Qt::Key_Return));
    if (soft != d->ck_chatSoftReturn->isChecked()) {
        QVariantList vl;
        if (d->ck_chatSoftReturn->isChecked()) {
            vl << QVariant::fromValue(QKeySequence(Qt::Key_Enter)) << QVariant::fromValue(QKeySequence(Qt::Key_Return));
        } else {
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
            vl << QVariant::fromValue(QKeySequence(quint32(Qt::Key_Enter) | quint32(Qt::CTRL)))
               << QVariant::fromValue(QKeySequence(quint32(Qt::CTRL) | quint32(Qt::Key_Return)));
#else
            vl << QVariant::fromValue(QKeySequence(QKeyCombination(Qt::CTRL, Qt::Key_Enter)))
               << QVariant::fromValue(QKeySequence(QKeyCombination(Qt::CTRL, Qt::Key_Return)));
#endif
        }
        o->setOption("options.shortcuts.chat.send", vl);
    }
    o->setOption("options.ui.chat.history.preload-history-size", d->sb_msgHistCount->value());
}

void OptionsTabChat::restoreOptions()
{
    if (!w)
        return;

    OptChatUI *d = static_cast<OptChatUI *>(w);

    PsiOptions *o = PsiOptions::instance();
    d->rb_defActMsg->setEnabled(PsiOptions::singleMessagesEnabled());
    (PsiOptions::defaultToSingleMessage() ? d->rb_defActMsg : d->rb_defActChat)->setChecked(true);
    d->ck_alertOpenChats->setChecked(o->getOption("options.ui.chat.alert-for-already-open-chats").toBool());
    d->ck_raiseChatWindow->setChecked(o->getOption("options.ui.chat.raise-chat-windows-on-new-messages").toBool());
    d->ck_switchTabOnMessage->setChecked(o->getOption("options.ui.chat.switch-tab-on-new-messages").toBool());
    const int iconIndex = d->cb_chatIconSize->findData(o->getOption(ChatToolbarIcons::OptionKey).toInt());
    d->cb_chatIconSize->setCurrentIndex(qMax(0, iconIndex));
    d->ck_openLinksOnClick->setChecked(o->getOption("options.ui.chat.open-links-on-click").toBool());
    d->ck_smoothScrolling->setChecked(o->getOption("options.ui.chat.smooth-scrolling").toBool());
    d->ck_showReactions->setChecked(o->getOption("options.ui.chat.show-reactions").toBool());
    d->ck_smallChats->setChecked(o->getOption("options.ui.chat.use-small-chats").toBool());
    const QString timeMode = ChatTimestamp::optionValue(ChatTimestamp::fromOption(
        o->getOption(QString::fromLatin1(ChatTimestamp::OptionKey)).toString()));
    d->cb_timestampMode->setCurrentIndex(d->cb_timestampMode->findData(timeMode));
    d->ck_showStatusChanges->setChecked(o->getOption("options.ui.chat.show-status-changes").toBool());
    d->ck_showStatusPriority->setChecked(o->getOption("options.ui.chat.status-with-priority").toBool());

    d->ck_chatSoftReturn->setChecked(
        ShortcutManager::instance()->shortcuts("chat.send").contains(QKeySequence(Qt::Key_Return)));
    d->sb_msgHistCount->setValue(o->getOption("options.ui.chat.history.preload-history-size").toInt());
}
