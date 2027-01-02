/*
 * groupchatdlg.cpp - dialogs for handling groupchat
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

// TODO: Move all the 'logic' of groupchats into MUCManager

#include "groupchatdlg.h"
#include "ChatToolbarIcons.h"
#include "widgets/MamHistoryLog.h"
#include "mucmetadatalog.h"

#include "avatars.h"
#include "avcall/avcall.h"
#include "bookmarkmanager.h"
#include "contactsettings.h"
#include "chatmediaviewersource.h"
#include "chatviewcommon.h"
#include "coloropt.h"
#include "eventdb.h"
#include "filesharingmanager.h"
#include "filesharingpublication.h"
#include "gcuserview.h"
#include "groupchattopicdlg.h"
#include "historysync.h"
#include "iconaction.h"
#include "iconselect.h"
#include "iconwidget.h"
#include "iris/xmpp_forwarding.h"
#include "iris/xmpp_mammanager.h"
#include "iris/xmpp-im/xmpp_moderation.h"
#include "iris/xmpp_xmlcommon.h"
#include "languagemanager.h"
#include "lastactivitytask.h"
#include "mcmdmanager.h"
#include "mcmdsimplesite.h"
#include "messagefileshares.h"
#include "messageforward.h"
#include "messageview.h"
#include "msgmle.h"
#include "mucalertpolicy.h"
#include "mucconfigdlg.h"
#include "mucmanager.h"
#include "mucreasonseditor.h"
#include "mucinvite.h"
#include "nativechathistory.h"
#include "nativechattheme.h"
#include "pixmapratiolabel.h"
#include "widgets/MamChatWidget.h"
#ifdef PSI_PLUGINS
#include "pluginmanager.h"
#endif
#include "iris/xmpp_caps.h"
#include "iris/xmpp_message.h"
#include "iris/xmpp_stanza.h"
#include "iris/xmpp_tasks.h"
#include "iris/xmpp_vcard4.h"
#include "popupmanager.h"
#include "psiaccount.h"
#include "psidisplayedsync.h"
#include "psiencryptioncontroller.h"
#include "iris/xmpp_encryption.h"
#include "psiactionlist.h"
#include "psicon.h"
#ifdef PSI_RC_MUC_RUNTIME_TEST
#include "psicontact.h"
#endif
#include "psicontactlist.h"
#include "psievent.h"
#include "psiiconset.h"
#include "psioptions.h"
#include "psirichtext.h"
#include "psitooltip.h"
#include "shortcutmanager.h"
#include "statusdlg.h"
#include "tabcompletion.h"
#include "tabdlg.h"
#include "textutil.h"
#include "typeaheadfind.h"
#include "urlobject.h"
#include "userlist.h"
#include "vcardfactory.h"

#include <QCheckBox>
#include <QClipboard>
#include <QCursor>
#include <QEvent>
#include <QFormLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QList>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QScrollBar>
#include <QPushButton>
#include <QTextCursor>
#include <QLoggingCategory>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <utility>
#include <optional>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

#define MCMDMUC "https://psi-im.org/ids/mcmd#mucmain"
#define MCMDMUCNICK "https://psi-im.org/ids/mcmd#mucnick"

static const QString geometryOption = "options.ui.muc.size";

//----------------------------------------------------------------------------
// StatusPingTask
//----------------------------------------------------------------------------
#include "filesharedlg.h"
#include "iris/xmpp_xmlcommon.h"

Q_LOGGING_CATEGORY(roomSendTiming, "psi.muc.send.timing", QtWarningMsg)

class StatusPingTask : public Task {
    Q_OBJECT
public:
    StatusPingTask(const Jid &myjid, Task *parent) : Task(parent), myjid_(myjid) { }

    void onGo()
    {
        iq_ = createIQ(doc(), "get", myjid_.full(), id());

        QDomElement ping = doc()->createElementNS("urn:xmpp:ping", "ping");
        iq_.appendChild(ping);
        timeout.setSingleShot(true);
        timeout.setInterval(35 * 1000);
        connect(&timeout, SIGNAL(timeout()), SLOT(timeout_triggered()));
        timeout.start();
        send(iq_);
    }

    bool take(const QDomElement &x)
    {
        if (!iqVerify(x, myjid_, id())) // , "urn:xmpp:ping"
            return false;

        if (x.attribute("type") == "result") {
            // something bad, we never reply to this stanza so someone
            // else got it.
            // FIXME seems to be no longer true
            // emit result(NotUs, id());
            emit result(LoggedIn, id());
            setSuccess();
        } else if (x.attribute("type") == "get") {
            // All went well!
            emit result(LoggedIn, id());
            setSuccess();
        } else {
            QDomElement tag = x.firstChildElement("error");
            if (tag.isNull()) {
                emit result(OtherErr, id());
            } else {
                XMPP::Stanza::Error err;
                err.fromXml(tag, client()->stream().baseNS());
                if (err.condition == XMPP::Stanza::Error::ErrorCond::ItemNotFound) {
                    emit result(NoSuch, id()); // Nick changed: not evidence of a lost join.
                } else if (err.condition == XMPP::Stanza::Error::ErrorCond::ServiceUnavailable
                           || err.condition == XMPP::Stanza::Error::ErrorCond::FeatureNotImplemented) {
                    emit result(LoggedIn, id()); // Routed to an occupant client without XEP-0199.
                } else if (err.condition == XMPP::Stanza::Error::ErrorCond::RemoteServerNotFound
                           || err.condition == XMPP::Stanza::Error::ErrorCond::RemoteServerTimeout) {
                    emit result(Timeout, id()); // Unknown state: don't rejoin blindly.
                } else if (err.condition == XMPP::Stanza::Error::ErrorCond::NotAcceptable
                           || err.condition == XMPP::Stanza::Error::ErrorCond::NotAllowed
                           || err.condition == XMPP::Stanza::Error::ErrorCond::BadRequest) {
                    emit result(NotOccupant, id());
                } else {
                    emit result(OtherErr, id());
                }
                setSuccess();
            }
        }
        return true;
    }

    enum Result { NotOccupant, Timeout, NotUs, NoSuch, LoggedIn, OtherErr };

signals:
    void result(StatusPingTask::Result res, QString id);

private slots:
    void timeout_triggered()
    {
        emit result(Timeout, id());
        setSuccess();
    }

private:
    QDomElement iq_;
    Jid         myjid_;
    QString     xid;
    QTimer      timeout;
};

//----------------------------------------------------------------------------
// GCMainDlg
//----------------------------------------------------------------------------
class GCMainDlg::Private : public QObject, public MCmdProviderIface {
    Q_OBJECT
public:
    enum { Connecting, Connected, Idle, ForcedLeave };
    enum { TitleBM, TitleDisco, TitleVCard, TitleJid, TitleNone };
    Private(GCMainDlg *d) : mCmdManager(&mCmdSite), tabCompletion(this)
    {
        dlg           = d;
        nickSeparator = ":";
        nonAnonymous  = false;
        alert         = false;

        trackBar = false;
        mCmdManager.registerProvider(this);
        actions = new ActionList("", 0, false);
        selfPingIdle_.setSingleShot(true);
        selfPingIdle_.setInterval(15 * 60 * 1000);
#ifdef PSI_RC_MUC_RUNTIME_TEST
        // Only the disposable integration build can shorten the idle timer.
        const int testInterval = qEnvironmentVariableIntValue("PSI_RC_MUC_PING_INTERVAL_MS");
        if (testInterval > 0)
            selfPingIdle_.setInterval(testInterval);
#endif
        connect(&selfPingIdle_, &QTimer::timeout, this, &Private::automaticSelfPing);
    }

    ~Private() { delete actions; }

    GCMainDlg                             *dlg;
    int                                    state;
    bool                                   technicalRemoval = false;
    int                                    mucNameSource;
    MUCManager                            *mucManager;
    GCUserModel                           *usersModel;
    QString                                self, prev_self;
    QString                                mucName, discoMucName, discoMucDescription, vcardMucName;
    QString                                password;
    QMap<LanguageManager::LangId, QString> subjectMap;
    QString                                lastTopic;
    ChatViewCommon                         nicknameColors; // Native MUC color policy.
    QDateTime                              lastMsgTime;
    bool                                   nonAnonymous; // got status code 100 ?
    ActionList                            *actions;
    IconAction                            *act_bookmark, *act_pastesend;
    TypeAheadFindBar                      *typeahead;
    // #ifdef WHITEBOARDING
    //     IconAction *act_whiteboard;
    // #endif
    QAction *act_send, *act_scrollup, *act_scrolldown, *act_close;
    QAction *act_mini_cmd, *act_nick, *act_hide, *act_copy_muc_jid, *act_invite;
    QAction *act_minimize;

    MCmdSimpleSite mCmdSite;
    MCmdManager    mCmdManager;

    QString nickSeparator; // equals ":"

    QMenu *pm_settings;
    int    pending;
    int    hPending; // highlight pending
    bool   connecting;
    bool   alert;
    bool   gcSelfPresenceSupported = false;
    bool   gcSelfAvatarRequested   = false; // when self presence is not supported
    bool   forceQuit               = false; // ignore hide-when-closing option
    QTimer selfPingIdle_;
    bool selfPingPending_ = false;
    QTimer occupantMetadataTimer_;
    XMPP::Features roomFeatures;
    bool initialRosterReady_ = false;
    QHash<QString, QByteArray> requestedAvatars_;
    // Bound optional attempts for a room session, including failed hashes.
    QSet<QString> requestedCaps_;
    static constexpr int MaxOptionalCapsAttempts = 4096;
    std::optional<Status> pendingRoomAvatar_;

    QStringList hist;
    int         histAt;

    QPointer<MUCConfigDlg>      configDlg;
    QPointer<GroupchatTopicDlg> topicDlg;

    int logSize;
    int rosterSize;
    int rosterRestoreSize = 150; // The participant list's width before it was hidden.

    int logHeight;
    int chateditHeight;

public:
    bool trackBar;
    bool tabmode;

public:
    ChatEdit *mle() const { return dlg->ui_.mle->chatEdit(); }

public slots:
    void addEmoticon(QString text, QString iconName)
    {
        if (!dlg->isActiveTab())
            return;

        PsiRichText::addEmoticon(mle(), text, iconName);
    }

    void sp_result(StatusPingTask::Result res, QString id)
    {
        // qDebug() << res;
        QString base = QString("Done Status ping (id=%1) ").arg(id);
        switch (res) {
        case StatusPingTask::NotOccupant:
            dlg->appendSysMsg(base + "NotOccupant", false);
            break;
        case StatusPingTask::Timeout:
            dlg->appendSysMsg(base + "Timeout", false);
            break;
        case StatusPingTask::NotUs:
            dlg->appendSysMsg(base + "NotUs", false);
            break;
        case StatusPingTask::NoSuch:
            dlg->appendSysMsg(base + "NoSuch", false);
            break;
        case StatusPingTask::LoggedIn:
            dlg->appendSysMsg(base + "LoggedIn", false);
            break;
        case StatusPingTask::OtherErr:
            dlg->appendSysMsg(base + "OtherErr", false);
            break;
        }
    }

    void version_finished()
    {
        JT_ClientVersion *version = static_cast<JT_ClientVersion *>(sender());
        if (!version->success()) {
            dlg->appendSysMsg(QString("No version information available for %1.").arg(version->jid().resource()),
                              false);
            return;
        }
        dlg->appendSysMsg(QString("Version response from %1: N: %2 V: %3 OS: %4")
                              .arg(version->jid().resource(), version->name(), version->version(), version->os()),
                          false);
    }

    void lastactivity_finished()
    {
        LastActivityTask *idle = static_cast<LastActivityTask *>(sender());

        if (!idle->success()) {
            dlg->appendSysMsg(QString("Can't determine last activity time for %1.").arg(idle->jid().resource()), false);
            return;
        }

        if (idle->status().isEmpty()) {
            dlg->appendSysMsg(
                QString("Last activity from %1 at %2").arg(idle->jid().resource(), idle->time().toString()), false);
        } else {
            dlg->appendSysMsg(QString("Last activity from %1 at %2 (%3)")
                                  .arg(idle->jid().resource(), idle->time().toString(), idle->status()),
                              false);
        }
    }

    void noteRoomActivity()
    {
        if (state == Connected && dlg->account()->isConnected() && !self.isEmpty())
            selfPingIdle_.start(); // Quiet for 15 minutes before a self-ping.
    }

    void automaticSelfPing()
    {
        if (state != Connected || !dlg->account()->isConnected() || self.isEmpty() || selfPingPending_)
            return;
        selfPingPending_ = true;
        const Jid target = dlg->jid().withResource(self);
        auto *task = new StatusPingTask(target, dlg->account()->client()->rootTask());
        connect(task, &StatusPingTask::result, this, [this](StatusPingTask::Result result, const QString &) {
            selfPingPending_ = false;
            if (state != Connected || !dlg->account()->isConnected())
                return;
            if (result == StatusPingTask::NotOccupant || result == StatusPingTask::OtherErr) {
                dlg->appendSysMsg(tr("Room membership lost; attempting to rejoin."), false);
                // A room that forgot its occupant can remain locally 'joined'.
                // Retire that state before attempting a fresh MUC join.
                dlg->account()->groupChatLeave(dlg->jid().domain(), dlg->jid().node());
                state = Idle;
                dlg->goConn();
            } else {
                if (result == StatusPingTask::Timeout)
                    selfPingIdle_.start(60 * 1000); // Uncertain; retry, don't rejoin.
                else
                    noteRoomActivity();
            }
        });
        task->go(true);
    }

    void doSPing()
    {
        Jid             full = dlg->jid().withResource(self);
        StatusPingTask *sp   = new StatusPingTask(full, dlg->account()->client()->rootTask());
        connect(sp, SIGNAL(result(StatusPingTask::Result, QString)), SLOT(sp_result(StatusPingTask::Result, QString)));
        sp->go(true);
        dlg->appendSysMsg(QString("Doing Status ping (id=%1)").arg(sp->id()), false);
    }

    void doNick()
    {
        MCmdSimpleState *state = new MCmdSimpleState(MCMDMUCNICK, tr("new nick") + '=', MCMDSTATE_UNPARSED);
        connect(state, SIGNAL(unhandled(QStringList)), SLOT(NickComplete(QStringList)));
        mCmdManager.open(state, QStringList() << self);
    }

    bool NickComplete(QStringList command)
    {
        if (command.count() > 0) {
            QString nick = command[0].trimmed();
            if (!nick.isEmpty()) {
                prev_self = self;
                self      = nick;
                dlg->account()->groupChatChangeNick(dlg->jid().domain(), dlg->jid().node(), self,
                                                    dlg->account()->status());
            }
        }
        return true;
    }

    void doMiniCmd()
    {
        if (mCmdManager.isActive())
            mCmdManager.processCommand(QString());
        else
            mCmdManager.open(new MCmdSimpleState(MCMDMUC, tr("Command") + '>'), QStringList());
    }

public:
    virtual bool mCmdTryStateTransit(MCmdStateIface *oldstate, QStringList command, MCmdStateIface *&newstate,
                                     QStringList &preset)
    {
        if (oldstate->getName() == MCMDMUC) {
            QString cmd;
            if (command.count() > 0)
                cmd = command[0].toLower();
            /*
TODO:
part [message]

Maybe?:
join <channel>{,<channel>}
query <user>
join <channel>{,<channel>} [pass{,<pass>}
    */

            if (cmd == "clear") {
                dlg->doClear();
                histAt   = 0;
                newstate = nullptr;
            } else if (cmd == "nick") {
                if (command.count() > 1) {
                    QString nick = command[1].trimmed();
                    // FIXME nick can't be empty....
                    prev_self = self;
                    self      = nick;
                    dlg->account()->groupChatChangeNick(dlg->jid().domain(), dlg->jid().node(), self,
                                                        dlg->account()->status());
                    newstate = nullptr;
                } else {
                    // FIXME DRY with doNick
                    MCmdSimpleState *state = new MCmdSimpleState("nick", tr("new nick") + '=', MCMDSTATE_UNPARSED);
                    connect(state, SIGNAL(unhandled(QStringList)), SLOT(NickComplete(QStringList)));
                    newstate = state;
                    preset   = QStringList() << self;
                }
            } else if (cmd == "sping") {
                doSPing();
                newstate = nullptr;
            } else if (cmd == "kick" && command.count() > 1) {
                command.removeFirst();
                const QString nick = command.takeFirst().trimmed();
                QString       reason;
                if (!command.isEmpty()) {
                    reason = command.join(" ");
                }
                mucManager->kick(nick, reason);
            } else if (cmd == "ban" && command.count() > 1) {
                command.removeFirst();
                QString                  nick    = command.takeFirst().trimmed();
                GCUserModel::MUCContact *contact = dlg->d->usersModel->findEntry(nick);
                if (contact && !contact->status.mucItem().jid().isEmpty()) {
                    nick = contact->status.mucItem().jid().bare();
                }
                QString reason;
                if (!command.isEmpty()) {
                    reason = command.join(" ").trimmed();
                }
                mucManager->ban(Jid(nick), reason);
            } else if (cmd == "invite" && command.count() > 1) {
                dlg->account()->actionInvite(Jid(command[1].trimmed()), dlg->jid().bare());
            } else if (cmd == "topic" && command.count() > 1) {
                command.removeFirst();
                const QString           topic = command.join(" ").trimmed();
                LanguageManager::LangId id; // no language identifier
                auto                    topicMap = dlg->d->subjectMap;
                topicMap.insert(id, topic);
                // A topic is server-maintained room state, not encrypted chat content.
                if (dlg->account()->encryptionController()->explicitlySelectedMethod(dlg->jid()).isEmpty()
                    || QMessageBox::warning(dlg, tr("Room Topic"),
                                            tr("The room topic is not end-to-end encrypted. Send it anyway?"),
                                            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
                    dlg->sendNewTopic(topicMap);
                }
            } else if (cmd == "version" && command.count() > 1) {
                QString           nick    = command[1].trimmed();
                Jid               target  = dlg->jid().withResource(nick);
                JT_ClientVersion *version = new JT_ClientVersion(dlg->account()->client()->rootTask());
                connect(version, SIGNAL(finished()), SLOT(version_finished()));
                version->get(target);
                version->go();
                newstate = nullptr;
            } else if (cmd == "idle" && command.count() > 1) {
                QString           nick   = command[1].trimmed();
                Jid               target = dlg->jid().withResource(nick);
                LastActivityTask *idle   = new LastActivityTask(target, dlg->account()->client()->rootTask());
                connect(idle, SIGNAL(finished()), SLOT(lastactivity_finished()));
                idle->go();
                newstate = nullptr;
            } else if (cmd == "quote") {
                dlg->appendSysMsg(command.join("|"), false);
                preset   = command;
                newstate = oldstate;
                return true;
            } else if (cmd == "leave") {
                dlg->leave();
            } else if (!cmd.isEmpty()) {
                return false;
            }
        } else {
            return false;
        }

        return true;
    }

    virtual QStringList mCmdTryCompleteCommand(MCmdStateIface *state, QString query, QStringList partcommand, int item)
    {
        // qDebug() << "mCmdTryCompleteCommand " << item << ":" << query;
        QStringList all;
        if (state->getName() == MCMDMUC) {
            QString spaceAtEnd = QString(QChar(0));
            if (item == 0) {
                all << "clear" + spaceAtEnd << "nick" + spaceAtEnd << "kick" + spaceAtEnd << "leave" + spaceAtEnd
                    << "ban" + spaceAtEnd << "sping" + spaceAtEnd << "version" + spaceAtEnd << "invite" + spaceAtEnd
                    << "idle" + spaceAtEnd << "quote" + spaceAtEnd << "topic" + spaceAtEnd;
            } else if (item == 1) {
                if (partcommand[0] == "version" || partcommand[0] == "idle" || partcommand[0] == "kick"
                    || partcommand[0] == "ban") {
                    all = usersModel->nickList();
                } else if (partcommand[0] == "topic") {
                    LanguageManager::LangId id;
                    all << dlg->d->subjectMap.value(id);
                }
            } else if (item == 2) {
                if (partcommand[0] == "kick" || partcommand[0] == "ban") {
                    all << PsiOptions::instance()->getOption("options.muc.reasons").toStringList();
                }
            }
        }
        QStringList res;
        for (const QString &cmd : std::as_const(all)) {
            if (cmd.startsWith(query, Qt::CaseInsensitive)) {
                res << cmd;
            }
        }
        return res;
    }

    virtual void mCmdSiteDestroyed() { }

public:
    void doTrackBar()
    {
        trackBar = false;
        dlg->nativeTimeline_->markUnreadBoundary();
    }
public:
    QString lastReferrer; // contains nick of last person, who have said "yourNick: ..."

public slots:
    /** Insert a nick FIXME called from mini roster.
     */
    void insertNick(const QString &nick)
    {
        if (nick.isEmpty())
            return;

        QTextCursor cursor(mle()->textCursor());

        mle()->setUpdatesEnabled(false);
        cursor.beginEditBlock();

        int index = cursor.position();
        cursor.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor);
        QString prev = cursor.selectedText();
        cursor.setPosition(index, QTextCursor::KeepAnchor);

        if (index > 0) {
            if (!prev.isEmpty() && !prev[0].isSpace())
                mle()->insertPlainText(" ");
            mle()->insertPlainText(nick);
        } else {
            mle()->insertPlainText(nick);
            mle()->insertPlainText(nickSeparator);
        }
        mle()->insertPlainText(" ");
        mle()->setFocus();

        cursor.endEditBlock();
        mle()->setUpdatesEnabled(true);
        mle()->viewport()->update();
    }

public:
    bool eventFilter(QObject *obj, QEvent *ev)
    {
        if (obj == mle() && ev->type() == QEvent::ShortcutOverride
            && static_cast<QKeyEvent *>(ev)->matches(QKeySequence::Copy)
            && !mle()->textCursor().hasSelection()
            && dlg->nativeTimeline_->copyCurrentTextSelection())
            return true;

        if (obj == mle() && ev->type() == QEvent::KeyPress) {
            QKeyEvent *e = static_cast<QKeyEvent *>(ev);

            if (e->key() == Qt::Key_Tab) {
                tabCompletion.tryComplete();
                return true;
            }

            tabCompletion.reset();
            return false;
        }

        return QObject::eventFilter(obj, ev);
    }

    class TabCompletionMUC : public TabCompletion {
    public:
        GCMainDlg::Private *p_;
        TabCompletionMUC(GCMainDlg::Private *p) : p_(p), nickSeparator(":") { };

        virtual void setup(QString str, int pos, int &start, int &end)
        {
            if (p_->mCmdSite.isActive()) {
                mCmdList_ = p_->mCmdManager.completeCommand(str, pos, start, end);
            } else {
                TabCompletion::setup(str, pos, start, end);
            }
        }

        virtual QStringList possibleCompletions()
        {
            if (p_->mCmdSite.isActive()) {
                return mCmdList_;
            }
            QStringList suggestedNicks;
            QStringList nicks = allNicks();

            QString postAdd = atStart_ ? nickSeparator + " " : "";

            for (const QString &nick : std::as_const(nicks)) {
                if (nick.left(toComplete_.length()).toLower() == toComplete_.toLower()) {
                    suggestedNicks << nick + postAdd;
                }
            }
            return suggestedNicks;
        };

        virtual QStringList allChoices(QString &guess)
        {
            if (p_->mCmdSite.isActive()) {
                guess = QString();
                return mCmdList_;
            }
            guess = p_->lastReferrer;
            if (!guess.isEmpty() && atStart_) {
                guess += nickSeparator + " ";
            }

            QStringList all = allNicks();

            if (atStart_) {
                QStringList::Iterator it = all.begin();
                for (; it != all.end(); ++it) {
                    *it = *it + nickSeparator + " ";
                }
            }
            return all;
        };

        QStringList allNicks() { return p_->dlg->d->usersModel->nickList(); }

        QStringList mCmdList_;

        // FIXME where to move this?
        QString nickSeparator; // equals ":"
    };

    TabCompletionMUC tabCompletion;
};

void GCMainDlg::openURL(const QString &url)
{
    if (url.startsWith("addnick://") && isActiveTab()) {
        const QString nick = QUrl::fromPercentEncoding(url.mid(14).toLatin1());
        onNickInsertClick(nick);
    }
}

void GCMainDlg::onNickInsertClick(const QString &nick)
{
    if (ui_.mle->chatEdit()->toPlainText().length() == 0) {
        ui_.mle->chatEdit()->insertPlainText(nick + QString(": "));
    } else {
        ui_.mle->chatEdit()->insertPlainText(QString(" %1 ").arg(nick));
    }
    ui_.mle->chatEdit()->setFocus();
}

void GCMainDlg::outgoingReactions(const QString &messageId, const QSet<QString> &reactions)
{
    Message m(jid());
    m.setType(Message::Type::Groupchat);
    m.setReactions({ messageId, reactions });
    m.setProcessingHints(Message::Store);
    QString id = account()->client()->genUniqueId();
    m.setId(id); // we need id early for message manipulations in chatview
    m.setTimeStamp(QDateTime::currentDateTime());
    // d->mle()->appendMessageHistory(m.body());

    emit aSend(m);
}

bool GCMainDlg::canModerateMessages() const
{
    const auto self = d->usersModel->selfContact();
    return roomInfoKnown_ && d->roomFeatures.test("urn:xmpp:message-moderate:1") && d->state == Private::Connected
        && account()->isConnected() && self && self->status.mucItem().role() == MUCItem::Moderator;
}

void GCMainDlg::sendModeratedRetraction(const QString &roomStanzaId)
{
    if (!canModerateMessages() || roomStanzaId.isEmpty())
        return;
    const Jid room(jid().bare());
    auto *task = new XMPP::ModeratedRetractionTask(account()->client()->rootTask());
    task->request(room, { room, roomStanzaId });
    connect(task, &XMPP::Task::finished, this, [this, task] {
        if (!task->success())
            appendSysMsg(tr("Could not retract a message as moderator: %1").arg(task->statusString()), true);
    });
    task->go(true);
}

void GCMainDlg::sendMessageRetraction(const QString &messageId)
{
    Message m(jid());
    m.setId(account()->client()->genUniqueId());
    m.setType(Message::Type::Groupchat);
    m.setRetraction(messageId);
    m.setProcessingHints(Message::Store);
    // QString id = account()->client()->genUniqueId();
    // m.setId(id); // we need id early for message manipulations in chatview
    // m.setTimeStamp(QDateTime::currentDateTime());
    //  d->mle()->appendMessageHistory(m.body());

    emit aSend(m);
}

void GCMainDlg::doContactContextMenu(const QString &nick)
{
    showContactContextMenu(nick, QCursor::pos());
}

void GCMainDlg::showContactContextMenu(const QString &nick, const QPoint &globalPosition)
{
    auto itm = d->usersModel->findEntry(nick);
    if (!itm) {
        // History can outlive presence. Do not offer moderation/private-MUC
        // actions against an absent (or possibly reused) occupant address.
        auto *menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->addAction(tr("%1 is not in the room").arg(nick))->setEnabled(false);
        connect(menu->addAction(tr("Insert nickname")), &QAction::triggered, this,
                [this, nick] { onNickInsertClick(nick); });
        connect(menu->addAction(tr("Copy nickname")), &QAction::triggered, this,
                [nick] { QApplication::clipboard()->setText(nick); });
        const auto real = formerParticipantAddresses_.value(nick);
        if (real.isValid() && !real.isEmpty()) {
            menu->addSeparator();
            connect(menu->addAction(tr("Copy last known address")), &QAction::triggered, this,
                    [real] { QApplication::clipboard()->setText(real.full()); });
            connect(menu->addAction(tr("User Info")), &QAction::triggered, this,
                    [this, real] { account()->actionInfo(real); });
            connect(menu->addAction(tr("Open Chat Window")), &QAction::triggered, this,
                    [this, real] { account()->actionOpenChat(real); });
        }
        menu->popup(globalPosition);
        return;
    }

    if (!d->usersModel->selfContact()) {
        qWarning() << QString("groupchatdlg.cpp: Self ('%1') not found in contactlist").arg(d->self);
        return;
    }

    const MUCItem &smi = d->usersModel->selfContact()->status.mucItem();
    const MUCItem &lmi = itm->status.mucItem();

    bool     self = d->self == itm->name;
    QAction *act;
    QMenu   *pm = new QMenu();
    act         = new QAction(IconsetFactory::icon("psi/sendMessage").icon(), tr("Send &Message"), pm);
    pm->addAction(act);
    act->setData(0);
    act->setVisible(PsiOptions::singleMessagesEnabled());
    act = new QAction(IconsetFactory::icon("psi/start-chat").icon(), tr("Open &Chat Window"), pm);
    pm->addAction(act);
    act->setData(1);

    act = new QAction(tr("E&xecute Command"), pm);
    pm->addAction(act);
    act->setData(6);

    pm->addSeparator();

    // Kick and Ban submenus
    QStringList reasons    = PsiOptions::instance()->getOption("options.muc.reasons").toStringList();
    int         cntReasons = reasons.count();
    if (cntReasons > 99)
        cntReasons = 99; // Only first 99 reasons

    QMenu *kickMenu = new QMenu(tr("&Kick"), pm);
    act             = new QAction(tr("No reason"), kickMenu);
    kickMenu->addAction(act);
    act->setData(10);
    act = new QAction(tr("Custom reason"), kickMenu);
    kickMenu->addAction(act);
    act->setData(100);
    kickMenu->addSeparator();
    bool canKick = MUCManager::canKick(smi, lmi);
    for (int i = 0; i < cntReasons; ++i) {
        act = new QAction(reasons[i], kickMenu);
        kickMenu->addAction(act);
        act->setData(101 + i);
    }
    kickMenu->setEnabled(canKick);

    QMenu *banMenu = new QMenu(tr("&Ban"), pm);
    act            = new QAction(tr("No reason"), banMenu);
    banMenu->addAction(act);
    act->setData(11);
    act = new QAction(tr("Custom reason"), banMenu);
    banMenu->addAction(act);
    act->setData(200);
    banMenu->addSeparator();
    bool canBan = MUCManager::canBan(smi, lmi);
    for (int i = 0; i < cntReasons; ++i) {
        act = new QAction(reasons[i], banMenu);
        banMenu->addAction(act);
        act->setData(201 + i);
    }
    banMenu->setEnabled(canBan);

    pm->addMenu(kickMenu);
    kickMenu->menuAction()->setEnabled(canKick);
    pm->addMenu(banMenu);
    banMenu->menuAction()->setEnabled(canBan);

    QMenu *rm = new QMenu(tr("Change Role"), pm);
    act       = new QAction(tr("Visitor"), rm);
    rm->addAction(act);
    act->setData(12);
    act->setCheckable(true);
    act->setChecked(lmi.role() == MUCItem::Visitor);
    act->setEnabled((!self || lmi.role() == MUCItem::Visitor) && MUCManager::canSetRole(smi, lmi, MUCItem::Visitor));

    act = new QAction(tr("Participant"), rm);
    rm->addAction(act);
    act->setData(13);
    act->setCheckable(true);
    act->setChecked(lmi.role() == MUCItem::Participant);
    act->setEnabled((!self || lmi.role() == MUCItem::Participant)
                    && MUCManager::canSetRole(smi, lmi, MUCItem::Participant));

    act = new QAction(tr("Moderator"), rm);
    rm->addAction(act);
    act->setData(14);
    act->setCheckable(true);
    act->setChecked(lmi.role() == MUCItem::Moderator);
    act->setEnabled((!self || lmi.role() == MUCItem::Moderator)
                    && MUCManager::canSetRole(smi, lmi, MUCItem::Moderator));
    pm->addMenu(rm);

    QMenu *am = new QMenu(tr("Change Affiliation"), pm);
    act       = am->addAction(tr("Unaffiliated"));
    act->setData(15);
    act->setCheckable(true);
    act->setChecked(lmi.affiliation() == MUCItem::NoAffiliation);
    act->setEnabled((!self || lmi.affiliation() == MUCItem::NoAffiliation)
                    && MUCManager::canSetAffiliation(smi, lmi, MUCItem::NoAffiliation));

    act = am->addAction(tr("Member"));
    act->setData(16);
    act->setCheckable(true);
    act->setChecked(lmi.affiliation() == MUCItem::Member);
    act->setEnabled((!self || lmi.affiliation() == MUCItem::Member)
                    && MUCManager::canSetAffiliation(smi, lmi, MUCItem::Member));

    act = am->addAction(tr("Administrator"));
    act->setData(17);
    act->setCheckable(true);
    act->setChecked(lmi.affiliation() == MUCItem::Admin);
    act->setEnabled((!self || lmi.affiliation() == MUCItem::Admin)
                    && MUCManager::canSetAffiliation(smi, lmi, MUCItem::Admin));

    act = am->addAction(tr("Owner"));
    act->setData(18);
    act->setCheckable(true);
    act->setChecked(lmi.affiliation() == MUCItem::Owner);
    act->setEnabled((!self || lmi.affiliation() == MUCItem::Owner)
                    && MUCManager::canSetAffiliation(smi, lmi, MUCItem::Owner));

    pm->addMenu(am);
    pm->addSeparator();
    // pm->insertItem(tr("Send &File"), 4);
    // pm->insertSeparator();
    // pm->insertItem(tr("Check &Status"), 2);

    act = new QAction(IconsetFactory::icon("psi/vCard").icon(), tr("User &Info"), pm);
    pm->addAction(act);
    act->setData(3);

#ifdef PSI_PLUGINS
    auto *pluginMenu = new QMenu(tr("Plugins"), pm);
    PluginManager::instance()->addMucOccupantMenu(pluginMenu, account(), jid().withResource(itm->name).full());
    if (!pluginMenu->isEmpty())
        pm->addMenu(pluginMenu);
#endif

    const QString css = PsiOptions::instance()->getOption("options.ui.chat.css").toString();
    if (!css.isEmpty()) {
        pm->setStyleSheet(css);
    }
    int  x       = -1;
    bool enabled = false;
    const QString actionNick = itm->name;
    act          = pm->exec(globalPosition);
    if (act
#ifdef PSI_PLUGINS
        && !pluginMenu->actions().contains(act)
#endif
    ) {
        x       = act->data().toInt();
        enabled = act->isEnabled();
    }
    delete pm;

    if (x == -1 || !enabled)
        return;
    // Presence may have changed while exec() ran its nested event loop.
    if (auto *current = d->usersModel->findEntry(actionNick))
        lv_action(current->name, current->status, x);
}

GCMainDlg::GCMainDlg(PsiAccount *pa, const Jid &j, TabManager *tabManager) :
    TabbableWidget(j.bare(), pa, tabManager)
{
    setAttribute(Qt::WA_DeleteOnClose);
    d       = new Private(this);
    d->self = d->prev_self = j.resource();
    d->mucNameSource       = Private::TitleNone;
    account()->dialogRegister(this, jid());
    connect(account(), SIGNAL(updatedActivity()), SLOT(pa_updatedActivity()));
    connect(account()->contactSettings(), &ContactSettings::roomPresenceChanged, this, [this](const QString &bare) {
        if (bare == this->jid().bare() && d->state == Private::Connected && this->account()->isAvailable())
            pa_updatedActivity();
    });
    d->mucManager = new MUCManager(account()->client(), jid());

    d->pending    = 0;
    d->hPending   = 0;
    d->connecting = false;

    d->histAt = 0;
    // d->findDlg = 0;
    d->configDlg  = nullptr;
    d->usersModel = new GCUserModel(pa, j, this);

    d->state = Private::Connected;

    SendButtonTemplatesMenu *menu = getTemplateMenu();
    if (menu) {
        connect(menu, SIGNAL(doPasteAndSend()), this, SLOT(doPasteAndSend()));
        connect(menu, SIGNAL(doEditTemplates()), this, SLOT(editTemplates()));
        connect(menu, SIGNAL(doTemplateText(const QString &)), this, SLOT(sendTemp(const QString &)));
    }

    setAcceptDrops(true);

    ui_.setupUi(this);
    ui_.pb_rejoin->hide();
    connect(ui_.pb_rejoin, &QPushButton::clicked, this, [this] {
        if (d->technicalRemoval && account()->loggedIn()
            && (d->state == Private::ForcedLeave || d->state == Private::Idle))
            reactivate();
    });
    // Archived failures arrive as regular history entries. Keep the
    // existing live failure notification until live failure routing is unified.
    connect(account()->client(), &XMPP::Client::stanzaDecryptionFailed, this,
            [this](const QString &methodId, const Jid &peer, XMPP::EncryptionJob::Error errorCode,
                   const QString &error, const XMPP::EncryptionMetadata &metadata) {
                using Error = XMPP::EncryptionJob::Error;
                if (peer.bare() != jid().bare() || metadata.details.value(QStringLiteral("archiveReplay")).toBool()
                    || errorCode == Error::DuplicateMessage || errorCode == Error::Cancelled)
                    return;
                const QString sender = peer.resource().isEmpty() ? peer.full() : peer.resource();
                appendSysMsg(tr("Could not decrypt %1 message from %2: %3").arg(methodId, sender, error));
            });
    nativeTimeline_ = new MamChatWidget(ui_.topFrame);
    nativeTimeline_->setGroupChat(true);
    connect(account()->displayedSync(), &PsiDisplayedSync::stateChanged, this, [this](const Jid &chat, bool room) {
        if (room && chat.bare() == jid().bare())
            updateDisplayedSync();
    }, Qt::QueuedConnection);
    connect(account()->displayedSync(), &PsiDisplayedSync::readyChanged, this, &GCMainDlg::updateDisplayedSync,
            Qt::QueuedConnection);
    connect(nativeTimeline_, &Mattermost::LongListWidget::visibleRangeChanged, this,
            [this](int, int) { QTimer::singleShot(0, this, &GCMainDlg::updateDisplayedSync); });
    // A logical range can become visible before its concrete rows exist.
    // Re-evaluate displayed state once those rows are materialized.
    connect(nativeTimeline_, &Mattermost::LongListWidget::materializedRangeChanged, this,
            [this](int, int) { QTimer::singleShot(0, this, &GCMainDlg::updateDisplayedSync); });
    nativeTimeline_->setModerationPermissionResolver([this] { return canModerateMessages(); });
    connect(nativeTimeline_, &MamChatWidget::unreadIncomingCountChanged, this,
            [this](int) { emit unreadStateChanged(); });
    connect(nativeTimeline_, &MamChatWidget::unreadTailChanged, this,
            [this](bool) { emit unreadStateChanged(); });
    const int logIndex = ui_.hsplitter->indexOf(ui_.log);
    ui_.hsplitter->replaceWidget(logIndex, nativeTimeline_);
    delete ui_.log; // .ui layout placeholder, not a message log.
    // Qt 5 leaves the replacement explicitly hidden after reparenting.
    nativeTimeline_->show();
    connect(nativeTimeline_, &MamChatWidget::plainQuotesChanged, ui_.mle, &ChatEditProxy::setPlainQuotes);
    configureNativeChat(nativeTimeline_, account(), true);
    installNativeHistoryPayloadLoader(nativeTimeline_, account(), true, [this] { return jid(); },
                                      [this] { return nick(); });
    ChatMediaViewerSource::install(nativeTimeline_, account(),
                                   { account()->id(), account()->jid().bare(), jid().bare(), true });
    // AvatarCache owns both decoded pixmaps and negative PHOTO lookups.
    // The chat supplies only the sender identity; never memoize a QPixmap
    // (including a null one) inside the timeline.
    nativeTimeline_->setAvatarResolver([this](const MessageView &message) {
        return account()->avatarFactory()->getMucAvatar(jid().withResource(message.nick()));
    }, [this] { return nick(); });
    connect(nativeTimeline_, &MamChatWidget::outgoingReactions, this, &GCMainDlg::outgoingReactions);
    connect(nativeTimeline_, &MamChatWidget::outgoingMessageRetraction, this, &GCMainDlg::sendMessageRetraction);
    connect(nativeTimeline_, &MamChatWidget::moderatedRetractionRequested, this, &GCMainDlg::sendModeratedRetraction);
    connect(nativeTimeline_, &MamChatWidget::editMessageRequested, ui_.mle->chatEdit(), &ChatEdit::startCorrection);
    connect(nativeTimeline_, &MamChatWidget::contactMenuRequested, this, &GCMainDlg::showContactContextMenu);
    connect(nativeTimeline_, &MamChatWidget::replyRequested, ui_.mle, &ChatEditProxy::setReply);
    connect(nativeTimeline_, &MamChatWidget::quoteTextRequested, ui_.mle, &ChatEditProxy::insertAsQuote);
    connect(nativeTimeline_, &MamChatWidget::forwardMessageRequested, this,
            [this](ForwardSelection selection) {
                selection.current = [dialog = QPointer<GCMainDlg>(this), source = QPointer<PsiAccount>(account()),
                                     peer = jid(), current = selection.current] {
                    return dialog && source && dialog->account() == source.data() && dialog->jid() == peer && current();
                };
                const XMPP::Jid from(selection.sender);
                if (from.compare(jid(), false) && !from.resource().isEmpty())
                    account()->psi()->invokeForwardMessage(selection, from, account());
            });
    // Preserve Psi's established per-nickname coloring policy in both native
    // layouts, including fixed/hash palettes and muted MAM/history records.
    nativeTimeline_->setNicknameColorResolver([this](const MessageView &message) -> QColor {
        if (message.isSpooled() && !PsiOptions::instance()->getOption(
                QStringLiteral("options.ui.muc.colored-history")).toBool())
            return ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.messages.informational"));
        return QColor(d->nicknameColors.getMucNickColor(message.nick(), message.isLocal()));
    });
    connect(PsiOptions::instance(), &PsiOptions::optionChanged, nativeTimeline_,
            [this](const QString &option) {
        if (option == QLatin1String("options.ui.muc.use-nick-coloring")
            || option == QLatin1String("options.ui.muc.use-hash-nick-coloring")
            || option == QLatin1String("options.ui.muc.colored-history")
            || option == QLatin1String("options.ui.look.colors.muc.nick-colors"))
            nativeTimeline_->refreshNicknameColors();
    });
    connect(ColorOpt::instance(), &ColorOpt::changed, nativeTimeline_, [this](const QString &option) {
        if (option == QLatin1String("options.ui.look.colors.messages.informational"))
            nativeTimeline_->refreshNicknameColors();
    });
    connect(nativeTimeline_, &MamChatWidget::nicknameClicked, this, &GCMainDlg::onNickInsertClick);
    connect(nativeTimeline_, &MamChatWidget::avatarClicked, this,
            [this](const QString &nickname, bool) {
        if (!nickname.isEmpty())
            account()->invokeGCInfo(jid().withResource(nickname));
    });
    connect(nativeTimeline_, &MamChatWidget::olderMessagesRequested, this, &GCMainDlg::loadOlderMamMessages,
            Qt::QueuedConnection);
    connect(nativeTimeline_, &MamChatWidget::archiveRangeRequested, this, &GCMainDlg::loadMamRange,
            Qt::QueuedConnection);
    connect(nativeTimeline_, &MamChatWidget::archiveRangeCancelled, this, [this] {
        if (mamTask_) {
            mamTask_->safeDelete();
            mamTask_.clear();
        }
    });
    connect(nativeTimeline_, &MamChatWidget::archiveSeekUnavailable, this, [this](const QString &) {
        appendSysMsg(
            tr("This archive cannot position messages by index. Older history remains available by scrolling."));
    });
    connect(account(), &PsiAccount::disconnected, this, [this] {
        nativeTimeline_->cancelArchiveRanges();
        mamArchiveReady_ = false;
        if (mamTask_) {
            mamTask_->safeDelete();
            mamTask_.clear();
        }
        nativeTimeline_->setHistoryExhausted(localExhausted_);
        nativeTimeline_->setHistoryLoading(false);
    });
    nativeTimeline_->maybeContinueInitialHistoryFill();
    d->tabmode = PsiOptions::instance()->getOption("options.ui.tabs.use-tabs").toBool();

    connect(URLObject::getInstance(), SIGNAL(openURL(QString)), SLOT(openURL(QString)));

    PsiToolTip::install(ui_.le_topic);

    /*
    d->act_find = new IconAction(tr("Find"), "psi/search", tr("&Find"), 0, this);
    connect(d->act_find, SIGNAL(triggered()), SLOT(openFind()));
    ui_.tb_find->setDefaultAction(d->act_find);
*/
    ui_.tb_emoticons->setIcon(IconsetFactory::icon("psi/smile").icon());


    ui_.lv_users->setModel(d->usersModel);
    d->occupantMetadataTimer_.setSingleShot(true);
    d->occupantMetadataTimer_.setInterval(500);
    connect(&d->occupantMetadataTimer_, &QTimer::timeout, this, &GCMainDlg::requestVisibleOccupantMetadata);
    connect(ui_.lv_users, &GCUserView::visibleRowsPainted, this, &GCMainDlg::scheduleOccupantMetadata);
    connect(nativeTimeline_, &Mattermost::LongListWidget::visibleRangeChanged, this,
            [this](int, int) { scheduleOccupantMetadata(); });
    connect(pa->client()->capsManager(), &CapsManager::capsChanged, this, [this](const Jid &address) {
        if (address.compare(jid(), false) && !address.resource().isEmpty())
            d->usersModel->updateAvatar(address.resource());
    });
    connect(ui_.lv_users, SIGNAL(contextMenuRequested(const QString &)), SLOT(doContactContextMenu(const QString &)));
    connect(ui_.lv_users, SIGNAL(action(const QString &, const Status &, int)),
            SLOT(lv_action(const QString &, const Status &, int)));
    connect(ui_.lv_users, SIGNAL(insertNick(const QString &)), d, SLOT(insertNick(const QString &)));
    for (int i = 0; i < GCUserModel::LastGroupRole; i++) {
        ui_.lv_users->setExpanded(d->usersModel->index(i, 0), true);
    }

    // typeahead find bar
    QHBoxLayout *hb3a = new QHBoxLayout();
    d->typeahead      = new TypeAheadFindBar(nativeTimeline_, tr("Find toolbar"), nullptr);
    hb3a->addWidget(d->typeahead);
    ui_.vboxLayout1->addLayout(hb3a);

    ui_.lb_ident->setAccount(account());
    ui_.lb_ident->setShowJid(false);
    connect(account()->psi(), &PsiCon::accountCountChanged, this, &GCMainDlg::updateIdentityVisibility);

    ActionList *actList = account()->psi()->actionList()->actionLists(PsiActionList::Actions_Groupchat).at(0);
    for (const QString &name : actList->actions()) {
        auto action = actList->copyAction(name, this);
        d->actions->addAction(name, action);

        if (name == QLatin1String(PsiActionList::RoomProfileAction)) {
            connect(action, &IconAction::triggered, this, [this] { account()->actionInfo(jid()); });
        } else if (name == QString::fromLatin1("gchat_clear")) {
            connect(action, SIGNAL(triggered()), SLOT(doClearButton()));
        } else if (name == QString::fromLatin1("gchat_find")) {
            // typeahead find
            connect(action, SIGNAL(triggered()), d->typeahead, SLOT(toggleVisibility()));
            // -- typeahead
        } else if (name == QString::fromLatin1("gchat_configure")) {
            connect(action, SIGNAL(triggered()), SLOT(configureRoom()));
        } else if (name == QString::fromLatin1("gchat_html_text")) {
            connect(action, &QAction::triggered, d->mle(), &ChatEdit::doHTMLTextMenu);
        } else if (name == QString::fromLatin1("gchat_icon")) {
            connect(action, &QAction::triggered, this,
                    [this]() { account()->psi()->iconSelectPopup()->popupForKeyboard(d->mle()); });
            connect(account()->psi()->iconSelectPopup(), SIGNAL(emoticonSelected(QString,QString)), d, SLOT(addEmoticon(QString,QString)));
            action->setMenu(pa->psi()->iconSelectPopup());
            ui_.tb_emoticons->setMenu(pa->psi()->iconSelectPopup());
        } else if (name == QString::fromLatin1("gchat_share_files")) {
            connect(action, &QAction::triggered, this, [this]() { shareFiles(); });
        } else if (name == "gchat_pin_tab") {
            connect(action, SIGNAL(triggered()), SLOT(pinTab()));
        } else if (name == QLatin1String("gchat_templates")) {
            action->setMenu(getTemplateMenu());
        } else if (name == QLatin1String("gchat_paste_send")) {
            connect(action, SIGNAL(triggered()), SLOT(doPasteAndSend()));
        } else if (name == QLatin1String("gchat_set_topic")) {
            connect(action, &QAction::triggered, this, &GCMainDlg::openTopic);
        }
    }

    actList = account()->psi()->actionList()->actionLists(PsiActionList::Actions_Common).at(0);
    for (const QString &name : actList->actions()) {
        auto action = actList->copyAction(name, this);
        d->actions->addAction(name, action);
    }

    // #ifdef WHITEBOARDING
    //     d->act_whiteboard = new IconAction(tr("Open a Whiteboard"), "psi/whiteboard", tr("Open a &Whiteboard"), 0,
    //     this); connect(d->act_whiteboard, SIGNAL(triggered()), SLOT(openWhiteboard()));
    // #endif

    d->act_nick = new QAction(this);
    d->act_nick->setText(tr("Change Nickname..."));
    connect(d->act_nick, SIGNAL(triggered()), d, SLOT(doNick()));

    d->act_mini_cmd = new QAction(this);
    d->act_mini_cmd->setText(tr("Enter Command..."));
    connect(d->act_mini_cmd, SIGNAL(triggered()), d, SLOT(doMiniCmd()));
    addAction(d->act_mini_cmd);

    ui_.le_topic->addAction(setTopicAction());

    d->act_bookmark = new IconAction(this);
    connect(d->act_bookmark, SIGNAL(triggered()), SLOT(doBookmark()));
    ui_.le_topic->addAction(d->act_bookmark);

    d->act_invite = new QAction(tr("Invite a Contact..."), this);
    connect(d->act_invite, &QAction::triggered, this, [this] {
        if (d->state != Private::Connected || !account()->isAvailable())
            return;
        auto *dialog = new MucInviteDialog(jid(), account()->jid(), this);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        for (auto *user : *account()->userList()) {
            if (user->inList() && !user->isSelf() && !user->isConference() && !user->isPrivate()
                && !user->isTransport())
                dialog->addContact(user->name(), user->jid());
        }
        dialog->prepare();
        connect(dialog, &QDialog::accepted, this, [this, dialog] {
            const auto target = dialog->recipient();
            if (d->state != Private::Connected || !account()->isAvailable() || !target.isValid())
                return;
            if (d->usersModel->hasJid(target)) {
                QMessageBox::information(this, tr("Invite a Contact"), tr("This contact is already in the room."));
                return;
            }
            account()->actionInvite(target, jid().bare());
        });
        connect(d->act_invite, &QAction::changed, dialog, [this, dialog] {
            if (!d->act_invite->isEnabled())
                dialog->reject();
        });
        dialog->open();
    });
    ui_.le_topic->addAction(d->act_invite);

    d->act_copy_muc_jid = new QAction(tr("Copy Groupchat JID"), this);
    connect(d->act_copy_muc_jid, &QAction::triggered, this,
            [this]() { QApplication::clipboard()->setText(jid().bare()); });
    ui_.le_topic->addAction(d->act_copy_muc_jid);

    BookmarkManager *bm = account()->bookmarkManager();
    updateBookmarkIcon();
    connect(bm, &BookmarkManager::onlineBookmarkRemoved, this, [this](const Jid &room) {
        if (!this->jid().compare(room, false))
            return;
        d->selfPingIdle_.stop();
        goForcedLeave();
        d->state = Private::ForcedLeave;
        // Keep drafts and scrollback intact, but never rejoin on reconnect.
        ui_.pb_rejoin->setVisible(true);
    });
    connect(bm, SIGNAL(availabilityChanged()), SLOT(updateBookmarkIcon()));
    connect(bm, SIGNAL(conferencesChanged(QList<ConferenceBookmark>)), SLOT(updateBookmarkIcon()));
    connect(bm, SIGNAL(conferencesChanged(QList<ConferenceBookmark>)), SLOT(updateMucName()));
    connect(bm, SIGNAL(bookmarksSaved()), SLOT(updateBookmarkIcon()));

    d->act_pastesend = d->actions->action("gchat_paste_send");

    d->act_minimize = new QAction(this);
    connect(d->act_minimize, SIGNAL(triggered()), SLOT(doMinimize()));
    addAction(d->act_minimize);

    // #ifdef WHITEBOARDING
    //     ui_.toolbar->addAction(d->act_whiteboard);
    // #endif

    // Common actions
    d->act_send = new QAction(this);
    d->act_send->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(d->act_send);
    connect(d->act_send, SIGNAL(triggered()), SLOT(mle_returnPressed()));
    d->act_close = new QAction(this);
    addAction(d->act_close);
    connect(d->act_close, &QAction::triggered, this, &GCMainDlg::leave);
    d->act_hide = new QAction(this);
    addAction(d->act_hide);
    connect(d->act_hide, SIGNAL(triggered()), SLOT(hideTab()));
    d->act_scrollup = new QAction(this);
    addAction(d->act_scrollup);
    connect(d->act_scrollup, SIGNAL(triggered()), SLOT(scrollUp()));
    d->act_scrolldown = new QAction(this);
    addAction(d->act_scrolldown);
    connect(d->act_scrolldown, SIGNAL(triggered()), SLOT(scrollDown()));

    ui_.mini_prompt->hide();
    chatEditCreated();

    d->pm_settings = new QMenu(this);
    encryptionMenu_ = new QMenu(tr("Encryption"), this);
    connect(encryptionMenu_, &QMenu::aboutToShow, this, &GCMainDlg::buildEncryptionMenu);
    encryptionAction_ = d->actions->action("gchat_encryption");
    d->actions->action("gchat_encryption")->setPsiIcon(nullptr);
    connect(account()->encryptionController(), &PsiEncryptionController::selectedMethodChanged, this,
            [this](const Jid &changed, const QString &) {
                if (changed.bare() == jid().bare())
                    updateEncryptionAction();
            });
    connect(account()->encryptionController(), &PsiEncryptionController::methodsChanged,
            this, &GCMainDlg::updateEncryptionAction);
    connect(account()->encryptionController(), &PsiEncryptionController::roomPolicyChanged, this,
            [this](const QString &bare) {
                if (bare == jid().bare()) {
                    closeRoomEncryptionSession();
                    updateEncryptionAction();
                }
            });
    connect(account()->encryptionController(), &PsiEncryptionController::methodStateChanged,
            this, [this](const QString &) { updateEncryptionAction(); });
    updateEncryptionAction();
    connect(d->pm_settings, SIGNAL(aboutToShow()), SLOT(buildMenu()));
    ui_.tb_actions->setMenu(d->pm_settings);

    // Shows or hides the participant list by moving the splitter.
    ui_.tb_users->setIcon(IconsetFactory::icon("psi/groupChat").icon());
    connect(ui_.tb_users, &QToolButton::clicked, this, &GCMainDlg::setUserListVisible);
    d->rosterRestoreSize = PsiOptions::instance()->getOption("options.ui.muc.roster-restore-width", 150).toInt();

    connect(ui_.hsplitter, SIGNAL(splitterMoved(int, int)), this, SLOT(horizSplitterMoved()));
    connect(ui_.vsplitter, SIGNAL(splitterMoved(int, int)), this, SLOT(verticalSplitterMoved(int, int)));

    // resize the horizontal splitter
    d->logSize    = PsiOptions::instance()->getOption("options.ui.muc.log-width").toInt();
    d->rosterSize = PsiOptions::instance()->getOption("options.ui.muc.roster-width").toInt();
    QList<int> list;
    bool       leftRoster = PsiOptions::instance()->getOption("options.ui.muc.roster-at-left").toBool();
    if (leftRoster)
        list << d->rosterSize << d->logSize;
    else
        list << d->logSize << d->rosterSize;

    ui_.hsplitter->setSizes(list);

    if (leftRoster)
        ui_.hsplitter->insertWidget(0, ui_.lv_users); // Swap widgets
    updateUserListButton();

    // resize the vertical splitter
    d->logHeight      = PsiOptions::instance()->getOption("options.ui.chat.log-height").toInt();
    d->chateditHeight = PsiOptions::instance()->getOption("options.ui.chat.chatedit-height").toInt();
    QTimer::singleShot(0, this, [this]() { setVSplitterPosition(d->logHeight, d->chateditHeight); });

    X11WM_CLASS("groupchat");

    ui_.mle->chatEdit()->setFocus();

    // Connect signals from MUC manager
    connect(d->mucManager, &MUCManager::action_error, this, &GCMainDlg::action_error);
    connect(d->mucManager, SIGNAL(action_success(MUCManager::Action)), d->usersModel, SLOT(updateAll()));

    updateMucName();
    updateGCVCard();
    updateConfiguration();

    setLooks();
    setToolbuttons();
    setShortcuts();
    invalidateTab();
    setConnecting();

    connect(pa->avatarFactory(), &AvatarFactory::avatarChanged, this, &GCMainDlg::avatarUpdated);

#ifdef PSI_PLUGINS
    PluginManager::instance()->setupGCTab(this, account(), jid().full());
#endif
}

GCMainDlg::~GCMainDlg()
{
    resetOccupantMetadata();
    for (auto *job : std::as_const(pendingEncryptedMessages_))
        disconnect(job, nullptr, this, nullptr);
    closeRoomEncryptionSession();
    if (mamTask_)
        mamTask_->safeDelete();
    //  Save splitters size
    PsiOptions::instance()->setOption("options.ui.muc.log-width", d->logSize);
    PsiOptions::instance()->setOption("options.ui.muc.roster-width", d->rosterSize);

    if (d->state != Private::Idle && d->state != Private::ForcedLeave) {
        account()->groupChatLeave(jid().domain(), jid().node());
    }

    // delete m;

    account()->dialogUnregister(this);
    delete d->mucManager;
    delete d;

    SendButtonTemplatesMenu *menu = getTemplateMenu();
    if (menu) {
        disconnect(menu, SIGNAL(doPasteAndSend()), this, SLOT(doPasteAndSend()));
        disconnect(menu, SIGNAL(doEditTemplates()), this, SLOT(editTemplates()));
        disconnect(menu, SIGNAL(doTemplateText(const QString &)), this, SLOT(sendTemp(const QString &)));
    }
}

void GCMainDlg::horizSplitterMoved()
{
    QList<int> list       = ui_.hsplitter->sizes();
    bool       leftRoster = PsiOptions::instance()->getOption("options.ui.muc.roster-at-left").toBool();
    d->rosterSize         = !leftRoster ? list.last() : list.first();
    d->logSize            = leftRoster ? list.last() : list.first();

    PsiOptions::instance()->setOption("options.ui.muc.log-width", d->logSize);
    PsiOptions::instance()->setOption("options.ui.muc.roster-width", d->rosterSize);
    if (d->rosterSize > 0 && d->rosterSize != d->rosterRestoreSize) {
        d->rosterRestoreSize = d->rosterSize;
        PsiOptions::instance()->setOption("options.ui.muc.roster-restore-width", d->rosterRestoreSize);
    }
    updateUserListButton();
}

void GCMainDlg::setUserListVisible(bool visible)
{
    QList<int> sizes = ui_.hsplitter->sizes();
    if (sizes.size() != 2)
        return;
    const bool leftRoster = PsiOptions::instance()->getOption("options.ui.muc.roster-at-left").toBool();
    const int  total      = sizes.first() + sizes.last();
    // Shown again where the splitter was before, but never wider than the log.
    const int roster = visible ? qBound(ui_.lv_users->minimumWidth(), d->rosterRestoreSize, qMax(1, total / 2)) : 0;
    if (leftRoster)
        sizes = { roster, total - roster };
    else
        sizes = { total - roster, roster };
    ui_.hsplitter->setSizes(sizes);
    horizSplitterMoved();
}

void GCMainDlg::updateUserListButton()
{
    const QList<int> sizes      = ui_.hsplitter->sizes();
    const bool       leftRoster = PsiOptions::instance()->getOption("options.ui.muc.roster-at-left").toBool();
    // Before the first layout the splitter has no sizes yet; use the saved one.
    const int  roster  = sizes.size() == 2 && (sizes.first() + sizes.last()) > 0 ? (leftRoster ? sizes.first() : sizes.last())
                                                                            : d->rosterSize;
    const bool visible = roster > 0;
    ui_.tb_users->setChecked(visible);
    ui_.tb_users->setToolTip(visible ? tr("Hide participants") : tr("Show participants"));
}

void GCMainDlg::verticalSplitterMoved(int, int)
{
    QList<int> list   = ui_.vsplitter->sizes();
    d->logHeight      = list.first();
    d->chateditHeight = list.last();
    PsiOptions::instance()->setOption("options.ui.chat.log-height", d->logHeight);
    PsiOptions::instance()->setOption("options.ui.chat.chatedit-height", d->chateditHeight);

    emit vSplitterMoved(d->logHeight, d->chateditHeight);
}

void GCMainDlg::setVSplitterPosition(int log, int chat)
{
    QList<int> list;
    d->logHeight      = log;
    d->chateditHeight = chat;
    list << log << chat;
    ui_.vsplitter->setSizes(list);
}

void GCMainDlg::doMinimize() { window()->showMinimized(); }

void GCMainDlg::ensureTabbedCorrectly()
{
    TabbableWidget::ensureTabbedCorrectly();
    setShortcuts();
    // QSplitter is broken again, force resize so that
    // lv_users gets initizalised properly and context menu
    // works in tabs too.
    d->logSize    = PsiOptions::instance()->getOption("options.ui.muc.log-width").toInt();
    d->rosterSize = PsiOptions::instance()->getOption("options.ui.muc.roster-width").toInt();
    QList<int> list;
    if (PsiOptions::instance()->getOption("options.ui.muc.roster-at-left").toBool())
        list << d->rosterSize << d->logSize;
    else
        list << d->logSize << d->rosterSize;
    ui_.hsplitter->setSizes(QList<int>() << 0);
    ui_.hsplitter->setSizes(list);
    updateUserListButton();
    UserListItem *u = account()->find(jid().bare());
    if (u) {
        setTabIcon(PsiIconset::instance()->statusPtr(u)->icon());
    } else {
        setStatusTabIcon((d->state == Private::Connected ? STATUS_ONLINE : STATUS_OFFLINE));
    }
    if (!isTabbed() && geometryOptionPath().isEmpty()) {
        setGeometryOptionPath(geometryOption);
    }
}

void GCMainDlg::setShortcuts()
{

    d->actions->action("gchat_icon")->setShortcuts(ShortcutManager::instance()->shortcuts("alist.gchat_icon"));
    d->actions->action("gchat_clear")->setShortcuts(ShortcutManager::instance()->shortcuts("chat.clear"));
    d->actions->action("gchat_find")->setShortcuts(ShortcutManager::instance()->shortcuts("chat.find"));
    d->act_send->setShortcuts(ShortcutManager::instance()->shortcuts("chat.send"));
    if (!isTabbed()) {
        d->act_close->setShortcuts(ShortcutManager::instance()->shortcuts("common.close"));
    } else {
        d->act_close->QAction::setShortcuts(QList<QKeySequence>());
    }
    d->act_hide->setShortcuts(ShortcutManager::instance()->shortcuts("common.hide"));
    d->act_scrollup->setShortcuts(ShortcutManager::instance()->shortcuts("common.scroll-up"));
    d->act_scrolldown->setShortcuts(ShortcutManager::instance()->shortcuts("common.scroll-down"));
    d->act_mini_cmd->setShortcuts(ShortcutManager::instance()->shortcuts("chat.quick-command"));
    d->act_minimize->setShortcuts(ShortcutManager::instance()->shortcuts("chat.minimize"));
}

void GCMainDlg::scrollUp()
{
    nativeTimeline_->verticalScrollBar()->triggerAction(QAbstractSlider::SliderPageStepSub);
}

void GCMainDlg::scrollDown()
{
    nativeTimeline_->verticalScrollBar()->triggerAction(QAbstractSlider::SliderPageStepAdd);
}

bool GCMainDlg::hideOnClose() const
{
    return !d->forceQuit && (PsiOptions::instance()->getOption("options.ui.muc.hide-when-closing").toBool()
        || (d->state != Private::ForcedLeave && account()->contactSettings()->keepRoomOnline(jid().bare())));
}

void GCMainDlg::closeEvent(QCloseEvent *e)
{
    if (hideOnClose() && !isTabbed()) {
        hide();
        e->ignore();
        return;
    }
    e->accept();
    if (d->state != Private::Connected)
        account()->groupChatLeave(d->dlg->jid().domain(), d->dlg->jid().node());
}

void GCMainDlg::deactivated()
{
    TabbableWidget::deactivated();

    d->trackBar = true;
}

void GCMainDlg::activated()
{
    TabbableWidget::activated();

    // Restoring an already selected room from the tray does not move the
    // scrollbar or change its visible row range. Re-evaluate read progress
    // once the window is active and its viewport has settled.
    QTimer::singleShot(0, nativeTimeline_, &MamChatWidget::refreshVisibleUnreadState);
    QTimer::singleShot(0, this, &GCMainDlg::updateDisplayedSync);
    scheduleOccupantMetadata();

    if (d->pending > 0) {
        d->pending      = 0;
        d->hPending     = 0;
        UserListItem *u = account()->find(d->dlg->jid().bare());
        if (u) {
            u->setPending(d->pending, d->hPending);
            account()->updateEntry(*u);
        }
        emit messagesRead(jid());
        invalidateTab();
        emit unreadStateChanged();
    }
    doFlash(false);

    ui_.mle->chatEdit()->setFocus();
    d->trackBar = false;
}

void GCMainDlg::mucInfoDialog(const QString &title, const QString &message, const MUCItem::Actor &actor,
                              const QString &reason)
{
    QString m = message;

    if (!actor.nick.isEmpty())
        m += tr(" by %1").arg(actor.nick);

    if (!actor.jid.isEmpty())
        m += tr(" by %1").arg(actor.jid.full());
    m += ".";

    if (!reason.isEmpty())
        m += tr("\nReason: %1").arg(reason);

    // FIXME maybe this should be queued in the future?
    QMessageBox *msg = new QMessageBox(QMessageBox::Information, title, m, QMessageBox::Ok, this);
    msg->setAttribute(Qt::WA_DeleteOnClose, true);
    msg->setModal(false);
    msg->show();
}

void GCMainDlg::logSelectionChanged()
{
#ifdef Q_OS_MACOS
    // A hack to only give the message log focus when text is selected
// seems its already useless. at least copy works w/o this hack
//    if (ui_.log->textCursor().hasSelection())
//        ui_.log->setFocus();
//    else
//        ui_.mle->chatEdit()->setFocus();
#endif
}

void GCMainDlg::setConnecting()
{
    d->connecting = true;
    QTimer::singleShot(5000, this, SLOT(unsetConnecting()));
}

void GCMainDlg::updateBookmarkIcon()
{
    BookmarkManager *bm = account()->bookmarkManager();
    d->act_bookmark->setVisible(bm->isAvailable());
    if (bm->isAvailable()) {
        QString text;
        if (bm->isBookmarked(jid())) {
            text = tr("Edit Bookmark");
            d->act_bookmark->setPsiIcon("psi/bookmark_remove");
        } else {
            text = tr("Add to bookmarks");
            d->act_bookmark->setPsiIcon("psi/bookmark_add");
        }
        d->act_bookmark->setToolTip(text);
        d->act_bookmark->setText(text);
        d->act_bookmark->setStatusTip(text);
    }
}

#ifdef WHITEBOARDING
void GCMainDlg::openWhiteboard() { account()->actionOpenWhiteboardSpecific(jid(), jid().withResource(d->self), true); }
#endif

void GCMainDlg::unsetConnecting() { d->connecting = false; }

void GCMainDlg::action_error(MUCManager::Action, int, const QString &err) { appendSysMsg(err, false); }

void GCMainDlg::updateMucName()
{
    QString newName  = account()->bookmarkManager()->conferenceName(jid());
    d->mucNameSource = Private::TitleBM;
    if (newName.isEmpty()) {
        newName          = d->discoMucName;
        d->mucNameSource = Private::TitleDisco;
    }
    if (newName.isEmpty()) {
        newName          = d->vcardMucName;
        d->mucNameSource = Private::TitleVCard;
    }
    if (newName.isEmpty()) {
        newName          = jid().node();
        d->mucNameSource = Private::TitleJid;
    }
    if (newName != d->mucName) {
        d->mucName = newName;
        invalidateTab();
    }
}

MucMessageAuthor::Policy GCMainDlg::messageAuthorPolicy() const
{
    using Policy = MucMessageAuthor::Policy;
    if (!roomInfoKnown_ || d->state != Private::Connected)
        return Policy::Unknown;
    if (d->roomFeatures.test(QStringLiteral("urn:xmpp:occupant-id:0")))
        return Policy::OccupantId;
    return roomNonAnonymous_ ? Policy::NonAnonymous : Policy::SemiAnonymous;
}

void GCMainDlg::invalidateRoomConfiguration()
{
    roomInfoKnown_ = false;
    topicModeratorsOnly_ = false;
    if (d->topicDlg)
        d->topicDlg->setEditable(canChangeTopic());
    d->roomFeatures = XMPP::Features();
    if (nativeTimeline_)
        nativeTimeline_->refreshRetractionActions();
    closeRoomEncryptionSession();
    // Only the current disco task can establish room policy.
    const auto previous = roomDiscoTask_;
    roomDiscoTask_.clear();
    if (previous)
        previous->safeDelete();
    updateEncryptionAction();
}

void GCMainDlg::updateConfiguration()
{
    // No encrypted sends or affiliation monitoring while room policy is
    // being rechecked after a configuration change.
    invalidateRoomConfiguration();

    auto *disco = new JT_DiscoInfo(account()->client()->rootTask());
    roomDiscoTask_ = disco;
    connect(disco, &XMPP::Task::finished, this, &GCMainDlg::discoInfoFinished);
    disco->get(jid());
    disco->go(true);
}

void GCMainDlg::discoInfoFinished()
{
    auto *t = qobject_cast<JT_DiscoInfo *>(sender());
    if (!t || t != roomDiscoTask_)
        return;
    roomDiscoTask_.clear();

    if (t->success()) {
        const auto &features = t->item().features();
        d->roomFeatures = features;
        roomMembersOnly_ = features.test("muc_membersonly");
        roomNonAnonymous_ = features.test("muc_nonanonymous");
        roomInfoKnown_ = true;
    }
    if (!mamArchiveReady_ && d->state == Private::Connected) {
        mamArchiveReady_ = true;
        qCDebug(PsiMam::historyLog) << "room-disco peer=" << jid().bare() << "archiveReady=" << mamArchiveReady_;
        nativeTimeline_->setHistoryExhausted(false);
        nativeTimeline_->maybeContinueInitialHistoryFill();
    }
    nativeTimeline_->refreshRetractionActions();
    updateEncryptionAction();

    const DiscoItem::Identities &i = t->item().identities();
    if (i.count() > 0) {
        d->discoMucName = i.first().name;
    }
    auto x = t->item().findExtension(XData::Data_Result, QLatin1String("http://jabber.org/protocol/muc#roominfo"));
    // XEP-0045 permits room configuration fields in extended disco info.
    // Missing policy is not a denial. Let the server decide in that case.
    const auto changeSubject = x.getField(QLatin1String("muc#roomconfig_changesubject")).value().value(0);
    topicModeratorsOnly_ = t->success() && (changeSubject == QLatin1String("0") || changeSubject == QLatin1String("false"));
    if (d->topicDlg)
        d->topicDlg->setEditable(canChangeTopic());
    d->discoMucDescription = x.getField(QLatin1String("muc#roominfo_description")).value().value(0);
    emit roomInfoChanged();
    if (d->mucNameSource >= Private::TitleDisco) {
        updateMucName();
    }
    if (!d->gcSelfPresenceSupported) {
        if (t->item().features().hasVCard()) {
            // xep-0486 says either we have "muc#roominfo_avatarhash" with valid hash
            // or don't have "muc#roominfo_avatarhash" at all and no avatar correspondingly.
            // unfortunatelly we also have old server without this stuff in disco.
            // So we are going to update avatar factory only we have "muc#roominfo_avatarhash".
            // A drawback of this is inability to reset avatar by room configuration update notification.
            auto field = x.findField(QLatin1String("muc#roominfo_avatarhash"));
            if (field) {
                auto avatarHash = field->value().value(0);
                account()->avatarFactory()->ensureVCardUpdated(jid(), QByteArray::fromHex(avatarHash.toLatin1()),
                                                               AvatarFactory::MucRoom);
            }
        }
    }
}

// this one is called as result of avatarChanged event from avatar factory or
void GCMainDlg::setMucSelfAvatar()
{
    bool    enabled = PsiOptions::instance()->getOption("options.ui.chat.avatars.show").toBool();
    QPixmap p;
    if (enabled) {
        p       = account()->avatarFactory()->getAvatar(jid().withResource(QString()));
        enabled = !p.isNull();
    }
    ui_.lblAvatar->setVisible(enabled);
    if (enabled) {
        int optSize = PsiOptions::instance()->getOption("options.ui.chat.avatars.size").toInt();
        ui_.lblAvatar->setResizePolicy(PixmapRatioLabel::Policy::FitVertical);
        ui_.lblAvatar->setMaxPixmapSize(QSize(optSize, optSize) * devicePixelRatio());
        ui_.lblAvatar->setPixmap(p);
    } else {
        ui_.lblAvatar->resize(0, 0);
    }
}

void GCMainDlg::updateGCVCard()
{
    const auto vcard = VCardFactory::instance()->vcard(jid());
    QPixmap    avatar;
    if (vcard) {
        d->vcardMucName = vcard.nickName().preferred().data.value(0);
        if (d->vcardMucName.isEmpty()) {
            d->vcardMucName = vcard.fullName().preferred();
        }
        if (d->mucNameSource >= Private::TitleVCard) {
            updateMucName();
        }
        avatar.loadFromData(vcard.photo());
    }
    // setMucSelfAvatar(avatar);
}

void MiniCommand_Depreciation_Message(const QString &old, const QString &newCmd, QString &line1, QString &line2)
{
    line1                    = QObject::tr("Warning: %1 is deprecated and will be removed in the future").arg(old);
    QList<QKeySequence> keys = ShortcutManager::instance()->shortcuts("chat.quick-command");
    if (keys.isEmpty()) {
        line2
            = QObject::tr("Please set a shortcut for 'Change to quick command mode', use that shortcut and enter '%1'.")
                  .arg(newCmd);
    } else {
        line2 = QObject::tr("Please instead press %1 and enter '%2'.").arg(keys.at(0).toString(), newCmd);
    }
}

void GCMainDlg::mle_returnPressed()
{
    d->tabCompletion.reset();
    QString textToSend = d->mle()->getTextToSend();

    if (d->mCmdSite.isActive()) {
        if (!d->mCmdManager.processCommand(textToSend)) {
            appendSysMsg(tr("Error: Cannot parse command: ") + textToSend, false);
        }
        return;
    }

    if (textToSend.isEmpty())
        return;

    if (textToSend == "/clear") {
        doClear();

        d->histAt = 0;
        d->hist.prepend(textToSend);
        ui_.mle->chatEdit()->setText("");

        QString line1, line2;
        MiniCommand_Depreciation_Message("/clear", "clear", line1, line2);
        appendSysMsg(line1, false);
        appendSysMsg(line2, false);
        return;
    }

    if (textToSend.startsWith("/nick ", Qt::CaseInsensitive)) {
        QString   nick   = textToSend.mid(6).trimmed();
        XMPP::Jid newJid = jid().withResource(nick);
        if (!nick.isEmpty() && newJid.isValid()) {
            d->prev_self = d->self;
            d->self      = newJid.resource();
            account()->groupChatChangeNick(jid().domain(), jid().node(), d->self, account()->status());
        }
        ui_.mle->chatEdit()->setText("");
        QString line1, line2;
        MiniCommand_Depreciation_Message("/nick", "nick", line1, line2);
        appendSysMsg(line1, false);
        appendSysMsg(line2, false);
        return;
    }

    if (d->state != Private::Connected)
        return;
    if (!account()->isAvailable()) {
        appendSysMsg(tr("Message not sent. Wait for the connection to recover and try again."), true);
        return;
    }

    Message m(jid());
    m.setType(Message::Type::Groupchat);
    m.setBody(textToSend);
    QString id = account()->client()->genUniqueId();
    m.setId(id); // we need id early for message manipulations in chatview
    if (ui_.mle->chatEdit()->isCorrection()) {
        m.setReplaceId(ui_.mle->chatEdit()->correctionId());
    }
    ui_.mle->chatEdit()->setLastMessageId(id);
    ui_.mle->chatEdit()->resetCorrection();

    if (PsiOptions::instance()->getOption("options.html.chat.send", true).toBool()) {
        HTMLElement html = d->mle()->toHTMLElement();
        if (!html.body().isNull())
            m.setHTML(html);
    }

    m.setTimeStamp(QDateTime::currentDateTime());
    ui_.mle->applyReply(m);
    d->mle()->appendMessageHistory(textToSend);

    emit aSend(m);

    ui_.mle->clearReply();
    d->histAt = 0;
    d->hist.prepend(textToSend);
    ui_.mle->chatEdit()->setText("");
}

/*void GCMainDlg::le_upPressed()
{
    if(d->histAt < (int)d->hist.count()) {
        ++d->histAt;
        d->le_input->setText(d->hist[d->histAt-1]);
    }
}

void GCMainDlg::le_downPressed()
{
    if(d->histAt > 0) {
        --d->histAt;
        if(d->histAt == 0)
            d->le_input->setText("");
        else
            d->le_input->setText(d->hist[d->histAt-1]);
    }
}*/

bool GCMainDlg::canChangeTopic() const
{
    if (d->state != Private::Connected)
        return false;
    const auto self = d->usersModel->selfContact();
    return !topicModeratorsOnly_ || (self && self->status.mucItem().role() == MUCItem::Moderator);
}

void GCMainDlg::openTopic()
{
    if (d->topicDlg) {
        ::bringToFront(d->topicDlg);
    } else {
        d->topicDlg = new GroupchatTopicDlg(this);
        d->topicDlg->setEncryptionSelected(!account()->encryptionController()->explicitlySelectedMethod(jid()).isEmpty());
        d->topicDlg->setSubjectMap(d->subjectMap);
        d->topicDlg->setEditable(canChangeTopic());
        d->topicDlg->setAttribute(Qt::WA_DeleteOnClose);
        d->topicDlg->show();
        QObject::connect(d->topicDlg, &GroupchatTopicDlg::accepted, this,
                         [this]() {
                             if (canChangeTopic())
                                 sendNewTopic(d->topicDlg->subjectMap());
                         });
    }
}

void GCMainDlg::sendNewTopic(const QMap<LanguageManager::LangId, QString> &topics)
{
    auto *client = account()->client();
    if (!client->hasStream()) {
        appendSysMsg(tr("The room topic was not sent: no active XMPP stream."), true);
        return;
    }

    Message m(jid());
    m.setType(Message::Type::Groupchat);
    m.setId(client->genUniqueId());
    // An empty placeholder tab must not clear a translated subject.
    for (auto it = topics.constBegin(); it != topics.constEnd(); ++it) {
        if (!it.value().isEmpty())
            m.setSubject(it.value(), LanguageManager::toString(it.key()));
    }
    if (m.subjectMap().isEmpty())
        m.setSubject(QStringLiteral(""));
    m.setTimeStamp(QDateTime::currentDateTime());

    // XEP-0045 requires the room service to process and persist the subject.
    // Do not route this dedicated operation through chat message encryption.
    const auto stanza = m.toStanza(&client->stream());
    if (stanza.isNull() || !client->sendStanza(stanza.element()))
        appendSysMsg(tr("The room topic was not sent: could not write the XMPP stanza."), true);
}

QString GCMainDlg::roomDiscoName() const { return d->discoMucName; }

QString GCMainDlg::roomDiscoDescription() const { return d->discoMucDescription; }

void GCMainDlg::doClear()
{
    if (mamTask_) {
        mamTask_->safeDelete();
        mamTask_.clear();
    }
    if (nativeTimeline_) {
        nativeTimeline_->clearMessages();
        nativeTimeline_->setHistoryLoading(false);
        nativeTimeline_->setHistoryExhausted(true);
    }
    ++localHistoryGeneration_; // Discard any in-flight local SQL page after clearing the log.
    localHistoryLoading_ = false;
    mamBeforeId_.clear();
    localBeforeId_ = 0;
    localExhausted_ = true;
    mamRefreshTail_ = false;
    mamExhausted_ = true; // Clearing the window must not immediately replay its history.
}

void GCMainDlg::doClearButton()
{
    if (PsiOptions::instance()->getOption("options.ui.chat.warn-before-clear").toBool()) {
        auto ret = QMessageBox::warning(
            this, tr("Warning"),
            tr("Are you sure you want to clear the chat window?\n(note: does not affect saved history)"),
            QMessageBox::Yes | QMessageBox::YesAll | QMessageBox::No);
        if (ret == QMessageBox::YesAll || ret == QMessageBox::Yes) {
            if (ret == QMessageBox::YesAll) {
                PsiOptions::instance()->setOption("options.ui.chat.warn-before-clear", false);
            }
            doClear();
        }
    } else {
        doClear();
    }
}

void GCMainDlg::doBookmark()
{
    doBookmarkAt(ui_.le_topic->mapToGlobal(ui_.le_topic->rect().bottomRight()));
}

void GCMainDlg::doBookmarkAt(const QPoint &globalPos)
{
    BookmarkManager *bm = account()->bookmarkManager();
    if (!bm->isAvailable()) {
        return;
    }
    QList<ConferenceBookmark> confs   = bm->conferences();
    int                       confInd = bm->indexOfConference(jid());
    if (confInd < 0) { // not found
        ConferenceBookmark conf(getDisplayName(), jid(), ConferenceBookmark::Never, nick(), d->password);
        confs.push_back(conf);
        bm->setBookmarks(confs);
        return;
    }
    ConferenceBookmark &b = confs[confInd];

    QMenu *menu = new QMenu(this);

    menu->setAttribute(Qt::WA_DeleteOnClose);
    // menu->winId();
    // menu->windowHandle()->setTransientParent(window()->windowHandle());
    auto wa  = new QWidgetAction(menu);
    auto dlg = new QWidget(menu);
    wa->setDefaultWidget(dlg);

    QVBoxLayout *layout     = new QVBoxLayout(dlg);
    QHBoxLayout *blayout    = new QHBoxLayout;
    QFormLayout *formLayout = new QFormLayout;
    QLineEdit   *txtName    = new QLineEdit;
    QLineEdit   *txtNick    = new QLineEdit;
    auto *keepOnline = new QCheckBox(tr("Stay online in this room while connected"), dlg);
    keepOnline->setChecked(b.keepOnline());
    keepOnline->setToolTip(tr("After joining, show Online instead of your account status and hide the room when closed. "
                              "Choose Leave to exit. Applies only on this device."));
    auto *storeHistory = new QCheckBox(tr("Keep local message history"), dlg);
    storeHistory->setChecked(b.storeHistory());
    storeHistory->setToolTip(tr("Store this room's messages on this device when account history logging is enabled."));
    QComboBox *cbAutoJoin = new QComboBox;
    cbAutoJoin->addItems(ConferenceBookmark::joinTypeNames());
    QPushButton *saveBtn = new QPushButton(dlg->style()->standardIcon(QStyle::SP_DialogSaveButton), tr("Save"), dlg);
    QPushButton *deleteBtn
        = new QPushButton(dlg->style()->standardIcon(QStyle::SP_DialogDiscardButton), tr("Delete"), dlg);

    blayout->insertStretch(0);
    blayout->addWidget(saveBtn);
    blayout->addWidget(deleteBtn);
    txtName->setText(b.name());
    txtNick->setText(b.nick());
    cbAutoJoin->setCurrentIndex(b.autoJoin());
    cbAutoJoin->setEditable(false);
    formLayout->addRow(tr("&Name:"), txtName);
    formLayout->addRow(tr("N&ick:"), txtNick);
    formLayout->addRow(tr("&Auto join:"), cbAutoJoin);
    formLayout->addRow(storeHistory);
    formLayout->addRow(keepOnline);
    layout->addLayout(formLayout);
    layout->addLayout(blayout);
    dlg->setMinimumWidth(300);
    dlg->connect(saveBtn, &QPushButton::clicked, this,
                 [menu, txtName, txtNick, cbAutoJoin, storeHistory, keepOnline, this](bool) {
        ConferenceBookmark conf(txtName->text(), jid(), ConferenceBookmark::JoinType(cbAutoJoin->currentIndex()),
                                txtNick->text(), d->password);
        conf.setKeepOnline(keepOnline->isChecked());
        conf.setStoreHistory(storeHistory->isChecked());

        auto bm = account()->bookmarkManager();
        if (bm->isAvailable()) {
            int                       confInd = bm->indexOfConference(jid());
            QList<ConferenceBookmark> confs   = bm->conferences();

            if (confInd == -1) {
                confs.append(conf);
            } else {
                confs[confInd] = conf;
            }
            bm->setBookmarks(confs);

            if (getDisplayName() != txtName->text())
                account()->actionRename(jid(), txtName->text());
        }
        menu->close();
    });
    dlg->connect(deleteBtn, &QPushButton::clicked, this, [menu, this]() {
        BookmarkManager *bm = account()->bookmarkManager();
        if (bm->isAvailable()) {
            bm->removeConference(jid());
        }
        menu->close();
    });

    menu->addAction(wa);
    auto *manage = menu->addAction(tr("Manage Bookmarks"));
    manage->setObjectName(QStringLiteral("manageRoomBookmarks"));
    connect(manage, &QAction::triggered, account(), &PsiAccount::actionManageBookmarks);
    menu->popup(globalPos - QPoint(menu->sizeHint().width(), 0));
}

void GCMainDlg::configureRoom()
{
    if (d->configDlg)
        ::bringToFront(d->configDlg);
    else {
        auto                 c           = d->usersModel->selfContact();
        MUCItem::Role        role        = c ? c->status.mucItem().role() : MUCItem::UnknownRole;
        MUCItem::Affiliation affiliation = c ? c->status.mucItem().affiliation() : MUCItem::UnknownAffiliation;
        d->configDlg                     = new MUCConfigDlg(account(), d->mucManager, this);
        d->configDlg->setRoleAffiliation(role, affiliation);
        d->configDlg->show();
    }
}

void GCMainDlg::goDisc()
{
    resetOccupantMetadata();
    if (d->state != Private::Idle && d->state != Private::ForcedLeave) {
        d->state = Private::Idle;
        invalidateRoomConfiguration();
        setTopicAction()->setEnabled(false);
        d->act_invite->setEnabled(false);
        setStatusTabIcon(STATUS_OFFLINE);
        appendSysMsg(tr("Disconnected."), true);
        ui_.mle->chatEdit()->setEnabled(false);
    }
}

// kick, ban, removed muc, etc
void GCMainDlg::goForcedLeave()
{
    if (d->state != Private::Idle && d->state != Private::ForcedLeave) {
        goDisc();
        account()->groupChatLeave(jid().domain(), jid().node());
        d->state = Private::ForcedLeave;
    }
}

QAction *GCMainDlg::inviteAction() const { return d->act_invite; }

QAction *GCMainDlg::setTopicAction() const { return d->actions->action("gchat_set_topic"); }

QAction *GCMainDlg::configureRoomAction() const { return d->actions->action("gchat_configure"); }

bool GCMainDlg::isInactive() const { return d->state == Private::ForcedLeave; }

void GCMainDlg::reactivate()
{
    d->state = Private::Idle;
    goConn();
}

void GCMainDlg::goConn()
{
    if (d->state == Private::Idle) {
        resetOccupantMetadata();
        ui_.pb_rejoin->hide();
        d->state = Private::Connecting;
        appendSysMsg(tr("Reconnecting..."), true);

        QString host = jid().domain();
        QString room = jid().node();
        QString nick = d->self;

        if (!account()->groupChatJoin(host, room, nick, d->password)) {
            appendSysMsg(tr("Error: You are in or joining this room already!"), true);
            d->state = Private::Idle;
            ui_.pb_rejoin->setVisible(d->technicalRemoval);
        }
    }
}

void GCMainDlg::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasText())
        e->accept();
}

void GCMainDlg::dropEvent(QDropEvent *e)
{
    Jid droppedJid(e->mimeData()->text());
    if (droppedJid.isValid() && !droppedJid.node().isEmpty() && !d->usersModel->hasJid(droppedJid)) {
        account()->actionInvite(droppedJid, jid().bare());
    } else {
        shareFiles(e->mimeData());
    }
}

void GCMainDlg::pa_updatedActivity()
{
    ui_.pb_rejoin->setEnabled(account()->loggedIn());
    if (!account()->loggedIn()) {
        d->selfPingIdle_.stop();
        goDisc();
    } else {
        if (d->state == Private::Idle) {
            goConn();
        } else if (d->state == Private::Connected) {
            Status s = account()->status();
            s.setXSigned("");
            account()->groupChatSetStatus(jid().domain(), jid().node(), s);
        }
    }
}

PsiAccount *GCMainDlg::account() const { return TabbableWidget::account(); }

void GCMainDlg::leave()
{
    d->forceQuit = true;
    close();
}

void GCMainDlg::error(int, const QString &str)
{
    setTopicAction()->setEnabled(false);
    d->act_invite->setEnabled(false);
    setStatusTabIcon(STATUS_ERROR);

    if (d->state == Private::Connecting)
        appendSysMsg(tr("Unable to join groupchat.    Reason: %1").arg(str), true);
    else
        appendSysMsg(tr("Unexpected groupchat error: %1").arg(str), true);

    resetOccupantMetadata();
    d->state = Private::Idle;
    ui_.pb_rejoin->setVisible(d->technicalRemoval);
    invalidateRoomConfiguration();
}

void GCMainDlg::mucKickMsgHelper(const QString &nick, const Status &s, const QString &nickJid, const QString &title,
                                 const QString &youSimple, const QString &youBy, const QString &someoneSimple,
                                 const QString &someoneBy)
{
    QString message;

    QString     actor;
    const auto &actorRef = s.mucItem().actor();
    if (!actorRef.nick.isEmpty()) {
        actor = actorRef.nick;
    } else if (!actorRef.jid.isEmpty()) {
        actor = actorRef.jid.full();
    }
    if (nick == d->self) {
        message = youSimple;
        mucInfoDialog(title, message, s.mucItem().actor(), s.mucItem().reason());
        if (!actor.isEmpty()) {
            message = youBy.arg(actor);
        }
        goForcedLeave();
        // A technical removal may also include the ordinary kick code (307).
        // Keep rejoining explicit, including after an account reconnect.
        const auto &codes = s.getMUCStatuses();
        d->technicalRemoval = codes.contains(333) && !s.hasMUCDestroy() && !codes.contains(301)
            && !codes.contains(321) && !codes.contains(322);
        ui_.pb_rejoin->setEnabled(account()->loggedIn());
        ui_.pb_rejoin->setVisible(d->technicalRemoval);
    } else if (!actor.isEmpty()) {
        message = someoneBy.arg(nickJid, actor);
    } else {
        message = someoneSimple.arg(nickJid);
    }

    if (!s.mucItem().reason().isEmpty()) {
        message += QString(" (%1)").arg(s.mucItem().reason());
    }
    appendSysMsg(message);
}

// presence from muc itself (resource is empty)
void GCMainDlg::gcSelfPresence(const Status &s)
{
    d->gcSelfPresenceSupported = true;
    d->pendingRoomAvatar_ = s;
    scheduleOccupantMetadata();
}

void GCMainDlg::presence(const QString &nick, const Status &s)
{
    d->noteRoomActivity();
    if (s.hasError()) {
        QString message;
        if (s.errorCode() == 409) {
            message = tr("Please choose a different nickname");
            d->self = d->prev_self;
        } else {
            message = tr("An error occurred (errorcode: %1)").arg(s.errorCode());
        }
        appendSysMsg(message);
        return;
    }

    if ((nick.isEmpty()) && (s.getMUCStatuses().contains(100))) {
        d->nonAnonymous = true;
    }

    bool isSelf = (nick == d->self);
    if (isSelf) {
        if (s.isAvailable())
            setStatusTabIcon(s.type());
        UserListItem *u = account()->find(d->dlg->jid().bare());
        if (u) {
            Resource r;
            r.setName("Muc");
            r.setStatus(s);
            u->userResourceList().replace(0, r);
            account()->updateEntry(*u);
        }
        // Update configuration dialog
        if (d->configDlg) {
            d->configDlg->setRoleAffiliation(s.mucItem().role(), s.mucItem().affiliation());
        }
        configureRoomAction()->setEnabled(s.mucItem().affiliation() >= MUCItem::Member);
    }

    PsiOptions *options_ = PsiOptions::instance();

    if (s.isAvailable()) {
        // Available
        if (s.getMUCStatuses().contains(201)) {
            appendSysMsg(tr("New room created"));
            if (options_->getOption("options.muc.accept-defaults").toBool()) {
                d->mucManager->setDefaultConfiguration();
            } else if (options_->getOption("options.muc.auto-configure").toBool()) {
                QTimer::singleShot(0, this, SLOT(configureRoom()));
            }
        }

        auto contact = d->usersModel->findEntry(nick);
        if (contact == nullptr) {
            // contact joining

            MessageView mv(MessageView::MUCJoin);
            if ((!d->connecting || options_->getOption("options.ui.muc.show-initial-joins").toBool())
                && options_->getOption("options.muc.show-joins").toBool()) {
                QString message = tr("%1 has joined the room");
                if (options_->getOption("options.muc.show-role-affiliation").toBool()) {
                    if (s.mucItem().role() != MUCItem::NoRole) {
                        if (s.mucItem().affiliation() != MUCItem::NoAffiliation) {
                            message = tr("%3 has joined the room as %1 and %2")
                                          .arg(MUCManager::roleToString(s.mucItem().role(), true),
                                               MUCManager::affiliationToString(s.mucItem().affiliation(), true));
                        } else {
                            message = tr("%2 has joined the room as %1")
                                          .arg(MUCManager::roleToString(s.mucItem().role(), true));
                        }
                    } else if (s.mucItem().affiliation() != MUCItem::NoAffiliation) {
                        message = tr("%2 has joined the room as %1")
                                      .arg(MUCManager::affiliationToString(s.mucItem().affiliation(), true));
                    }
                }
                if (!s.mucItem().jid().isEmpty()) {
                    message = message.arg(QString("%1 (%2)").arg(nick, s.mucItem().jid().full()));
                } else {
                    message = message.arg(nick);
                }

                bool showStatusChanges = options_->getOption("options.muc.show-status-changes").toBool();
                if (showStatusChanges) {
                    message += tr(" and now is %1").arg(status2txt(s.type()));
                }

                mv = MessageView::mucJoinMessage(nick, int(s.type()), message, s.status(), s.priority());
                mv.setStatusChangeHidden(!showStatusChanges);
            } else {
                mv = MessageView::mucJoinMessage(nick, int(s.type()), QString(), s.status(), s.priority());
                mv.setStatusChangeHidden();
                mv.setJoinLeaveHidden();
            }
            mv.setLocal(isSelf); // hack
            dispatchMessage(mv);
        } else {
            // Status change
            if (!d->connecting && options_->getOption("options.muc.show-role-affiliation").toBool()) {
                QString message;
                QString reason;
                if (contact->status.mucItem().role() != s.mucItem().role() && s.mucItem().role() != MUCItem::NoRole) {
                    if (contact->status.mucItem().affiliation() != s.mucItem().affiliation()) {
                        message = tr("%1 is now %2 and %3")
                                      .arg(nick, MUCManager::roleToString(s.mucItem().role(), true),
                                           MUCManager::affiliationToString(s.mucItem().affiliation(), true));
                    } else {
                        message = tr("%1 is now %2").arg(nick, MUCManager::roleToString(s.mucItem().role(), true));
                    }
                    reason = s.mucItem().reason();
                } else if (contact->status.mucItem().affiliation() != s.mucItem().affiliation()) {
                    message += tr("%1 is now %2")
                                   .arg(nick, MUCManager::affiliationToString(s.mucItem().affiliation(), true));
                    reason = s.mucItem().reason();
                }

                if (!reason.isEmpty()) {
                    message += tr(" (Reason: %1)").arg(reason);
                }

                if (!message.isEmpty()) {
                    appendSysMsg(message);
                }
            }
            if (!d->connecting && options_->getOption("options.muc.show-status-changes").toBool()) {
                bool statusWithPriority = options_->getOption("options.ui.muc.status-with-priority").toBool();
                if (s.status() != contact->status.status() || s.show() != contact->status.show()
                    || (statusWithPriority && s.priority() != contact->status.priority())) {
                    dispatchMessage(MessageView::statusMessage(nick, int(s.type()), s.status(), s.priority()));
                }
            }
        }
        // A reused nickname must not inherit a former occupant's real JID.
        formerParticipantAddresses_.remove(nick);
        d->usersModel->updateEntry(nick, s);
        if (isSelf && d->topicDlg)
            d->topicDlg->setEditable(canChangeTopic());
        // if(!nick.isEmpty())
        //    avatarUpdated(jidForNick(nick)); // only by event from AvatarFactory we should do this
    } else {
        // Unavailable
        if (s.hasMUCDestroy()) {
            // Room was destroyed
            QString message = tr("This room has been destroyed.");
            QString log     = message;
            if (!s.mucDestroy().reason().isEmpty()) {
                message += "\n";
                QString reason = tr("Reason: %1").arg(s.mucDestroy().reason());
                message += reason;
                log += " " + reason;
            }
            if (!s.mucDestroy().jid().isEmpty()) {
                message += "\n";
                message += tr("Do you want to join the alternate venue '%1'?").arg(s.mucDestroy().jid().full());
                int ret
                    = QMessageBox::information(this, tr("Room Destroyed"), message, QMessageBox::Yes, QMessageBox::No);
                if (ret == QMessageBox::Yes) {
                    account()->actionJoin(s.mucDestroy().jid().full());
                }
            } else {
                QMessageBox::information(this, tr("Room Destroyed"), message);
            }
            appendSysMsg(log);
            goForcedLeave();
        }

        QString message;
        QString nickJid;
        auto    contact = d->usersModel->findEntry(nick);
        if (contact && !contact->status.mucItem().jid().isEmpty()) {
            nickJid = QString("%1 (%2)").arg(nick, contact->status.mucItem().jid().full());
        } else {
            nickJid = nick;
        }

        bool suppressDefault = false;

        if (s.getMUCStatuses().contains(301)) {
            // Ban
            mucKickMsgHelper(nick, s, nickJid, tr("Banned"), tr("You have been banned from the room"),
                             tr("You have been banned from the room by %1"), tr("%1 has been banned"),
                             tr("%1 has been banned by %2"));
            suppressDefault = true;
        }
        if (s.getMUCStatuses().contains(333)) {
            if (nick == d->self || options_->getOption("options.ui.muc.show-technical-kicks").toBool())
                mucKickMsgHelper(nick, s, nickJid, tr("Removed"),
                                 tr("You have been removed from the room due to technical problem"),
                                 tr("You have been removed from the room by %1 due to technical problem"),
                                 tr("%1 has been removed from the room due to technical problem"),
                                 tr("%1 has been removed from the room by %2 due to technical problem"));
            suppressDefault = true;
        } else if (s.getMUCStatuses().contains(307)) {
            const auto actor    = s.mucItem().actor();
            const bool hasActor = !actor.nick.isEmpty() || !actor.jid.isEmpty();
            if (nick == d->self || !MucAlertPolicy::isOpenfirePingTimeout(s.mucItem().reason(), hasActor)
                || options_->getOption("options.ui.muc.show-technical-kicks").toBool()) {
                mucKickMsgHelper(nick, s, nickJid, tr("Kicked"), tr("You have been kicked from the room"),
                                 tr("You have been kicked from the room by %1"), tr("%1 has been kicked"),
                                 tr("%1 has been kicked by %2"));
            }
            suppressDefault = true;
        }
        if (s.getMUCStatuses().contains(321)) {
            // Remove due to affiliation change
            mucKickMsgHelper(nick, s, nickJid, tr("Removed"),
                             tr("You have been removed from the room due to an affiliation change"),
                             tr("You have been removed from the room by %1 due to an affiliation change"),
                             tr("%1 has been removed from the room due to an affilliation change"),
                             tr("%1 has been removed from the room by %2 due to an affilliation change"));
            suppressDefault = true;
        }
        if (s.getMUCStatuses().contains(322)) {
            mucKickMsgHelper(nick, s, nickJid, tr("Removed"),
                             tr("You have been removed from the room because the room was made members only"),
                             tr("You have been removed from the room by %1 because the room was made members only"),
                             tr("%1 has been removed from the room because the room was made members-only"),
                             tr("%1 has been removed from the room by %2 because the room was made members-only"));
            suppressDefault = true;
        }

        if (!d->connecting && !suppressDefault && options_->getOption("options.muc.show-joins").toBool()) {
            if (s.getMUCStatuses().contains(303)) {
                message = tr("%1 is now known as %2").arg(nick, s.mucItem().nick());
                formerParticipantAddresses_.remove(s.mucItem().nick());
                d->usersModel->updateEntry(s.mucItem().nick(), s);
                dispatchMessage(MessageView::nickChangeMessage(nick, s.mucItem().nick()));
            } else {
                // contact leaving
                message = tr("%1 has left the room").arg(nickJid);
                if (!s.status().isEmpty()) {
                    message += QString(" (%1)").arg(s.status());
                }
                dispatchMessage(MessageView::mucPartMessage(nick, message, s.status()));
            }
        } else {
            MessageView mv = MessageView::mucPartMessage(nick);
            mv.setJoinLeaveHidden();
            dispatchMessage(mv);
        }
        if (auto *former = d->usersModel->findEntry(nick)) {
            const auto real = former->status.mucItem().jid();
            if (real.isValid() && !real.isEmpty()) {
                if (formerParticipantAddresses_.size() >= 256)
                    formerParticipantAddresses_.erase(formerParticipantAddresses_.begin());
                formerParticipantAddresses_.insert(nick, real);
            }
        }
        d->usersModel->removeEntry(nick);
    }

    if (isSelf)
        nativeTimeline_->refreshRetractionActions();
    if (!nick.isEmpty()) {
        const Jid occupant = jidForNick(nick);
        auto *caps = account()->client()->capsManager();
        if (s.isAvailable() && s.caps().isValid()) {
            caps->observeCaps(occupant, s.caps());
            if (d->nonAnonymous && !s.mucItem().jid().isEmpty() && s.mucItem().jid().isValid())
                caps->observeCaps(s.mucItem().jid(), s.caps());
        } else if (!s.isAvailable()) {
            caps->disableCaps(occupant);
            d->requestedAvatars_.remove(nick);
        }
        account()->avatarFactory()->statusUpdate(occupant, s, AvatarFactory::MucUser);
    }
    // XEP-0045: the room sends the initial occupant presences before our
    // available self-presence (110). Do not infer readiness from a timer.
    if (s.isAvailable() && s.getMUCStatuses().contains(110) && !d->initialRosterReady_) {
        d->initialRosterReady_ = true;
        qCDebug(MucMetadata::log).noquote() << "MUC_METADATA_READY" << jid().bare()
                                         << d->usersModel->nickList().size();
    }
    scheduleOccupantMetadata();
}

XMPP::Jid GCMainDlg::jidForNick(const QString &nick) const { return Jid(jid()).withResource(nick); }

void GCMainDlg::resetOccupantMetadata()
{
    d->initialRosterReady_ = false;
    d->occupantMetadataTimer_.stop();
    d->requestedAvatars_.clear();
    d->requestedCaps_.clear();
    d->pendingRoomAvatar_.reset();
    auto *caps = account()->client()->capsManager();
    for (const auto &nick : d->usersModel->nickList()) {
        const auto occupant = jidForNick(nick);
        caps->disableCaps(occupant);
        account()->avatarFactory()->forgetMucOccupant(occupant);
    }
}

void GCMainDlg::scheduleOccupantMetadata()
{
    if (d->initialRosterReady_ && d->state == Private::Connected && account()->isConnected()
        && isVisible() && !window()->isMinimized() && !d->occupantMetadataTimer_.isActive())
        d->occupantMetadataTimer_.start();
}

bool GCMainDlg::needsOccupantAvatar(const QString &nick, const QByteArray &hash) const
{
    if (!d->initialRosterReady_ || d->state != Private::Connected || !account()->isConnected()
        || !isVisible() || window()->isMinimized())
        return false;
    const auto *contact = d->usersModel->findEntry(nick);
    if (!contact || !contact->status.isAvailable() || !contact->status.photoHash()
        || *contact->status.photoHash() != hash)
        return false;
    return (PsiOptions::instance()->getOption("options.ui.muc.userlist.avatars.show").toBool()
            && ui_.lv_users->visibleNicks().contains(nick))
        || nativeTimeline_->visibleAvatarNicks().contains(nick);
}

void GCMainDlg::requestVisibleOccupantMetadata()
{
    if (!d->initialRosterReady_ || d->state != Private::Connected || !account()->isConnected()
        || !isVisible() || window()->isMinimized())
        return;
    if (d->pendingRoomAvatar_ && PsiOptions::instance()->getOption("options.ui.chat.avatars.show").toBool()) {
        const auto status = *d->pendingRoomAvatar_;
        d->pendingRoomAvatar_.reset();
        account()->avatarFactory()->statusUpdate(jid(), status, AvatarFactory::MucRoom);
        scheduleOccupantMetadata();
        return;
    }
    const auto roster = ui_.lv_users->visibleNicks();
    auto avatars = nativeTimeline_->visibleAvatarNicks();
    if (PsiOptions::instance()->getOption("options.ui.muc.userlist.avatars.show").toBool())
        for (const auto &nick : roster)
            avatars.insert(nick);

    for (const auto &nick : avatars) {
        if (nick == d->self)
            continue;
        const auto *contact = d->usersModel->findEntry(nick);
        if (!contact || !contact->status.isAvailable() || !contact->status.photoHash())
            continue;
        const auto hash = *contact->status.photoHash();
        if (hash.size() != 20 || d->requestedAvatars_.value(nick) == hash)
            continue;
        d->requestedAvatars_.insert(nick, hash);
        const QPointer<GCMainDlg> guard(this);
        if (account()->avatarFactory()->requestMucAvatar(jidForNick(nick), hash, [guard, nick, hash] {
                if (!guard)
                    return false;
                if (guard->needsOccupantAvatar(nick, hash))
                    return true;
                if (guard->d->requestedAvatars_.value(nick) == hash)
                    guard->d->requestedAvatars_.remove(nick);
                return false;
            })) {
            scheduleOccupantMetadata();
            return;
        }
    }
    // Client icons are optional too. Discover only a currently visible row
    // when the user enabled them, at most one new request per timer tick.
    if (PsiOptions::instance()->getOption("options.ui.muc.userlist.show-client-icons").toBool()) {
        auto *caps = account()->client()->capsManager();
        for (const auto &nick : roster) {
            if (nick == d->self || d->requestedCaps_.size() >= Private::MaxOptionalCapsAttempts)
                continue;
            const auto occupant = jidForNick(nick);
            const auto spec = caps->capsSpec(occupant);
            if (!spec.isValid() || d->requestedCaps_.contains(spec.flatten()))
                continue;
            d->requestedCaps_.insert(spec.flatten());
            if (caps->requestCaps(occupant)) {
                scheduleOccupantMetadata();
                return;
            }
        }
    }
}

void GCMainDlg::avatarUpdated(const Jid &jid_)
{
    if (jid_.compare(jid(), false)) {
        if (nativeTimeline_)
            nativeTimeline_->refreshAvatars();
        if (jid_.resource().isEmpty()) {
            setMucSelfAvatar();
            return;
        }
        d->usersModel->updateAvatar(jid_.resource());
    }
}

void GCMainDlg::message(const Message &_m, const PsiEvent::Ptr &e)
{
    Message       m    = _m;
    const Message dm   = m.displayMessage();
    QString       from = dm.from().resource();
    d->alert           = false;

    if (from == d->self && !dm.spooled() && pendingEchoTimers_.contains(dm.id()))
        qCDebug(roomSendTiming) << "echoMs" << pendingEchoTimers_.take(dm.id()).elapsed();

    if (dm.getMUCStatuses().contains(100)) {
        d->nonAnonymous = true;
    }
    if (dm.getMUCStatuses().contains(172)) {
        d->nonAnonymous = true;
    }
    if (dm.getMUCStatuses().contains(173)) {
        d->nonAnonymous = false;
    }
    if (dm.getMUCStatuses().contains(174)) {
        d->nonAnonymous = false;
    }
    if (dm.getMUCStatuses().contains(104) || dm.getMUCStatuses().contains(172)
        || dm.getMUCStatuses().contains(173) || dm.getMUCStatuses().contains(174)) {
        // Room configuration may have changed membership or anonymity.
        d->mucManager->invalidateMemberCache();
        updateConfiguration();
    }

    PsiOptions *options = PsiOptions::instance();

    QString topic;
    if (!dm.subjectMap().isEmpty() && dm.isPureSubject()) {
        d->subjectMap.clear();
        auto sm = dm.subjectMap();
        for (auto l = sm.constBegin(); l != sm.constEnd(); ++l) {
            d->subjectMap.insert(LanguageManager::fromString(l.key()), l.value());
        }
        auto langs = d->subjectMap.keys();
        auto langsSet         = QSet<LanguageManager::LangId>(langs.begin(), langs.end());
        auto preferredSubject = LanguageManager::bestUiMatch(langsSet, true);
        if (preferredSubject.count()) {
            topic = d->subjectMap.value(preferredSubject.first());
        }
    }

    if (!topic.isNull()) {
        if (d->lastTopic == topic) {
            return; // ignore same topic
        }
        d->lastTopic           = topic;
        QString subjectTooltip = TextUtil::plain2rich(topic);
        subjectTooltip         = TextUtil::linkify(subjectTooltip);
        if (options->getOption("options.ui.emoticons.use-emoticons").toBool()) {
            subjectTooltip = TextUtil::emoticonify(subjectTooltip);
        }

        QString sysMsg;
        if (from.isEmpty()) {
            // The topic was set by the server
            // ugly trick
            int btStart = dm.body().indexOf(topic);
            sysMsg      = btStart > 0 ? dm.body().left(btStart).remove(": ") : tr("The topic has been set to");
        } else {
            sysMsg = QString(from) + (topic.isEmpty() ? tr(" has unset the topic") : tr(" has set the topic to"));
        }
        MessageView tv = MessageView::subjectMessage(topic, sysMsg);
        tv.setDateTime(dm.timeStamp());

        ui_.le_topic->setText(topic.replace("\n\n", " || ")
                                  .replace("\n", " | ")
                                  .replace("\t", " ")
                                  .replace(QRegularExpression("\\s{2,}"), " "));
        ui_.le_topic->setCursorPosition(0);
        ui_.le_topic->setToolTip(QString("<qt><p>%1</p></qt>").arg(subjectTooltip));

        dispatchMessage(tv);
        return;
    }

    if (dm.moderatedRetraction().kind == Message::ModeratedRetraction::Kind::Action) {
        if (dm.from().isBare() && dm.from().compare(jid(), false))
            nativeTimeline_->applyModeratedRetraction(dm.retraction());
        return;
    }
    if (dm.moderatedRetraction().kind == Message::ModeratedRetraction::Kind::Tombstone)
        return; // Tombstones are authoritative only inside a verified archive result.
    MessageView protocol(MessageView::System);
    if (MessageView::protocolMessage(dm, from == nick(), protocol)) {
        if (e && e->type() == PsiEvent::Message)
            protocol.setMucAuthor(e.staticCast<MessageEvent>()->mucAuthor());
        dispatchMessage(protocol);
        return;
    }

    // Both a share and a forwarded quote can stand alone without an outer body.
    if (dm.body().isEmpty() && !MessageFileShares::hasFileShares(dm) && !MessageForward::hasQuote(dm))
        return;

    // Do not mistake a nickname mentioned inside somebody else's quote for
    // a direct mention in the new message.
    auto    reply       = parseMessageReply(dm);
    auto   &quoted      = reply.quote;
    QString visibleBody = reply.bodyWithoutQuote(dm.body());
    if (!dm.reply().isValid()) {
        // Old rooms without XEP-0359/MAM may send a plain-text quote instead
        // of a protocol reference. Extract its author before highlighting.
        const bool media = !dm.urlList().isEmpty() || !dm.fileSharings().isEmpty();
        const int quoteEnd = plainQuotePrefix(dm.body(), &quoted, media);
        if (quoteEnd > 0)
            visibleBody.remove(0, quoteEnd);
    }

    if (!d->self.isEmpty() && from != d->self) {
        if (visibleBody.contains(d->self, Qt::CaseInsensitive))
            d->alert = true;
        if (quoted.isValid()) {
            const XMPP::Jid target(quoted.to);
            const bool addressedToSelf = !quoted.to.isEmpty() && target.isValid()
                && (target.compare(jid().withResource(d->self)) || target.compare(account()->jid(), false));
            const bool referencesOwnMessage = quoted.hasReference() && nativeTimeline_
                && nativeTimeline_->replyReferencesLocalMessage(quoted);
            if (MucAlertPolicy::quotesSelf(quoted, d->self, addressedToSelf, referencesOwnMessage))
                d->alert = true;
        }
    }

    if (!d->self.isEmpty() && visibleBody.startsWith(d->self))
        d->lastReferrer = dm.from().resource();

    if (options->getOption("options.ui.muc.use-highlighting").toBool()) {
        QStringList highlightWords = options->getOption("options.ui.muc.highlight-words").toStringList();
        for (const QString &word : std::as_const(highlightWords)) {
            if (!word.isEmpty() && from != d->self && visibleBody.contains(word, Qt::CaseInsensitive))
                d->alert = true;
        }
    }

    // play sound?
    if (from == d->self) {
        if (!dm.spooled())
            account()->playSound(PsiAccount::eSend);
    } else {
        if (d->alert
            || (options->getOption("options.ui.notifications.sounds.notify-every-muc-message").toBool() && !dm.spooled()
                && !from.isEmpty()))
            account()->playSound(PsiAccount::eGroupChat);

        if (d->alert
            || (options->getOption("options.ui.notifications.passive-popups.notify-every-muc-message").toBool()
                && !dm.spooled() && !from.isEmpty())) {
            if (!dm.spooled() && !isActiveTab() && !dm.from().resource().isEmpty()) {
                XMPP::Jid    jid = dm.from() /*.withDomain("")*/;
                UserListItem i;
                i.setPrivate(true);
                account()->psi()->popupManager()->doPopup(account(), PopupManager::AlertGcHighlight, jid,
                                                          dm.from().resource(), &i, e);
            }
        }
    }

    if (from.isEmpty()) {
        auto mv = MessageView::systemMessage(dm.body());
        mv.setDateTime(dm.timeStamp());
        dispatchMessage(mv);
    } else
        appendMessage(m, d->alert, e && e->type() == PsiEvent::Message ? e.staticCast<MessageEvent>() : MessageEvent::Ptr());
}

void GCMainDlg::joined()
{
    if (d->state == Private::Connecting) {
        d->usersModel->clear();
        d->technicalRemoval = false;
        ui_.pb_rejoin->hide();
        d->state = Private::Connected;
        setTopicAction()->setEnabled(true);
        d->act_invite->setEnabled(true);
        setStatusTabIcon(STATUS_ONLINE);
        ui_.mle->chatEdit()->setEnabled(true);
        setConnecting();
        appendSysMsg(tr("Connected."), true);
        updateConfiguration();
    }
    account()->addMucItem(d->dlg->jid().bare());
    d->noteRoomActivity();
    // Local history can render immediately. Start the room archive with
    // the result of this join's disco, including a failed discovery.
    mamArchiveReady_ = !roomDiscoTask_;
    mamRefreshTail_ = !mamBeforeId_.isEmpty();
    if (nativeTimeline_) {
        nativeTimeline_->setHistoryExhausted(false);
        nativeTimeline_->maybeContinueInitialHistoryFill();
    }
    scheduleOccupantMetadata();
    qCDebug(PsiMam::historyLog) << "room-joined account=" << account()->id() << "peer=" << jid().bare()
                                << "widget=" << nativeTimeline_ << "archiveReady=" << mamArchiveReady_;
}

void GCMainDlg::setPassword(const QString &p) { d->password = p; }

const QString &GCMainDlg::nick() const { return d->self; }

const QDateTime &GCMainDlg::lastMsgTime() const { return d->lastMsgTime; }

bool GCMainDlg::isLastMessageAlert() const { return d->alert; }

#ifdef PSI_RC_MUC_RUNTIME_TEST
bool GCMainDlg::rcRosterAlerting() const
{
    auto *contact = account()->findContact(jid());
    if (!contact)
        qFatal("RC_MUC_PROBE room missing from roster");
    return contact->alerting();
}
#endif

void GCMainDlg::appendSysMsg(const QString &str, bool alert)
{
    MessageView mv = MessageView::systemMessage(str);
    mv.setAlert(alert && PsiOptions::instance()->getOption(QStringLiteral("options.ui.muc.use-highlighting")).toBool());
    dispatchMessage(mv);
}

void GCMainDlg::dispatchMessage(const MessageView &mv, const MessageEvent::Ptr &delivery)
{
    if (mv.type() == MessageView::DeliveryReceipt) {
        if (nativeTimeline_)
            nativeTimeline_->appendMessage(mv);
        return;
    }
    // MUC history synchronization uses this timestamp. Do not depend on the
    // hidden QTextEdit's rendering to maintain it.
    if ((mv.type() == MessageView::Message || mv.type() == MessageView::Subject)
        && (!d->lastMsgTime.isValid() || mv.dateTime() > d->lastMsgTime))
        d->lastMsgTime = mv.dateTime();

    if (d->trackBar && !mv.isLocal() && !mv.isSpooled() && mv.reactionsId().isEmpty())
        d->doTrackBar();

    if (nativeTimeline_) {
        appendLiveHistoryMessage(nativeTimeline_, mv, delivery);
        if (mv.type() == MessageView::Message)
            QTimer::singleShot(0, this, &GCMainDlg::updateDisplayedSync);
    }
    if (mv.isAlert())
        doAlert();
}

void GCMainDlg::updateDisplayedSync()
{
    if (!nativeTimeline_)
        return;
    const Jid room(jid().bare());
    if (nativeTimeline_->applyDisplayedSync(account()->displayedSync()->ids(room, true))) {
        const auto position = nativeTimeline_->displayedSyncPosition();
        account()->displayedSync()->notePosition(room, true, position.first, position.second);
        d->pending = qMin(d->pending, nativeTimeline_->unreadIncomingCount());
        d->hPending = qMin(d->hPending, nativeTimeline_->unreadIncomingAlertCount());
        if (auto *u = account()->find(room)) {
            u->setPending(d->pending, d->hPending);
            account()->updateEntry(*u);
        }
        if (d->pending == 0)
            doFlash(false);
        invalidateTab();
        emit unreadStateChanged();
    }
    const bool active = isActiveTab();
    const bool ready = account()->displayedSync()->ready();
    const bool archiveSettled = !mamBeforeId_.isEmpty() || mamExhausted_;
    if (active && mamArchiveReady_ && ready && archiveSettled) {
        const auto position = nativeTimeline_->visibleDisplayedSyncPosition(account()->displayedSync()->knownTime(room, true));
        qCDebug(PsiMam::historyLog) << "room-mds candidate=" << !position.first.isEmpty()
                                    << "timeValid=" << position.second.isValid();
        account()->displayedSync()->publish(room, true, position.first, position.second);
    } else {
        qCDebug(PsiMam::historyLog) << "room-mds blocked active=" << active << "archiveReady=" << mamArchiveReady_
                                    << "pepReady=" << ready << "archiveSettled=" << archiveSettled;
    }
}

void GCMainDlg::loadOlderMamMessages()
{
    if (!nativeTimeline_ || mamTask_ || localHistoryLoading_)
        return;
    qCDebug(PsiMam::historyLog) << "room-load account=" << account()->id() << "peer=" << jid().bare()
                                << "ready=" << mamArchiveReady_ << "mamExhausted=" << mamExhausted_
                                << "localExhausted=" << localExhausted_ << "refreshTail=" << mamRefreshTail_
                                << "before=" << mamBeforeId_;
    nativeTimeline_->setHistoryLoading(true);
    const bool initialAtEnd = mamBeforeId_.isEmpty() && nativeTimeline_->isAtEnd();
    localHistoryLoading_ = true;
    const quint64 generation = localHistoryGeneration_;
    const QString localPeer = jid().bare();
    const bool readLocal = !localExhausted_;
    prependLocalChatHistoryAsync(
        nativeTimeline_, account(), localPeer, true, nick(), localBeforeId_, localExhausted_,
        [this, generation, localPeer, initialAtEnd, readLocal](qint64 before, bool exhausted, bool success) {
            if (generation != localHistoryGeneration_)
                return;
            localHistoryLoading_ = false;
            if (!success) {
                nativeTimeline_->setHistoryLoading(false);
                nativeTimeline_->stopHistoryFill();
                return;
            }
            localBeforeId_ = before;
            localExhausted_ = exhausted;
            if (mamTask_)
                return;
            if (initialAtEnd)
                nativeTimeline_->scrollToEnd();
            // A local page may have satisfied the widget's outstanding demand.
            // Only another widget request may advance from SQLite to MAM.
            if (readLocal) {
                nativeTimeline_->setHistoryLoading(false);
                const bool archiveAvailable = mamArchiveReady_ && account()->isConnected()
                    && d->state == Private::Connected && (!mamExhausted_ || mamRefreshTail_);
                nativeTimeline_->setHistoryExhausted(localExhausted_ && !archiveAvailable);
                nativeTimeline_->maybeContinueInitialHistoryFill();
                updateDisplayedSync();
                return;
            }
            if ((mamExhausted_ && !mamRefreshTail_) || !mamArchiveReady_ || !account()->isConnected() || d->state != Private::Connected) {
                nativeTimeline_->setHistoryLoading(false);
                nativeTimeline_->setHistoryExhausted(localExhausted_);
                if (mamExhausted_ && !localExhausted_)
                    nativeTimeline_->maybeContinueInitialHistoryFill();
                updateDisplayedSync();
                return;
            }
            const auto room = jid().withResource({});
            const bool refreshTail = mamRefreshTail_;
            const QString requestedBefore = refreshTail ? QString() : mamBeforeId_;
            mamRefreshTail_ = false;
            if (requestedBefore.isEmpty())
                mamSeenBeforeIds_.clear();
            const int stanzaLimit = nativeTimeline_->suggestedOlderHistoryPageSize();
            qCDebug(PsiMam::historyLog).noquote()
                << " room request" << room.bare() << "before=" << requestedBefore << "refreshTail=" << refreshTail
                << "visibleRows=" << nativeTimeline_->messageCount() << "stanzas=" << stanzaLimit
                << "localExhausted=" << localExhausted_;
            HistorySync::Query query;
            query.cursor = requestedBefore;
            query.limit = stanzaLimit;
            query.archiveFeatures = d->roomFeatures;
            auto *task = new HistorySync(account(), query, room.bare(), true, this);
            mamTask_ = task;
            connect(task, &HistorySync::finished, this, [this, task, room, requestedBefore] {
                if (mamTask_ != task)
                    return;
                mamTask_.clear();
                nativeTimeline_->setHistoryLoading(false);
                if (!task->success() || !room.compare(jid(), false)) {
                    qCWarning(PsiMam::historyLog) << "room-query-failed account=" << account()->id() << "peer=" << room.bare()
                                                  << "before=" << requestedBefore << "error=" << task->statusString();
                    nativeTimeline_->stopHistoryFill();
                    // A missing/forbidden archive leaves the ordinary live room history intact.
                    // A reconnect retries from the same cursor after joining the room again.
                    // Failure is not proof of the archive boundary. Pause automatic
                    // filling, but let a later user gesture/rejoin retry this cursor.
                    nativeTimeline_->setHistoryExhausted(false);
                    task->deleteLater();
                    return;
                }
                const auto    loaded   = nativeArchivePage(account(), task, room, true, nick());
                const auto   &page     = loaded.messages;
                const QString oldest   = loaded.uids.value(0);
                const bool initial = requestedBefore.isEmpty();
                const bool atEnd = nativeTimeline_->isAtEnd();
                const bool repeated = !oldest.isEmpty() && (oldest == requestedBefore || mamSeenBeforeIds_.contains(oldest));
                mamExhausted_       = task->isComplete() || oldest.isEmpty() || repeated;
                if (repeated) {
                    qCWarning(PsiMam::historyLog) << "room-cursor-cycle peer=" << room.bare() << "cursor=" << oldest;
                    nativeTimeline_->stopHistoryFill();
                }
                if (!oldest.isEmpty()) {
                    mamSeenBeforeIds_.insert(oldest);
                    mamBeforeId_ = oldest;
                }
                const int added = nativeTimeline_->prependArchivePage(page);
                nativeTimeline_->restoreArchiveSnapshot(task->archiveSnapshot().resultCount, task->archiveSnapshot().lastUid);
                nativeTimeline_->observeArchivePage(loaded.uids, task->resultCount(), task->firstResultIndex(), requestedBefore,
                                                    {}, true, task->isStable());
                nativeTimeline_->setHistoryExhausted(mamExhausted_ && localExhausted_);
                if (initial && atEnd)
                    nativeTimeline_->scrollToEnd();
                qCDebug(PsiMam::historyLog).noquote()
                    << " room result" << room.bare() << "before=" << requestedBefore << "events=" << task->archive().size()
                    << "visibleCandidates=" << loaded.visibleMessages << "protocolEvents=" << loaded.protocolEvents
                    << "addedRows=" << added << "totalRows=" << nativeTimeline_->messageCount()
                    << "fromCache=" << task->fromCache() << "mamExhausted=" << mamExhausted_
                    << "localExhausted=" << localExhausted_;
                nativeTimeline_->maybeContinueInitialHistoryFill();
                task->deleteLater();
                updateDisplayedSync();
            });
            task->go();
        },
        {},
        [this, generation, localPeer] {
            return generation == localHistoryGeneration_ && jid().bare() == localPeer;
        });
}

void GCMainDlg::loadMamRange(const MamHistorySource::Request &request)
{
    if (!nativeTimeline_ || !mamArchiveReady_ || !account()->isConnected()) {
        if (nativeTimeline_)
            nativeTimeline_->completeArchiveRange(request, false, tr("Account is offline"));
        return;
    }
    if (mamTask_) {
        mamTask_->safeDelete();
        mamTask_.clear();
    }
    HistorySync::Query query;
    query.mode          = request.kind == MamHistorySource::Request::Index ? HistorySync::Query::Index
                 : request.kind == MamHistorySource::Request::After        ? HistorySync::Query::After
                                                                           : HistorySync::Query::Before;
    query.cursor        = request.cursor;
    query.index         = request.index;
    query.limit         = request.limit;
    query.snapshotCount = request.snapshotCount;
    query.archiveFeatures = d->roomFeatures;
    const auto peer     = jid().withResource({});
    auto      *task     = new HistorySync(account(), query, peer.bare(), true, this);
    mamTask_            = task;
    nativeTimeline_->setHistoryLoading(true);
    connect(task, &HistorySync::finished, this, [this, task, request, peer] {
        if (mamTask_ != task)
            return;
        mamTask_.clear();
        const bool samePeer   = peer.compare(jid(), false);
        const bool positioned = request.kind != MamHistorySource::Request::Index || task->firstResultIndex() >= 0;
        if (task->success() && samePeer && positioned) {
            const auto page = nativeArchivePage(account(), task, peer, true, nick());
            if (!page.uids.isEmpty()
                && (request.kind == MamHistorySource::Request::Before
                    || (task->firstResultIndex() >= 0
                        && (nativeTimeline_->historySource().rankOfUid(mamBeforeId_) < 0
                            || task->firstResultIndex() < nativeTimeline_->historySource().rankOfUid(mamBeforeId_)))))
                mamBeforeId_ = page.uids.first();
            if ((request.kind == MamHistorySource::Request::Before && task->isComplete())
                || (request.kind == MamHistorySource::Request::Index && task->firstResultIndex() == 0))
                mamExhausted_ = true;
            nativeTimeline_->setHistoryExhausted(mamExhausted_ && localExhausted_);
            nativeTimeline_->prependArchivePage(page.messages);
            nativeTimeline_->restoreArchiveSnapshot(task->archiveSnapshot().resultCount,
                                                    task->archiveSnapshot().lastUid);
            nativeTimeline_->observeArchivePage(
                page.uids, task->resultCount(), task->firstResultIndex(),
                request.kind == MamHistorySource::Request::Before ? request.cursor : QString(),
                request.kind == MamHistorySource::Request::After ? request.cursor : QString(), false, task->isStable());
        }
        nativeTimeline_->completeArchiveRange(request, task->success() && samePeer && positioned,
                                              positioned ? task->statusString()
                                                         : tr("Archive response omitted the requested index"),
                                              task->queryComplete());
        task->deleteLater();
    });
    task->go();
}

void GCMainDlg::appendMessage(const Message &m, bool alert, const MessageEvent::Ptr &delivery)
{
    d->noteRoomActivity();
    Message dm = m.displayMessage();
    // figure out the encryption state
    const bool encChanged = !dm.spooled() && dm.decryptionFailure() == Message::DecryptionFailure::None
        && lastWasEncrypted_ != dm.wasEncrypted();
    if (encChanged) {
        lastWasEncrypted_ = dm.wasEncrypted();
        const bool encEnabled = lastWasEncrypted_;
        QString msg = QString("<icon name=\"psi/cryptoNo\"> ") + tr("Encryption is disabled");
        if (encEnabled) {
            if (!dm.encryptionProtocol().isEmpty()) {
                msg = QString("<icon name=\"psi/cryptoYes\"> ")
                    + tr("%1 encryption is enabled").arg(dm.encryptionProtocol());
            } else {
                msg = QString("<icon name=\"psi/cryptoYes\"> ") + tr("Encryption is enabled");
            }
        }
        dispatchMessage(MessageView::fromHtml(msg, MessageView::System));
    }

    MessageView mv(MessageView::Message);
    if (dm.body() != dm.body(dm.lang()))
        mv.preserveHistoryPayload();
    const bool renderHtml = PsiOptions::instance()->getOption("options.html.chat.render").toBool()
        && !dm.html().body().firstChild().isNull();
    if (renderHtml) {
        mv.setHtml(dm.html().toString("span"));
    } else {
        mv.setPlainText(dm.body());
    }
    if (!PsiOptions::instance()->getOption("options.ui.muc.use-highlighting").toBool())
        alert = false;
    mv.setMessageId(dm.id());
    // The room-assigned XEP-0359 ID is the MAM UID for this archive. Keep
    // that identity across the join-history/live/EDB/MAM delivery paths.
    const auto archiveId = dm.stanzaId(jid().withResource({})).id;
    mv.setArchiveId(archiveId);
    mv.setDisplayedSyncId(archiveId);
    if (dm.spooled() && !archiveId.isEmpty() && mamBeforeId_.isEmpty() && !mamTask_) {
        mamBeforeId_ = archiveId;
        // A page strictly before the join backlog would skip the deliveries
        // that still need confirmation once room discovery finishes.
        if (roomDiscoTask_)
            mamRefreshTail_ = true;
    }
    mv.setReactionTargetId(MessageView::reactionTarget(dm));
    mv.setRetractionTargetId(MessageView::retractionTarget(dm));
    mv.setRoomStanzaId(dm.stanzaId(Jid(jid().bare())).id);
    if (delivery)
        mv.setMucAuthor(delivery->mucAuthor());
    mv.setEncrypted(dm.wasEncrypted(), dm.encryptionProtocol());
    mv.setAlert(alert);
    mv.setUserId(dm.from().full()); // theoretically, this can be inferred from the chat dialog properties
    mv.setNick(dm.from().resource());
    mv.setLocal(mv.nick() == d->self);
    mv.setSpooled(dm.spooled());
    mv.setDateTime(dm.timeStamp());
    mv.setReplaceId(dm.replaceId());
    account()->psi()->fileSharingManager()->fillMessageView(mv, dm, account());
    mv.setReplyMetadata(dm);
    mv.setForwardSource(dm, false, renderHtml);

    dispatchMessage(mv, delivery);

    // if we're not active, notify the user by changing the title
    if (!isActiveTab() && !mv.isLocal()) {
        ++d->pending;
        if (alert)
            ++d->hPending;
        UserListItem *u = account()->find(d->dlg->jid().bare());
        if (u) {
            u->setPending(d->pending, d->hPending);
            account()->updateEntry(*u);
        }
        invalidateTab();
        emit unreadStateChanged();
    }

    // if the message spoke to us, alert the user before closing this window
    // except that keepopen doesn't seem to be implemented for this class yet.
    /*if(alert) {
        d->keepOpen = true;
        QTimer::singleShot(1000, this, SLOT(setKeepOpenFalse()));
                }*/
    emit messageAppended(dm.body(), nativeTimeline_);
}

void GCMainDlg::doAlert()
{
    if (!isActiveTab())
        if (PsiOptions::instance()->getOption("options.ui.flash-windows").toBool())
            doFlash(true);
}

const QString &GCMainDlg::getDisplayName() const { return d->mucName; }

QString GCMainDlg::desiredCaption() const
{
    QString cap = "";

    if (d->pending > 0) {
        cap += "* ";
        if (d->pending > 1) {
            cap += QString("[%1] ").arg(d->pending);
        }
    }
    cap += getDisplayName();

    return cap;
}

void GCMainDlg::setLooks()
{
    const QString css = PsiOptions::instance()->getOption("options.ui.chat.css").toString();
    if (!css.isEmpty()) {
        setStyleSheet(css);
        d->mle()->setCssString(css);
    }
    ui_.vsplitter->optionsChanged();

    // update the fonts
    QFont f;
    f.fromString(PsiOptions::instance()->getOption("options.ui.look.font.chat").toString());
    nativeTimeline_->setFont(f);
    ui_.mle->chatEdit()->setFont(f);

    f.fromString(PsiOptions::instance()->getOption("options.ui.look.font.contactlist").toString());
    ui_.lv_users->setFont(f);

    if (PsiOptions::instance()->getOption("options.ui.contactlist.toolbars.m1.visible").toBool()) {
        ui_.toolbar->show();
        ui_.tb_emoticons->hide();
    } else {
        ui_.toolbar->hide();
        ui_.tb_emoticons->setVisible(PsiOptions::instance()->getOption("options.ui.emoticons.use-emoticons").toBool());
    }

    setWindowOpacity(double(qMax(MINIMUM_OPACITY, PsiOptions::instance()->getOption("options.ui.chat.opacity").toInt()))
                     / 100);

    // update the widget icon
    setWindowIcon(IconsetFactory::icon("psi/start-chat").icon());

    ui_.lv_users->setLooks();
    setMucSelfAvatar();
    updateIdentityVisibility();
}

void GCMainDlg::updateIdentityVisibility()
{
    const auto *options = PsiOptions::instance();
    const bool compact  = options->getOption("options.ui.chat.use-small-chats").toBool();
    ui_.lb_ident->setVisible(!compact && account()->psi()->contactList()->enabledAccounts().count() > 1);
    ui_.lb_count->setVisible(!compact && options->getOption("options.ui.message.show-character-count").toBool());
    updateCounter();
}

void GCMainDlg::setToolbuttons()
{
    ui_.toolbar->clear();
    PsiOptions *options      = PsiOptions::instance();
    QStringList actionsNames = options->getOption("options.ui.contactlist.toolbars.m1.actions").toStringList();
    for (const QString &actionName : std::as_const(actionsNames)) {
#ifdef PSI_PLUGINS
        if (actionName.endsWith("-plugin")) {
            QString name = actionName.mid(0, actionName.length() - 7);
            if (!name.isEmpty())
                PluginManager::instance()->addGCToolBarButton(this, ui_.toolbar, account(), jid().full(), name);
            continue;
        }
#endif

        // Hack. separator action can be added only once.
        if (actionName == "separator") {
            ui_.toolbar->addSeparator();
            continue;
        }

        auto action = d->actions->action(actionName);
        if (action) {
            action->addTo(ui_.toolbar);
            if (actionName == "gchat_icon" || actionName == "gchat_templates" || actionName == "gchat_encryption") {
                auto *button = static_cast<QToolButton *>(ui_.toolbar->widgetForAction(action));
                if (actionName == "gchat_encryption")
                    button->setMenu(encryptionMenu_);
                button->setPopupMode(QToolButton::InstantPopup);
            }
        }
    }
    ChatToolbarIcons::apply(ui_.toolbar, options->getOption(ChatToolbarIcons::OptionKey).toInt(),
                            PsiIconset::instance()->system().iconSize());
}

void GCMainDlg::optionsUpdate()
{

    setLooks();
    setToolbuttons();
    setShortcuts();
    d->typeahead->optionsUpdate();
    // update status icons
    d->usersModel->updateAll();
}

void GCMainDlg::lv_action(const QString &nick, const Status &s, int x)
{
    if (d->initialRosterReady_ && (x == 0 || x == 1))
        account()->client()->capsManager()->requestCaps(jidForNick(nick));
    if (x == 0) {
        account()->invokeGCMessage(jid().withResource(nick));
    } else if (x == 1) {
        account()->invokeGCChat(jid().withResource(nick));
    } else if (x == 2) {
        UserListItem u;
        u.setJid(jid().withResource(nick));
        u.setName(nick);

        // make a resource so the contact appears online
        UserResource ur;
        ur.setName(nick);
        ur.setStatus(s);
        u.userResourceList().append(ur);

        StatusShowDlg *w = new StatusShowDlg(u);
        w->show();
    } else if (x == 3) {
        account()->invokeGCInfo(jid().withResource(nick));
    } else if (x == 4) {
        account()->sendFiles(jid().withResource(nick));
    } else if (x == 5) {
        account()->actionVoice(jid().withResource(nick));
    } else if (x == 6) {
        account()->actionExecuteCommandSpecific(jid().withResource(nick));
    } else if (x == 10) {
        d->mucManager->kick(nick);
    } else if (x == 11) {
        auto contact = d->usersModel->findEntry(nick);
        d->mucManager->ban(contact->status.mucItem().jid());
    } else if (x > 11 && x < 19) {
        MUCReasonsEditor editor(this);
        QString          reason;
        if (editor.exec())
            reason = editor.reason();
        else
            return;
        auto contact = d->usersModel->findEntry(nick);
        if (!contact)
            return;
        switch (x) {
        case 12:
            if (contact->status.mucItem().role() != MUCItem::Visitor)
                d->mucManager->setRole(nick, MUCItem::Visitor, reason);
            break;
        case 13:
            if (contact->status.mucItem().role() != MUCItem::Participant)
                d->mucManager->setRole(nick, MUCItem::Participant, reason);
            break;
        case 14:
            if (contact->status.mucItem().role() != MUCItem::Moderator)
                d->mucManager->setRole(nick, MUCItem::Moderator, reason);
            break;
        case 15:
            if (contact->status.mucItem().affiliation() != MUCItem::NoAffiliation)
                d->mucManager->setAffiliation(contact->status.mucItem().jid(), MUCItem::NoAffiliation, reason);
            break;
        case 16:
            if (contact->status.mucItem().affiliation() != MUCItem::Member)
                d->mucManager->setAffiliation(contact->status.mucItem().jid(), MUCItem::Member, reason);
            break;
        case 17:
            if (contact->status.mucItem().affiliation() != MUCItem::Admin)
                d->mucManager->setAffiliation(contact->status.mucItem().jid(), MUCItem::Admin, reason);
            break;
        case 18:
            if (contact->status.mucItem().affiliation() != MUCItem::Owner)
                d->mucManager->setAffiliation(contact->status.mucItem().jid(), MUCItem::Owner, reason);
            break;
        }
    } else if (x >= 100 && x < 300) {
        // Kick || Ban with reason
        QString     reason;
        QStringList reasons = PsiOptions::instance()->getOption("options.muc.reasons").toStringList();
        if (x == 100 || x == 200) {
            // Show custom reason dialog
            MUCReasonsEditor *editor = new MUCReasonsEditor(this);
            if (editor->exec())
                reason = editor->reason();
            delete editor;
        } else {
            int idx = (x < 200) ? x - 101 : x - 201;
            if (idx < reasons.count())
                reason = reasons[idx];
        }
        if (!reason.isEmpty()) {
            if (x < 200)
                d->mucManager->kick(nick, reason);
            else {
                auto contact = d->usersModel->findEntry(nick);
                if (!contact)
                    return;
                d->mucManager->ban(contact->status.mucItem().jid(), reason);
            }
        }
    }
}

void GCMainDlg::contextMenuEvent(QContextMenuEvent *) { d->pm_settings->exec(QCursor::pos()); }

void GCMainDlg::shareFiles(const QMimeData *data)
{
    FileShareDlg::EncryptionOptions security;
    auto *controller = account()->encryptionController();
    const QString initialMethod = controller->explicitlySelectedMethod(jid());
    using Method = XMPP::EncryptionMethod;
    const auto methods = controller->methods(Method::XmppStanza | Method::Groupchat);
    for (const auto &info : methods)
        security.available = security.available || roomEncryptionError(info.id).isEmpty();
    security.selected = !initialMethod.isEmpty();
    security.legacyFileExtension = controller->roomBodyOnly(jid(), initialMethod);
    security.omemoRoom = initialMethod == QStringLiteral("omemo");
    if (security.selected && !roomEncryptionError(initialMethod).isEmpty()) {
        appendSysMsg(tr("Cannot share files: the selected room encryption method is unavailable."), true);
        return;
    }
    const auto finished = [this, initialMethod](const QList<Message> &messages, bool encryptedFile) {
        if (encryptedFile) {
            auto *controller = account()->encryptionController();
            QString method = controller->explicitlySelectedMethod(jid());
            if (!initialMethod.isEmpty() && initialMethod != method) {
                appendSysMsg(tr("Encryption changed while uploading the file. Its key was not sent."), true);
                return;
            }
            if (method.isEmpty()) {
                QPointer<GCMainDlg> guard(this);
                QMenu choices;
                const auto methods = controller->methods(Method::XmppStanza | Method::Groupchat);
                for (const auto &info : methods) {
                    if (roomEncryptionError(info.id).isEmpty())
                        choices.addAction(info.icon, info.name)->setData(info.id);
                }
                const auto actions = choices.actions();
                if (actions.size() == 1)
                    method = actions.constFirst()->data().toString();
                else if (!actions.isEmpty()) {
                    choices.setTitle(tr("Select encryption method"));
                    if (auto *choice = choices.exec(QCursor::pos()))
                        method = choice->data().toString();
                    if (!guard)
                        return;
                }
            }
            if (method.isEmpty() || !roomEncryptionError(method).isEmpty()
                || !controller->setSelectedMethod(jid(), method)
                || controller->explicitlySelectedMethod(jid()) != method) {
                appendSysMsg(tr("Encrypted file was uploaded, but the room is not ready for secure delivery."
                                " Its key was not sent."), true);
                return;
            }
        }
        for (auto message : messages) {
            message.setTo(jid());
            message.setType(Message::Type::Groupchat);
            ui_.mle->applyReply(message);
            sendMessage(message);
            ui_.mle->clearReply();
        }
    };
    FileShareDlg::shareFiles(account(), jid().withResource(d->self), {}, data, finished, this, security, ui_.mle);
}

void GCMainDlg::cancelPendingEncryptedMessages()
{
    const auto pending = std::exchange(pendingEncryptedMessages_, {});
    QList<QPointer<XMPP::EncryptionJob>> guarded;
    for (auto *job : pending)
        guarded.append(QPointer<XMPP::EncryptionJob>(job));
    for (const auto &job : std::as_const(guarded)) {
        if (job && !job->isFinished()) {
            // Queue deletion before completion can retire the encryption session.
            job->deleteLater();
            job->fail(XMPP::EncryptionJob::Error::Cancelled, tr("Room membership or encryption policy changed"));
        }
    }
}

void GCMainDlg::closeRoomEncryptionSession()
{
    delete roomEncryptionScope_.data();
    roomEncryptionScope_.clear();
    pendingEchoTimers_.clear();
    uncoveredRoomRecipients_.clear();
    activeRoomMethod_.clear();
    disconnect(roomMembershipInvalidated_);
    disconnect(roomMethodUnregistered_);
    if (roomEncryptionSession_)
        roomEncryptionSession_->close();
    roomEncryptionSession_.clear();
    cancelPendingEncryptedMessages();
}

QString GCMainDlg::roomEncryptionError(const QString &methodId) const
{
    if (d->state != Private::Connected)
        return tr("The room is not connected");
    return account()->encryptionController()->groupchatAvailabilityError(jid(), methodId, roomInfoKnown_,
                                                                          roomMembersOnly_, roomNonAnonymous_);
}

void GCMainDlg::updateEncryptionAction()
{
    if (!encryptionAction_)
        return;
    auto *controller = account()->encryptionController();
    const QString method = controller->explicitlySelectedMethod(jid());
    const bool selected = !method.isEmpty();
    if (d->topicDlg)
        d->topicDlg->setEncryptionSelected(selected);
    const auto error = selected ? roomEncryptionError(method) : QString();
    const bool enabled = selected && error.isEmpty();
    if (!enabled || activeRoomMethod_ != method)
        closeRoomEncryptionSession();
    if (enabled && !roomEncryptionScope_) {
        roomEncryptionScope_ = new QObject(this);
        activeRoomMethod_ = method;
    }
    using Method = XMPP::EncryptionMethod;
    const bool needsMembers = enabled && controller->groupchatRequirements(method).testFlag(Method::MemberJids);
    d->mucManager->setMemberDiscoveryEnabled(needsMembers);

    const auto methods = controller->methods(Method::XmppStanza | Method::Groupchat);
    const bool available = !methods.isEmpty() || selected;
    encryptionAction_->setVisible(available);
    encryptionAction_->setEnabled(available);
    encryptionAction_->setChecked(selected);
    const auto icon = IconsetFactory::icon(selected ? "psi/cryptoYes" : "psi/cryptoNo").icon();
    encryptionAction_->setIcon(icon);
    const auto info = controller->methodInfo(method);
    const QString name = info.name.isEmpty() ? method : info.name;
    encryptionAction_->setToolTip(!selected ? tr("Encryption is disabled")
                                  : error.isEmpty() ? tr("Encryption: %1").arg(name)
                                                    : tr("Encryption: %1 (%2)").arg(name, error));
    encryptionMenu_->setIcon(icon);
    encryptionMenu_->menuAction()->setEnabled(available);
    encryptionMenu_->menuAction()->setVisible(available);
}

void GCMainDlg::buildEncryptionMenu()
{
    delete encryptionMenu_->findChild<QMenu *>(QStringLiteral("encryptionExtraMenu"), Qt::FindDirectChildrenOnly);
    encryptionMenu_->clear();
    auto *controller = account()->encryptionController();
    using Method = XMPP::EncryptionMethod;
    auto *extra = controller->populateMethodMenu(encryptionMenu_, jid(), Method::XmppStanza | Method::Groupchat,
                                   [this](const QString &id) { return roomEncryptionError(id); },
                                   [this, controller](const QString &id) {
        if (id.isEmpty() || roomEncryptionError(id).isEmpty())
            controller->setSelectedMethod(jid(), id);
        updateEncryptionAction();
    });
    if (extra)
        extra->menuAction()->setVisible(!extra->isEmpty());
}

void GCMainDlg::sendMessage(Message &message)
{
    auto *controller = account()->encryptionController();
    const QString methodId = controller->explicitlySelectedMethod(jid());
    if (methodId.isEmpty()) {
        account()->dj_sendMessage(message);
        return;
    }
    prepareEncryptedGroupchat(message, methodId, true);
}

void GCMainDlg::prepareEncryptedGroupchat(const Message &message, const QString &methodId, bool allowTrustPrompt)
{
    auto *controller = account()->encryptionController();
    const auto error = roomEncryptionError(methodId);
    if (!error.isEmpty() || controller->explicitlySelectedMethod(jid()) != methodId || !roomEncryptionScope_) {
        appendSysMsg(tr("Encrypted message was NOT sent: %1").arg(error.isEmpty()
                         ? tr("The room encryption selection changed") : error), true);
        return;
    }
    using Method = XMPP::EncryptionMethod;
    if (!controller->groupchatRequirements(methodId).testFlag(Method::MemberJids)) {
        sendEncryptedGroupchat(message, methodId, { jid() }, allowTrustPrompt);
        return;
    }
    const QPointer<QObject> scope = roomEncryptionScope_;
    QElapsedTimer membership;
    membership.start();
    d->mucManager->requestMemberJids(this, [this, scope, message, methodId, allowTrustPrompt, membership](
                                              bool ok, const QList<Jid> &members, const QString &error) {
        if (!scope || !ok || members.isEmpty()) {
            appendSysMsg(tr("Encrypted message was NOT sent: %1").arg(!scope
                             ? tr("The room encryption selection changed")
                             : ok ? tr("The room has no known member JIDs") : error), true);
            return;
        }
        qCDebug(roomSendTiming) << "membershipMs" << membership.elapsed() << "members" << members.size();
        sendEncryptedGroupchat(message, methodId, members, allowTrustPrompt);
    });
}

void GCMainDlg::sendEncryptedGroupchat(const Message &message, const QString &methodId, const QList<Jid> &members,
                                       bool allowTrustPrompt)
{
    auto *controller = account()->encryptionController();
    if (!roomEncryptionScope_ || !roomEncryptionError(methodId).isEmpty()
        || controller->explicitlySelectedMethod(jid()) != methodId) {
        appendSysMsg(tr("Encrypted message was NOT sent: the room encryption policy changed"), true);
        return;
    }

    auto *client = account()->client();
    if (!client->hasStream()) {
        appendSysMsg(tr("Encrypted message was NOT sent: no active XMPP stream"), true);
        return;
    }
    using Method = XMPP::EncryptionMethod;
    if (!roomEncryptionSession_ || roomEncryptionSession_->isClosing()) {
        disconnect(roomMembershipInvalidated_);
        disconnect(roomMethodUnregistered_);
        auto *registry = client->encryptionManager();
        XMPP::EncryptionContext sessionContext;
        // Bind the session to the room; the current member list is supplied per operation.
        sessionContext.recipients = { jid() };
        roomEncryptionSession_ = registry->startSession(methodId, Method::XmppStanza | Method::Groupchat,
                                                         sessionContext);
        if (roomEncryptionSession_) {
            if (controller->groupchatRequirements(methodId).testFlag(Method::MemberJids))
                roomMembershipInvalidated_ = connect(d->mucManager, &MUCManager::memberSnapshotInvalidated, this,
                                                      &GCMainDlg::cancelPendingEncryptedMessages);
            roomMethodUnregistered_ = connect(registry, &XMPP::EncryptionManager::methodUnregistered, this,
                                              [this](const QString &id) {
                if (roomEncryptionSession_ && roomEncryptionSession_->methodId() == id)
                    closeRoomEncryptionSession();
            });
        }
    }
    if (!roomEncryptionSession_) {
        appendSysMsg(tr("Encrypted message was NOT sent: the room encryption session is unavailable"), true);
        return;
    }
    XMPP::EncryptionContext context;
    context.recipients = members;
    controller->configureGroupchat(jid(), methodId, context);
    if (MessageFileShares::requiresEncryption(message)) {
        if (!message.fileSharings().isEmpty() && !AesGcmUrl::parse(QUrl(message.body().trimmed())))
            context.requireFullContent = true;
        else
            context.setBodyOnlyFallback();
    }
    // Keep the full affiliation list. The method may tolerate a confirmed
    // empty device list only for members currently absent from the room.
    if (roomNonAnonymous_ && controller->groupchatRequirements(methodId).testFlag(Method::MemberJids)) {
        QSet<QString> present;
        bool complete = true;
        for (const auto &nick : d->usersModel->nickList()) {
            const auto *contact = d->usersModel->findEntry(nick);
            if (!contact || !contact->status.mucItem().jid().isValid()) {
                complete = false;
                break;
            }
            present.insert(contact->status.mucItem().jid().bare());
        }
        if (complete) {
            QStringList absent;
            for (const auto &member : members) {
                if (!present.contains(member.bare()))
                    absent.append(member.bare());
            }
            context.options.insert(QStringLiteral("offlineRecipients"), absent);
        }
    }
    Message sent = message;
    const bool addedOob = !controller->roomBodyOnly(jid(), methodId)
        && MessageFileShares::addMediaLinkOob(sent);
    if (addedOob)
        context.setBodyOnlyFallback();
    if (sent.id().isEmpty())
        sent.setId(client->genUniqueId());
    const QPointer<QObject> scope = roomEncryptionScope_;
    QElapsedTimer encryption;
    encryption.start();
    const auto stanza = sent.toStanza(&client->stream());
    if (addedOob)
        sent.urlsClear(); // The original message shares its data with sent.
    auto *job = client->sendEncrypted(stanza.element(), roomEncryptionSession_.data(), context);
    const auto finished = [this, scope, job, message, methodId, members, allowTrustPrompt, encryption, id = sent.id()] {
        if (scope && job->success() && roomSendTiming().isDebugEnabled()) {
            qCDebug(roomSendTiming) << "encryptAndSendMs" << encryption.elapsed();
            if (pendingEchoTimers_.size() >= 64)
                pendingEchoTimers_.clear();
            pendingEchoTimers_[id].start();
        }
        pendingEncryptedMessages_.remove(job);
        if (job->success()) {
            auto uncovered = job->metadata().details.value(QStringLiteral("uncoveredRecipients")).toStringList();
            if (scope && methodId == QStringLiteral("omemo") && !message.fileSharings().isEmpty()) {
                // Iris reports every omitted member on a successful OMEMO group send.
                // Freeze this operation's audience, never a subsequent roster snapshot.
                QStringList readers;
                for (const auto &member : members) {
                    const auto bare = member.bare();
                    if (bare != account()->jid().bare() && !uncovered.contains(bare))
                        readers.append(bare);
                }
                account()->psi()->fileSharingManager()->authorizeRoomFiles(account(), message, readers);
            }
            uncovered.removeDuplicates();
            uncovered.sort();
            if (scope && uncovered != uncoveredRoomRecipients_) {
                uncoveredRoomRecipients_ = uncovered;
                if (!uncovered.isEmpty())
                    appendSysMsg(tr("Encrypted messages cannot be read by the following absent members "
                                    "because they have no published encryption devices: %1")
                                     .arg(uncovered.join(QStringLiteral(", ")).toHtmlEscaped()), true);
            }
            return; // The MUC service's own echo delivers the outgoing message.
        }
        const auto errorText = job->errorString();
        if (scope && allowTrustPrompt && job->error() == XMPP::EncryptionJob::Error::UntrustedIdentity) {
            account()->encryptionController()->requestGroupchatTrustDecision(jid(), methodId, members, this, scope.data(),
                [this, scope, message, methodId, errorText](bool approved) {
                    if (!scope)
                        return;
                    if (approved)
                        prepareEncryptedGroupchat(message, methodId, false);
                    else
                        appendSysMsg(tr("Encrypted message was NOT sent: %1").arg(errorText), true);
                });
            return;
        }
        appendSysMsg(tr("Encrypted message was NOT sent: %1").arg(errorText), true);
    };
    if (job->isFinished()) {
        finished();
        job->deleteLater();
    } else {
        pendingEncryptedMessages_.insert(job);
        connect(job, &QObject::destroyed, this, [this, job]() { pendingEncryptedMessages_.remove(job); });
        connect(job, &XMPP::EncryptionJob::finished, this, finished);
        connect(job, &XMPP::EncryptionJob::finished, job, &QObject::deleteLater);
    }
}

void GCMainDlg::buildMenu()
{
    // Dialog menu
    d->pm_settings->clear();

    updateEncryptionAction();
    d->pm_settings->addMenu(encryptionMenu_);
    d->pm_settings->addSeparator();
    d->pm_settings->addAction(d->actions->action(PsiActionList::RoomProfileAction));
    d->pm_settings->addAction(d->actions->action("gchat_clear"));
    d->pm_settings->addAction(configureRoomAction());
    // #ifdef WHITEBOARDING
    //     d->act_whiteboard->addTo( d->pm_settings );
    // #endif
    d->pm_settings->addSeparator();

    d->pm_settings->addAction(d->act_nick);
    d->pm_settings->addAction(d->act_bookmark);
    d->pm_settings->addAction(d->act_invite);
    d->pm_settings->addAction(setTopicAction());
    if (PsiOptions::instance()->getOption("options.ui.tabs.multi-rows").toBool() && d->tabmode) {
        d->pm_settings->addSeparator();
        d->pm_settings->addAction(d->actions->action("gchat_pin_tab"));
    }

#ifdef PSI_PLUGINS
    if (!PsiOptions::instance()->getOption("options.ui.contactlist.toolbars.m1.visible").toBool()) {
        d->pm_settings->addSeparator();
        PluginManager::instance()->addGCToolBarButton(this, d->pm_settings, account(), jid().full());
    }
#endif
}

void GCMainDlg::updateCounter()
{
    if (!ui_.lb_count->isHidden())
        ui_.lb_count->setNum(int(d->mle()->messageText().length()));
}

void GCMainDlg::chatEditCreated()
{
    d->mCmdSite.setInput(ui_.mle->chatEdit());
    d->mCmdSite.setPrompt(ui_.mini_prompt);
    d->tabCompletion.setTextEdit(d->mle());

    d->mle()->enableChatActions();

    ui_.mle->chatEdit()->installEventFilter(d);
    connect(d->mle(), &ChatEdit::textChanged, this, &GCMainDlg::updateCounter);
    connect(d->mle(), &ChatEdit::sendRequested, this, &GCMainDlg::mle_returnPressed);
    connect(d->mle(), &ChatEdit::templatesRequested, this, &GCMainDlg::sendButtonMenu);
    connect(ui_.mle->chatEdit(), &ChatEdit::fileSharingRequested, this, [this](const QMimeData *data) {
        shareFiles(data);
    });
}

TabbableWidget::State GCMainDlg::state() const
{
    return d->hPending ? TabbableWidget::State::Highlighted : TabbableWidget::State::None;
}

int GCMainDlg::unreadMessageCount() const { return d->pending; }

int GCMainDlg::unreadIncomingCount() const
{
    // The tab counter clears on activation, even if the unread tail is still off screen.
    return nativeTimeline_ ? qMax(d->pending, nativeTimeline_->unreadIncomingCount()) : d->pending;
}

bool GCMainDlg::hasUnreadIncoming() const
{
    return unreadIncomingCount() > 0 || (nativeTimeline_ && nativeTimeline_->hasUnreadTail());
}

void GCMainDlg::setStatusTabIcon(int status) { setTabIcon(PsiIconset::instance()->statusPtr(jid(), status)->icon()); }

void GCMainDlg::resizeEvent(QResizeEvent *e)
{
    TabbableWidget::resizeEvent(e);

    if (!isVisible())
        return;

    QList<int> sizes       = ui_.hsplitter->sizes();
    bool       leftRoster  = PsiOptions::instance()->getOption("options.ui.muc.roster-at-left").toBool();
    int        logWidth    = !leftRoster ? sizes.first() : sizes.last();
    int        rosterWidth = leftRoster ? sizes.first() : sizes.last();
    int        dw          = rosterWidth - d->rosterSize;
    sizes.clear();
    sizes.append(logWidth + dw);
    if (leftRoster) {
        sizes.prepend(d->rosterSize);
    } else {
        sizes.append(d->rosterSize);
    }

    ui_.hsplitter->setSizes(sizes);
    QTimer::singleShot(0, this, SLOT(horizSplitterMoved()));
}

QStringList GCMainDlg::mucRosterContent() const { return d->usersModel->nickList(); }

void GCMainDlg::sendButtonMenu()
{
    SendButtonTemplatesMenu *menu = getTemplateMenu();
    if (menu) {
        menu->setParams(true);
        menu->exec(QCursor::pos());
        menu->setParams(false);
        d->mle()->setFocus();
    }
}

void GCMainDlg::editTemplates()
{
    if (TabbableWidget::isActiveTab()) {
        showTemplateEditor();
    }
}

void GCMainDlg::doPasteAndSend()
{
    if (TabbableWidget::isActiveTab()) {
        d->mle()->paste();
        mle_returnPressed();
        d->act_pastesend->setEnabled(false);
        QTimer::singleShot(2000, this, SLOT(psButtonEnabled()));
    }
}

void GCMainDlg::psButtonEnabled() { d->act_pastesend->setEnabled(true); }

void GCMainDlg::sendTemp(const QString &templText)
{
    if (TabbableWidget::isActiveTab()) {
        if (!templText.isEmpty()) {
            d->mle()->textCursor().insertText(templText);
            if (!PsiOptions::instance()->getOption("options.ui.chat.only-paste-template").toBool())
                mle_returnPressed();
        }
    }
}

#include "groupchatdlg.moc"
