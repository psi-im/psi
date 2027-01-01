/*
 * psiaccount.cpp - handles a Psi account
 * Copyright (C) 2001-2005  Justin Karneges
 * Copyright (C) 2020  Boris Pek <tehnick-8@yandex.ru>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * You can also redistribute and/or modify this program under the
 * terms of the Psi License, specified in the accompanied COPYING
 * file, as published by the Psi Project; either dated January 1st,
 * 2005, or (at your option) any later version.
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

#include "psichatdlg.h"
#include "ChatToolbarIcons.h"
#include "widgets/MamHistoryLog.h"

#include "accountlabel.h"
#include "actionlist.h"
#include "activecontactsmenu.h"
#include "avatars.h"
#include "avcall/avcall.h"
#include "avcall/mediadevicewatcher.h"
#include "chatmediaviewersource.h"
#include "coloropt.h"
#include "contactsettings.h"
#include "eventdb.h"
#include "fancylabel.h"
#include "filesharingmanager.h"
#include "historysync.h"
#include "iconaction.h"
#include "iconlabel.h"
#include "iconselect.h"
#include "iconwidget.h"
#include "iris/xmpp_caps.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_encryption.h"
#include "iris/xmpp_forwarding.h"
#include "iris/xmpp_mammanager.h"
#include "iris/xmpp_tasks.h"
#include "iris/xmpp_xmlcommon.h"
#include "jidutil.h"
#include "lastactivitytask.h"
#include "messageview.h"
#include "msgmle.h"
#include "nativechathistory.h"
#include "nativechattheme.h"
#include "pgputil.h"
#include "psiaccount.h"
#include "psidisplayedsync.h"
#include "psiencryptioncontroller.h"
#include "widgets/MamArchivePeerPolicy.h"
#include "widgets/MamChatWidget.h"
#include "widgets/MamHistorySourcePolicy.h"
#include "widgets/OverlayScrollBarManager.h"
#ifdef IRIS_ENABLE_OMEMO
#include "iris/xmpp_omemo.h"
#include "omemodevicedecision.h"
#include "widgets/KeyTreeWidget.h"
#endif
#include "psiactionlist.h"
#include "psicon.h"
#include "psicontact.h"
#include "psicontactlist.h"
#include "psiiconset.h"
#include "psioptions.h"
#include "psitooltip.h"
#include "shortcutmanager.h"
#include "tabdlg.h"
#include "textutil.h"
#include "userlist.h"
#include "widgets/pixmapratiolabel.h"
#include "filesharedlg.h"
#ifdef PSI_PLUGINS
#include "pluginmanager.h"
#endif

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QColor>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollBar>
#include <QScopedValueRollback>
#include <QSplitter>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

#define MCMDCHAT "https://psi-im.org/ids/mcmd#chatmain"

PsiIcon *PsiChatDlg::throbber_icon = nullptr;

class PsiChatDlg::ChatDlgMCmdProvider : public QObject, public MCmdProviderIface {
    Q_OBJECT
public:
    ChatDlgMCmdProvider(PsiChatDlg *dlg) : QObject(dlg), dlg_(dlg) { };

    virtual bool mCmdTryStateTransit(MCmdStateIface *oldstate, QStringList command, MCmdStateIface *&newstate,
                                     QStringList &preset)
    {
        Q_UNUSED(preset);
        if (oldstate->getName() == MCMDCHAT) {
            QString cmd;
            if (command.count() > 0)
                cmd = command[0].toLower();
            if (cmd == "version") {
                JT_ClientVersion *version = new JT_ClientVersion(dlg_->account()->client()->rootTask());
                connect(version, SIGNAL(finished()), SLOT(version_finished()));

                // qDebug() << "querying: " << dlg_->jid().full();
                version->get(dlg_->jid());
                version->go();
                newstate = nullptr;
            } else if (cmd == "idle") {
                LastActivityTask *idle = new LastActivityTask(dlg_->jid(), dlg_->account()->client()->rootTask());
                connect(idle, SIGNAL(finished()), SLOT(lastactivity_finished()));
                idle->go();
                newstate = nullptr;
            } else if (cmd == "clear") {
                dlg_->doClear();
                newstate = nullptr;
            } else if (cmd == "vcard") {
                dlg_->doInfo();
                newstate = nullptr;
            } else if (cmd == "auth") {
                if (command.count() == 2) {
                    if (command[1].toLower() == "request") {
                        dlg_->account()->actionAuthRequest(dlg_->jid());
                    }
                }
                newstate = nullptr;
            } else if (cmd == "compact") {
                if (command.count() == 2) {
                    QString sub = command[1].toLower();
                    if ("on" == sub) {
                        dlg_->smallChat_ = true;
                    } else if ("off" == sub) {
                        dlg_->smallChat_ = false;
                    } else {
                        dlg_->appendSysMsg("usage: compact {on,off}");
                    }
                } else {
                    dlg_->smallChat_ = !dlg_->smallChat_;
                }
                dlg_->setLooks();
                newstate = nullptr;
            } else if (!cmd.isEmpty()) {
                return false;
            }
            return true;
        } else {
            return false;
        }
    };

    virtual QStringList mCmdTryCompleteCommand(MCmdStateIface *state, QString query, QStringList partcommand, int item)
    {
        Q_UNUSED(partcommand);
        QStringList all;
        if (state->getName() == MCMDCHAT) {
            if (item == 0) {
                all << "version" << "idle" << "clear" << "vcard" << "auth" << "compact";
            }
        }
        QStringList res;
        for (const QString &cmd : std::as_const(all)) {
            if (cmd.startsWith(query)) {
                res << cmd;
            }
        }
        return res;
    };

    virtual void mCmdSiteDestroyed() { };
    virtual ~ChatDlgMCmdProvider() { };

public slots:
    void version_finished()
    {
        JT_ClientVersion *version = qobject_cast<JT_ClientVersion *>(sender());
        if (!version) {
            dlg_->appendSysMsg("No version information available.");
            return;
        }
        dlg_->appendSysMsg(TextUtil::escape(
            QString("Version response: N: %2 V: %3 OS: %4").arg(version->name(), version->version(), version->os())));
    };

    void lastactivity_finished()
    {
        LastActivityTask *idle = static_cast<LastActivityTask *>(sender());

        if (!idle->success()) {
            dlg_->appendSysMsg("Could not determine time of last activity.");
            return;
        }

        if (idle->status().isEmpty()) {
            dlg_->appendSysMsg(QString("Last activity at %1").arg(idle->time().toString()));
        } else {
            dlg_->appendSysMsg(
                QString("Last activity at %1 (%2)").arg(idle->time().toString(), TextUtil::escape(idle->status())));
        }
    }

private:
    PsiChatDlg *dlg_;
};

PsiChatDlg::PsiChatDlg(const Jid &jid, PsiAccount *pa, TabManager *tabManager) :
    ChatDlg(jid, pa, tabManager), actions_(new ActionList("", 0, false)), mCmdManager_(&mCmdSite_),
    tabCompletion(&mCmdManager_)
{
    encryptionMenu_ = new QMenu(tr("Encryption"), this);
    connect(encryptionMenu_, &QMenu::aboutToShow, this, &PsiChatDlg::buildEncryptionMenu);
    connect(account()->psi(), SIGNAL(accountCountChanged()), this, SLOT(updateIdentityVisibility()));
    connect(account(), SIGNAL(addedContact(PsiContact *)), SLOT(updateContactAdding(PsiContact *)));
    connect(account(), SIGNAL(removedContact(PsiContact *)), SLOT(updateContactAdding(PsiContact *)));
    connect(account(), SIGNAL(updateContact(const Jid &)), SLOT(updateContactAdding(const Jid &)));
    mCmdManager_.registerProvider(new ChatDlgMCmdProvider(this));
    SendButtonTemplatesMenu *menu = getTemplateMenu();
    if (menu) {
        connect(menu, SIGNAL(doPasteAndSend()), this, SLOT(doPasteAndSend()));
        connect(menu, SIGNAL(doEditTemplates()), this, SLOT(editTemplates()));
        connect(menu, SIGNAL(doTemplateText(const QString &)), this, SLOT(sendTemp(const QString &)));
    }

    if (auto *controller = account()->encryptionController()) {
        selectedEncryptionMethod_ = controller->selectedMethod(jid);
        rebuildEncryptionSession();
    }
}

bool PsiChatDlg::displayNativeMessage(const MessageView &mv, const MessageEvent::Ptr &delivery)
{
    if (!nativeTimeline_)
        return false;
    appendLiveHistoryMessage(nativeTimeline_, mv, delivery);
    if (mv.type() == MessageView::Message)
        QTimer::singleShot(0, this, [this] { updateDisplayedState(); });
    return true;
}

bool PsiChatDlg::scrollNativeHistory(bool down)
{
    if (!nativeTimeline_)
        return false;
    auto *bar = nativeTimeline_->verticalScrollBar();
    bar->setValue(bar->value() + (down ? 1 : -1) * bar->pageStep());
    return true;
}

void PsiChatDlg::clearNativeHistory()
{
    if (mamTask_) {
        mamTask_->safeDelete();
        mamTask_.clear();
    }
    if (nativeTimeline_)
        nativeTimeline_->clearMessages();
    ++localHistoryGeneration_; // Invalidate any late queued EDB page.
    localHistoryLoading_ = false;
    displayedCursorRestored_ = false;
    displayedCursorPending_ = false;
    resetLocalHistorySource();
    mamBeforeId_.clear();
    mamRefreshTail_        = false;
    localBeforeId_         = 0;
    localExhausted_        = true;
    mamExhausted_          = true; // Clearing the view must not immediately reload saved rows.
    mamResumeAfterConnect_ = false;
}

void PsiChatDlg::loadOlderMamMessages()
{
    if (!nativeTimeline_ || mamTask_ || localHistoryLoading_
        || !PsiMam::mayFetchArchive(mamBeforeId_.isEmpty(), localHistoryPreloadPending(), localHistoryPopulated()))
        return;

    nativeTimeline_->setHistoryLoading(true);
    const bool atEndBeforeLocal = nativeTimeline_->isAtEnd();
    const bool occupantPrivate  = isRoomOccupantChat();
    localHistoryLoading_ = true;
    const quint64 generation = localHistoryGeneration_;
    const QString localPeer = occupantPrivate ? jid().full() : jid().bare();
    prependLocalChatHistoryAsync(
        nativeTimeline_, account(), localPeer, false, account()->nick(), localBeforeId_, localExhausted_,
        [this, generation, localPeer, occupantPrivate, atEndBeforeLocal](qint64 before, bool exhausted, bool success) {
            if (generation != localHistoryGeneration_)
                return;
            localHistoryLoading_ = false;
            if (!success) {
                nativeTimeline_->setHistoryLoading(false);
                nativeTimeline_->stopHistoryFill();
                return; // A failed SQL read must not mark local history exhausted.
            }
            localBeforeId_ = before;
            localExhausted_ = exhausted;
            if (mamTask_)
                return; // A range request started while the local page was loading.
            const bool localOnly = occupantPrivate || account()->isServerless();
            if (localOnly)
                mamExhausted_ = true; // Occupant private messages keep their existing local-only history path.
            if (atEndBeforeLocal && mamBeforeId_.isEmpty())
                nativeTimeline_->scrollToEnd();
            if (localOnly || (mamExhausted_ && !(mamRefreshTail_ && account()->isConnected()))) {
                nativeTimeline_->setHistoryLoading(false);
                nativeTimeline_->setHistoryExhausted(localExhausted_);
                updateDisplayedState();
                return;
            }
            const bool    refreshTail     = mamRefreshTail_ && account()->isConnected();
            const QString requestedBefore = refreshTail ? QString() : mamBeforeId_;
            if (account()->isConnected())
                mamRefreshTail_ = false;
            if (requestedBefore.isEmpty())
                mamSeenBeforeIds_.clear();
            auto *task                = new HistorySync(account(), jid().bare(), false, requestedBefore, this,
                                                        nativeTimeline_->suggestedOlderHistoryPageSize());
            mamTask_                  = task;
            const QString peer        = jid().bare();
            const bool    initialPage = requestedBefore.isEmpty();
            connect(task, &HistorySync::finished, this, [this, task, peer, initialPage, requestedBefore] {
                if (mamTask_ != task)
                    return;
                mamTask_.clear();
                if (jid().bare() != peer || !task->success()) {
                    // If the authenticated stream drops before the completion signal,
                    // resume the same opaque cursor on the next successful login.
                    if (!account()->isConnected() && jid().bare() == peer)
                        mamResumeAfterConnect_ = true;
                    nativeTimeline_->stopHistoryFill();
                    if (!task->success())
                        qWarning().noquote() << "[mam-history] Query failed:" << task->statusString();
                    nativeTimeline_->setHistoryLoading(false);
                    task->deleteLater();
                    if (jid().bare() == peer) {
                        // Do not retry a failed page in a tight viewport-fill loop.
                        // Offline pagination resumes after login; local rows remain
                        // independently pageable even without a usable server cursor.
                        mamExhausted_ = true;
                        nativeTimeline_->setHistoryExhausted(localExhausted_);
                        if (initialPage && nativeTimeline_->messageCount() == 0 && !localHistoryPopulated())
                            preloadHistory(true);
                        updateDisplayedState();
                    }
                    return;
                }

                const auto    loaded   = nativeArchivePage(account(), task, XMPP::Jid(peer), false, account()->nick(),
                                                           [this](bool local) { return whoNick(local); });
                const auto   &page     = loaded.messages;
                const QString oldestId = loaded.uids.value(0);
                // The non-flipped MAM page is in chronological order, so its first
                // archive UID is the RSM 'before' cursor for the next older page.
                // Honor <fin complete='true'/> even when the last page has messages.
                const bool repeated
                    = !oldestId.isEmpty() && (oldestId == requestedBefore || mamSeenBeforeIds_.contains(oldestId));
                mamExhausted_ = task->isComplete() || oldestId.isEmpty() || repeated;
                if (repeated)
                    nativeTimeline_->stopHistoryFill();
                if (!oldestId.isEmpty()) {
                    mamSeenBeforeIds_.insert(oldestId);
                    mamBeforeId_ = oldestId;
                }
                if (initialPage && !account()->isConnected()) {
                    mamRefreshTail_        = true;
                    mamResumeAfterConnect_ = true;
                }
                const bool wasAtEnd = nativeTimeline_->isAtEnd();
                nativeTimeline_->prependArchivePage(page);
                nativeTimeline_->restoreArchiveSnapshot(task->archiveSnapshot().resultCount, task->archiveSnapshot().lastUid);
                nativeTimeline_->observeArchivePage(loaded.uids, task->resultCount(), task->firstResultIndex(), requestedBefore,
                                                    {}, true, task->isStable());
                if (initialPage && page.isEmpty() && mamExhausted_ && nativeTimeline_->messageCount() == 0)
                    preloadHistory(true); // Empty/textless server archive: show saved local history.
                if (initialPage && wasAtEnd)
                    nativeTimeline_->scrollToEnd();
                nativeTimeline_->setHistoryExhausted(mamExhausted_ && localExhausted_);
                nativeTimeline_->setHistoryLoading(false);
                nativeTimeline_->maybeContinueInitialHistoryFill();
                task->deleteLater();
                updateDisplayedState();
            });
            task->go();
        },
        [this](bool local) { return whoNick(local); },
        [this, generation, localPeer, occupantPrivate] {
            return generation == localHistoryGeneration_
                && localPeer == (occupantPrivate ? jid().full() : jid().bare());
        });
}

void PsiChatDlg::loadMamRange(const MamHistorySource::Request &request)
{
    if (!nativeTimeline_ || !account()->isConnected()) {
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
    const auto peer     = jid().withResource({});
    auto      *task     = new HistorySync(account(), query, peer.bare(), false, this);
    mamTask_            = task;
    nativeTimeline_->setHistoryLoading(true);
    connect(task, &HistorySync::finished, this, [this, task, request, peer] {
        if (mamTask_ != task)
            return;
        mamTask_.clear();
        const bool samePeer   = peer.compare(jid(), false);
        const bool positioned = request.kind != MamHistorySource::Request::Index || task->firstResultIndex() >= 0;
        if (task->success() && samePeer && positioned) {
            const auto page = nativeArchivePage(account(), task, peer, false, account()->nick(),
                                                [this](bool local) { return whoNick(local); });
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

PsiChatDlg::~PsiChatDlg()
{
    if (mamTask_) {
        mamTask_->safeDelete();
        mamTask_.clear();
    }
    // Shared contact sessions survive a closed chat. An unbound peer's
    // session belongs to this chat and must be released with the widget.
    if (chatOwnedEncryptionSession_)
        chatOwnedEncryptionSession_->close();
    SendButtonTemplatesMenu *menu = getTemplateMenu();
    if (menu) {
        disconnect(menu, SIGNAL(doPasteAndSend()), this, SLOT(doPasteAndSend()));
        disconnect(menu, SIGNAL(doEditTemplates()), this, SLOT(editTemplates()));
        disconnect(menu, SIGNAL(doTemplateText(const QString &)), this, SLOT(sendTemp(const QString &)));
    }
    delete actions_;
}

bool PsiChatDlg::isRoomOccupantChat() const { return account()->isRoomPrivatePeer(jid()); }

void PsiChatDlg::updateAvatar(const Jid &jid)
{
    ChatDlg::updateAvatar(jid);
    // Unlike the old per-window QPixmap memo, the central AvatarCache has
    // already invalidated its state. Only redraw the relevant sender.
    const bool peerChanged = roomOccupantChat_ ? jid.compare(this->jid()) : jid.compare(this->jid(), false);
    if (nativeTimeline_ && (peerChanged || jid.compare(account()->jid(), false)))
        nativeTimeline_->refreshAvatars();
}

void PsiChatDlg::setJid(const Jid &newJid)
{
    const Jid oldJid = jid();
    // A direct chat (including a MUC PM) retains its bare peer identity.
    // Changing the resource selects a different endpoint/occupant, but
    // must not reset the conversation's history or MAM cursor.
    if (oldJid.bare() != newJid.bare()) {
        qWarning() << "PsiChatDlg::setJid refused a different bare peer:" << oldJid.full() << newJid.full();
        return;
    }

    ChatDlg::setJid(newJid);
    if (oldJid == jid())
        return;

    if (encryptionMenu_) {
        if (auto *controller = account()->encryptionController())
            controller->invalidateExtraActions(encryptionMenu_);
    }

    // Detect MUC PMs on resource changes, never on individual messages.
    roomOccupantChat_ = isRoomOccupantChat();
    if (nativeTimeline_)
        nativeTimeline_->setLocalDeletionEnabled(!roomOccupantChat_
                                                 && (account()->edb()->features() & EDB::LocalDeletion));
    if (nativeTimeline_)
        nativeTimeline_->refreshAvatars();

    // An encryption session can be resource-specific even when the
    // conversation and archive belong to the same bare JID.
    rebuildEncryptionSession();
    updateEncryption();
}

XMPP::EncryptedSession *PsiChatDlg::encryptionSession() const { return encryptionSession_.data(); }

QString PsiChatDlg::encryptionMethodId() const { return selectedEncryptionMethod_; }

void PsiChatDlg::shareFiles(const QMimeData *data)
{
    auto *controller = account()->encryptionController();
    const QString initialMethod = selectedEncryptionMethod_;
    const QString peer = jid().bare();
    using Method = XMPP::EncryptionMethod;
    const auto canEncrypt = [this, controller](const QString &id) {
        return !id.isEmpty() && account()->client()->encryptionManager()->method(id)
            && controller->checkMessageSend(id, jid()).isEmpty();
    };
    FileShareDlg::EncryptionOptions security;
    security.standaloneEncryptedUrls = true;
    security.omemoJingle = initialMethod == QStringLiteral("omemo") && !isRoomOccupantChat();
    security.legacyFileExtension = controller->fileExtensionFallbackNeeded(jid(), initialMethod);
    security.selected = !initialMethod.isEmpty();
    for (const auto &info : controller->methods(Method::XmppStanza))
        security.available = security.available || canEncrypt(info.id);
    if (security.selected && !canEncrypt(initialMethod)) {
        appendSysMsg(tr("Cannot share files: the selected encryption method is unavailable."));
        return;
    }
    const auto finished = [this, initialMethod, peer](const QList<Message> &messages, bool encrypted) {
        if (jid().bare() != peer)
            return;
        auto *controller = account()->encryptionController();
        const auto canEncrypt = [this, controller](const QString &id) {
            return !id.isEmpty() && account()->client()->encryptionManager()->method(id)
                && controller->checkMessageSend(id, jid()).isEmpty();
        };
        QString method = selectedEncryptionMethod_;
        QPointer<PsiChatDlg> guard(this);
        if (encrypted) {
            if (!initialMethod.isEmpty() && initialMethod != method) {
                appendSysMsg(tr("Encryption changed while uploading the file. Its key was not sent."));
                return;
            }
            if (method.isEmpty()) {
                QMenu choices;
                for (const auto &info : controller->methods(XMPP::EncryptionMethod::XmppStanza)) {
                    if (canEncrypt(info.id))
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
                if (canEncrypt(method))
                    setEncryptionMethod(method, true);
                if (!guard)
                    return;
            }
            if (!canEncrypt(method) || selectedEncryptionMethod_ != method || !encryptionSession_) {
                appendSysMsg(tr("The encrypted file was uploaded, but secure delivery is unavailable. Its key was not sent."));
                return;
            }
        }
        for (const auto &message : messages) {
            if (!guard)
                return;
            if (jid().bare() != peer || (encrypted && selectedEncryptionMethod_ != method)) {
                appendSysMsg(tr("The chat changed while sending the file. Remaining messages were not sent."));
                return;
            }
            sendComposedMessage(message);
        }
    };
    if (data)
        FileShareDlg::shareFiles(account(), account()->selfContact()->jid(), jid(), data, finished, this, security, ui_.mle);
    else
        FileShareDlg::shareFiles(account(), account()->selfContact()->jid(), jid(), finished, this, security, ui_.mle);
}

void PsiChatDlg::setEncryptionMethod(const QString &methodId, bool persist)
{
    selectedEncryptionMethod_ = methodId;
    rebuildEncryptionSession();

    if (persist) {
        if (auto *controller = account()->encryptionController())
            controller->setSelectedMethod(jid(), methodId);
    }
    updateEncryption();
}

void PsiChatDlg::rebuildEncryptionSession()
{
    // Only a real contact can own a session beyond the chat's lifetime.
    // Rebuilding releases any session we created for an unbound peer.
    if (chatOwnedEncryptionSession_)
        chatOwnedEncryptionSession_->close();
    chatOwnedEncryptionSession_.clear();
    encryptionSession_.clear();

    if (selectedEncryptionMethod_.isEmpty() || isPgpEncryptionEnabled())
        return;

    auto *controller = account()->encryptionController();
    auto *client     = account()->client();
    if (!controller || !client)
        return;

    const auto peer    = controller->capabilityJid(jid());
    encryptionSession_ = account()->encryptionSession(selectedEncryptionMethod_, peer);
    if (!encryptionSession_) {
        XMPP::EncryptionContext context;
        context.recipients          = { peer };
        chatOwnedEncryptionSession_ = client->encryptionManager()->startSession(
            selectedEncryptionMethod_, XMPP::EncryptionMethod::XmppStanza, context);
        encryptionSession_ = chatOwnedEncryptionSession_;
        if (encryptionSession_) {
            connect(client, &XMPP::Client::disconnected, chatOwnedEncryptionSession_.data(),
                    &XMPP::EncryptedSession::close);
        }
    }
}

void PsiChatDlg::initUi()
{
    ui_.setupUi(this);

    nativeTimeline_ = new MamChatWidget(ui_.topFrame);
    delete ui_.topFrame->layout()->replaceWidget(ui_.log, nativeTimeline_);
    delete ui_.log; // The .ui placeholder is not part of the native timeline.
    connect(nativeTimeline_, &MamChatWidget::plainQuotesChanged, ui_.mle, &ChatEditProxy::setPlainQuotes);
    configureNativeChat(nativeTimeline_, account(), false);
    installNativeHistoryPayloadLoader(nativeTimeline_, account(), false, [this] { return jid(); },
                                      [this] { return account()->nick(); },
                                      [this](bool local) { return whoNick(local); });
    roomOccupantChat_ = isRoomOccupantChat();
    connect(account()->displayedSync(), &PsiDisplayedSync::stateChanged, this, [this](const Jid &chat, bool room) {
        if (!room && chat.full() == (roomOccupantChat_ ? jid().full() : jid().bare()))
            updateDisplayedState();
    }, Qt::QueuedConnection);
    connect(account()->displayedSync(), &PsiDisplayedSync::readyChanged, this, &PsiChatDlg::updateDisplayedState,
            Qt::QueuedConnection);
    ChatMediaViewerSource::install(nativeTimeline_, account(),
                                   { account()->id(), account()->jid().bare(),
                                     roomOccupantChat_ ? jid().full() : jid().bare(), false,
                                     roomOccupantChat_ ? EDB::GroupChatContact : EDB::Contact });
    if (nativeTimeline_)
        nativeTimeline_->setLocalDeletionEnabled(!roomOccupantChat_
                                                 && (account()->edb()->features() & EDB::LocalDeletion));
    nativeTimeline_->setAvatarResolver([this](const MessageView &message) {
        auto *avatars = account()->avatarFactory();
        if (message.isLocal())
            return avatars->getAvatar(account()->jid().withResource({}));
        return roomOccupantChat_ ? avatars->getMucAvatar(jid()) : avatars->getAvatar(jid());
    }, [this] { return account()->nick(); });
    connect(account(), &PsiAccount::nickChanged, nativeTimeline_, &MamChatWidget::refreshAvatars);
    connect(nativeTimeline_, &MamChatWidget::deleteMessageLocallyRequested, this,
            [this](qint64 eventId, const QString &clientId, bool local) {
                const auto                peer = jid().bare();
                const HistoryArchive::Key key { account()->id(), account()->jid().bare(), peer, false };
                account()->edb()->requestDeleteLocalMessage(
                    key, eventId, clientId, local ? 1 : 2, this, [this, peer](bool ok) {
                        if (!ok && jid().bare() == peer)
                            QMessageBox::warning(
                                this, tr("Delete locally"),
                                tr("Could not delete this message locally. Refresh history and try again."));
                    });
            });
    connect(account()->edb(), &EDB::localMessagesDeleted, this,
            [this](const QString &owner, const QString &peer, const HistoryArchive::LocalDeletionResult &changes) {
                if (owner != account()->id() || peer != jid().bare() || roomOccupantChat_)
                    return;
                if (mamTask_) {
                    mamTask_->safeDelete();
                    mamTask_.clear();
                }
                ++localHistoryGeneration_;
                localHistoryLoading_ = false;
                nativeTimeline_->removeLocallyDeleted(changes.hiddenEvents, changes.incomingIds, changes.outgoingIds);
                nativeTimeline_->setHistoryLoading(false);
            });
    connect(nativeTimeline_, &MamChatWidget::outgoingReactions, this, &PsiChatDlg::sendOutgoingReactions);
    connect(nativeTimeline_, &MamChatWidget::outgoingMessageRetraction, this, &PsiChatDlg::sendMessageRetraction);
    connect(nativeTimeline_, &MamChatWidget::editMessageRequested, ui_.mle->chatEdit(), &ChatEdit::startCorrection);
    connect(nativeTimeline_, &MamChatWidget::replyRequested, ui_.mle, &ChatEditProxy::setReply);
    connect(nativeTimeline_, &MamChatWidget::quoteTextRequested, ui_.mle, &ChatEditProxy::insertAsQuote);
    connect(nativeTimeline_, &MamChatWidget::forwardMessageRequested, this,
            [this](const QString &id, const QString &sender, const QString &text, const QDateTime &timestamp, bool local) {
                XMPP::Jid from(sender);
                if (roomOccupantChat_) {
                    // A private room conversation must not reveal the account behind a nickname.
                    if (!from.compare(jid(), false) || from.resource().isEmpty()) {
                        const auto nick = local ? account()->client()->groupChatNick(jid().domain(), jid().node())
                                                : jid().resource();
                        from = jid().withResource(nick);
                    }
                } else {
                    if (from.isEmpty())
                        from = local ? account()->jid() : jid();
                    from = from.withResource({});
                }
                account()->psi()->invokeForwardMessage(id, from, text, timestamp);
            });
    connect(nativeTimeline_, &Mattermost::LongListWidget::visibleRangeChanged, this,
            [this](int, int) { QTimer::singleShot(0, this, [this] { updateDisplayedState(); }); });
    connect(nativeTimeline_, &Mattermost::LongListWidget::materializedRangeChanged, this,
            [this](int, int) { QTimer::singleShot(0, this, &PsiChatDlg::updateDisplayedState); });
    connect(nativeTimeline_, &MamChatWidget::avatarClicked, this,
            [this](const QString &, bool local) { account()->actionInfo(local ? account()->jid() : jid()); });
    connect(nativeTimeline_, &MamChatWidget::olderMessagesRequested, this, &PsiChatDlg::loadOlderMamMessages,
            Qt::QueuedConnection);
    connect(nativeTimeline_, &MamChatWidget::archiveRangeRequested, this, &PsiChatDlg::loadMamRange,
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
    // A pending task belongs to one authenticated stream. Cancel it on logout
    // so a stale pointer cannot suppress pagination after reconnection.
    connect(account(), &PsiAccount::disconnected, this, [this] {
        nativeTimeline_->cancelArchiveRanges();
        mamRefreshTail_        = true;
        mamResumeAfterConnect_ = true;
        // The currently visible portion must survive transient disconnects.
        // Remember an interrupted page even when earlier pages are present,
        // otherwise no further visibleRangeChanged signal may arrive.
        if (mamTask_) {
            mamResumeAfterConnect_ = true;
            mamTask_->safeDelete();
            mamTask_.clear();
        }
        if (nativeTimeline_)
            nativeTimeline_->setHistoryLoading(false);
    });
    // Login can follow an offline EDB preload. MAM and local event IDs now
    // merge, so populated local history no longer blocks synchronization.
    connect(account(), &PsiAccount::updatedActivity, this, [this] {
        if (!nativeTimeline_ || !account()->isConnected() || mamTask_)
            return;
        if (mamExhausted_ && !mamResumeAfterConnect_)
            return;
        const bool initialEmpty = mamBeforeId_.isEmpty() && !localHistoryPreloadPending();
        if (!mamResumeAfterConnect_ && !initialEmpty)
            return;
        // Refresh the moving tail after login. Rewalk its preceding chain
        // on demand, using cached pages and filling any disconnected gap.
        mamResumeAfterConnect_ = false;
        loadOlderMamMessages();
    });
    // Finish the EDB preload before merging the initial archive page.
    connect(this, &ChatDlg::localHistoryPreloadFinished, this, [this] {
        if (nativeTimeline_ && !mamTask_ && !mamExhausted_ && mamBeforeId_.isEmpty() && !localHistoryPreloadPending())
            loadOlderMamMessages();
    });
    QTimer::singleShot(0, this, [this] { loadOlderMamMessages(); });

    le_autojid = new ActionLineEdit(ui_.le_jid);
    ui_.le_jid->setLineEdit(le_autojid);
    ui_.le_jid->lineEdit()->setReadOnly(true);
    if (autoSelectContact_) {
        ui_.le_jid->insertItem(0, "auto", jid().full());
        ui_.le_jid->setCurrentIndex(0);
    }
    connect(ui_.le_jid, SIGNAL(activated(int)), this, SLOT(contactChanged()));
    if (!isRoomOccupantChat()) {
        act_autojid = new IconAction(this);
        updateAutojidIcon();
        connect(act_autojid, SIGNAL(triggered()), SLOT(doSwitchJidMode()));
        le_autojid->addAction(act_autojid);
    }
    auto *copyJid = new QAction(tr("Copy user JID"), this);
    le_autojid->addAction(copyJid);
    connect(copyJid, &QAction::triggered, this, &PsiChatDlg::copyUserJid);

    ui_.lb_ident->setAccount(account());
    ui_.lb_ident->setShowJid(false);

    PsiToolTip::install(ui_.lb_status);
    ui_.lb_status->setPsiIcon(IconsetFactory::iconPtr("status/noauth"));
    setTabIcon(IconsetFactory::iconPtr("status/noauth")->icon());

    ui_.tb_emoticons->setIcon(IconsetFactory::icon("psi/smile").icon());

    chatEditCreated();

#ifdef Q_OS_MACOS
    // connect(chatView(), SIGNAL(selectionChanged()), SLOT(logSelectionChanged()));
#endif

    initToolButtons();
    updateAvatar();

    PsiToolTip::install(ui_.avatar);

    // The JID overload filters for the peer and our own account. The
    // parameterless one used to be connected here (it hid the overload), so
    // every avatar change in the account rescanned the roster in every chat.
    connect(account()->avatarFactory(), &AvatarFactory::avatarChanged, this,
            qOverload<const Jid &>(&PsiChatDlg::updateAvatar));

    pm_settings_ = new QMenu(this);
    connect(pm_settings_, SIGNAL(aboutToShow()), SLOT(buildMenu()));
    ui_.tb_actions->setMenu(pm_settings_);

    connect(account()->client()->capsManager(), &CapsManager::capsChanged, this, &PsiChatDlg::capsChanged);
    connect(MediaDeviceWatcher::instance(), &MediaDeviceWatcher::capabilitiesChanged, this,
            &PsiChatDlg::updateCallAction);

    logHeight      = PsiOptions::instance()->getOption("options.ui.chat.log-height").toInt();
    chateditHeight = PsiOptions::instance()->getOption("options.ui.chat.chatedit-height").toInt();
    setVSplitterPosition(logHeight, chateditHeight);

    connect(ui_.splitter, &ChatSplitter::splitterMoved, this, &PsiChatDlg::verticalSplitterMoved);

    smallChat_ = PsiOptions::instance()->getOption("options.ui.chat.use-small-chats").toBool();
    ui_.pb_send->setIcon(IconsetFactory::icon("psi/action_button_send").icon());
    connect(ui_.pb_send, SIGNAL(clicked()), this, SLOT(doSend()));
    connect(ui_.pb_send, SIGNAL(customContextMenuRequested(const QPoint)), SLOT(sendButtonMenu()));

    act_mini_cmd_ = new QAction(this);
    act_mini_cmd_->setText(tr("Input command..."));
    connect(act_mini_cmd_, SIGNAL(triggered()), SLOT(doMiniCmd()));
    addAction(act_mini_cmd_);

    act_pastesend_ = actions_->action("chat_paste_send");

    ui_.mini_prompt->hide();

    if (throbber_icon == nullptr) {
        throbber_icon = const_cast<PsiIcon *>(IconsetFactory::iconPtr("psi/throbber"));
    }
#ifdef PSI_PLUGINS
    PluginManager::instance()->setupChatTab(this, account(), jid().full());
#endif
}

void PsiChatDlg::verticalSplitterMoved(int, int)
{
    QList<int> list = ui_.splitter->sizes();
    logHeight       = list.first();
    chateditHeight  = list.last();
    PsiOptions::instance()->setOption("options.ui.chat.log-height", logHeight);
    PsiOptions::instance()->setOption("options.ui.chat.chatedit-height", chateditHeight);

    emit vSplitterMoved(logHeight, chateditHeight);
}

void PsiChatDlg::setVSplitterPosition(int log, int chat)
{
    QList<int> list;
    logHeight      = log;
    chateditHeight = chat;
    list << log << chat;
    ui_.splitter->setSizes(list);
}

void PsiChatDlg::updateCountVisibility()
{
    if (PsiOptions::instance()->getOption("options.ui.message.show-character-count").toBool() && !smallChat_) {
        ui_.lb_count->show();
    } else {
        ui_.lb_count->hide();
    }
}

void PsiChatDlg::setLooks()
{
    ChatDlg::setLooks();

    const QString css = PsiOptions::instance()->getOption("options.ui.chat.css").toString();
    if (!css.isEmpty()) {
        setStyleSheet(css);
        chatEdit()->setCssString(css);
    }
    ui_.splitter->optionsChanged();

    int s = PsiIconset::instance()->system().iconSize();
    ui_.lb_status->setFixedSize(s, s);

    ui_.tb_pgp->hide();
    if (smallChat_) {
        ui_.lb_status->hide();
        ui_.le_jid->hide();
        ui_.tb_emoticons->hide();
        ui_.toolbar->hide();
        ui_.tb_voice->hide();
    } else {
        ui_.lb_status->show();
        ui_.le_jid->show();
        if (PsiOptions::instance()->getOption("options.ui.contactlist.toolbars.m0.visible").toBool()) {
            ui_.toolbar->show();
            ui_.tb_emoticons->hide();
            ui_.tb_voice->hide();
        } else {
            ui_.toolbar->hide();
            ui_.tb_emoticons->setVisible(
                PsiOptions::instance()->getOption("options.ui.emoticons.use-emoticons").toBool());
            const auto target = autoSelectContact() ? account()->sessionTarget(jid()) : jid();
            ui_.tb_voice->setVisible(AvCallManager::isSupported() || account()->canWhiteboard(target));
        }
    }

    updateIdentityVisibility();
    updateCountVisibility();
    updateContactAdding();

    // Keep the icon engine when changing themes or toggling compact mode.
    auto *encryption = actions_->action("chat_pgp");
    encryption->setPsiIcon(selectedEncryptionMethod_.isEmpty() ? "psi/cryptoNo" : "psi/cryptoYes");
    ui_.tb_pgp->setIcon(encryption->icon());
}

void PsiChatDlg::setShortcuts()
{
    ChatDlg::setShortcuts();
    if (rttController_)
        rttController_->action()->setShortcuts(ShortcutManager::instance()->shortcuts("alist.chat_rtt"));

    actions_->action("chat_icon")->setShortcuts(ShortcutManager::instance()->shortcuts("alist.chat_icon"));
    actions_->action("chat_clear")->setShortcuts(ShortcutManager::instance()->shortcuts("chat.clear"));
    // typeahead find bar
    actions_->action("chat_find")->setShortcuts(ShortcutManager::instance()->shortcuts("chat.find"));
    // -- typeahead
    actions_->action("chat_info")->setShortcuts(ShortcutManager::instance()->shortcuts("common.user-info"));
    actions_->action("chat_history")->setShortcuts(ShortcutManager::instance()->shortcuts("common.history"));

    act_mini_cmd_->setShortcuts(ShortcutManager::instance()->shortcuts("chat.quick-command"));

    act_minimize_ = new QAction(this);

    connect(act_minimize_, SIGNAL(triggered()), SLOT(doMinimize()));
    addAction(act_minimize_);
    act_minimize_->setShortcuts(ShortcutManager::instance()->shortcuts("chat.minimize"));
}

void PsiChatDlg::updateIdentityVisibility()
{
    if (!smallChat_) {
        bool visible = account()->psi()->contactList()->enabledAccounts().count() > 1;
        ui_.lb_ident->setVisible(visible);
    } else {
        ui_.lb_ident->setVisible(false);
    }

    if (PsiOptions::instance()->getOption("options.ui.disable-send-button").toBool()) {
        ui_.pb_send->hide();
    } else {
        ui_.pb_send->show();
    }
}

void PsiChatDlg::updateContactAdding(PsiContact *c)
{
    if (!c || realJid().compare(c->jid(), false)) {
        Jid           rj = realJid();
        UserListItem *uli;
        actions_->action("chat_add_contact")
            ->setVisible(
                !(rj.isNull() || ((uli = account()->findFirstRelevant(rj)) && (uli->inList() || uli->isSelf()))));
    }
}

void PsiChatDlg::updateToolbuttons()
{
    ui_.toolbar->clear();
    PsiOptions *options      = PsiOptions::instance();
    QStringList actionsNames = options->getOption("options.ui.contactlist.toolbars.m0.actions").toStringList();
    for (const QString &actionName : std::as_const(actionsNames)) {
#ifdef PSI_PLUGINS
        if (actionName.endsWith("-plugin")) {
            QString name = actionName.mid(0, actionName.length() - 7);
            if (!name.isEmpty())
                PluginManager::instance()->addToolBarButton(this, ui_.toolbar, account(), jid().full(), name);
            continue;
        }
#endif

        // Hack. separator action can be added only once.
        if (actionName == "separator") {
            ui_.toolbar->addSeparator();
            continue;
        }

        if (actionName == QLatin1String("chat_rtt")) {
            // Share the controller's consent, status and tooltip with the chat menu.
            if (rttController_)
                ui_.toolbar->addAction(rttController_->action());
            continue;
        }
        auto action = actions_->action(actionName);
        if (action) {
            action->addTo(ui_.toolbar);
            if (actionName == QLatin1String("chat_icon") || actionName == QLatin1String("chat_templates")
                || actionName == QLatin1String("chat_pgp")) {
                auto *button = static_cast<QToolButton *>(ui_.toolbar->widgetForAction(action));
                if (actionName == QLatin1String("chat_pgp"))
                    button->setMenu(encryptionMenu_);
                button->setPopupMode(QToolButton::InstantPopup);
            }
        }
    }
    ChatToolbarIcons::apply(ui_.toolbar, options->getOption(ChatToolbarIcons::OptionKey).toInt(),
                            PsiIconset::instance()->system().iconSize());
    updateCallAction();
}

void PsiChatDlg::updateCallAction()
{
    auto *voice = actions_->action("chat_voice");
    auto *board = actions_->action("chat_whiteboard");
    if (!voice || !board)
        return;
    const auto target = autoSelectContact() ? account()->sessionTarget(jid()) : jid();
    const bool media = account()->callUsesMedia(target);
    const bool whiteboard = account()->canWhiteboard(target);
    voice->setVisible(media);
    board->setVisible(whiteboard);

    // Only the compact layout needs a combined button.
    ui_.tb_voice->setVisible(!smallChat_ && ui_.toolbar->isHidden() && (media || whiteboard));
    auto *primary = media ? voice : board;
    if (ui_.tb_voice->defaultAction() != primary) {
        if (auto *previous = ui_.tb_voice->defaultAction())
            ui_.tb_voice->removeAction(previous);
        ui_.tb_voice->setDefaultAction(primary);
    }
    if (!callMenu_) {
        callMenu_ = new QMenu(this);
        callMenu_->addAction(board);
    }
    const bool split = media && whiteboard;
    ui_.tb_voice->setMenu(split ? callMenu_ : nullptr);
    ui_.tb_voice->setPopupMode(split ? QToolButton::MenuButtonPopup : QToolButton::DelayedPopup);
}

void PsiChatDlg::copyUserJid()
{
    QApplication::clipboard()->setText(isRoomOccupantChat() ? jid().full() : jid().bare());
}

void PsiChatDlg::updateContactAdding(const Jid &j)
{
    if (realJid().compare(j, false)) {
        updateContactAdding();
    }
}

void PsiChatDlg::initToolButtons()
{
    // typeahead find
    QHBoxLayout *hb3a = new QHBoxLayout();
    typeahead_        = new TypeAheadFindBar(nativeTimeline_, tr("Find toolbar"), nullptr);
    hb3a->addWidget(typeahead_);
    ui_.vboxLayout1->addLayout(hb3a);
    // -- typeahead

    ActionList *list = account()->psi()->actionList()->actionLists(PsiActionList::Actions_Chat).value(0);
    for (const QString &name : list->actions()) {
        if (name == QLatin1String("chat_rtt"))
            continue; // The live action is owned by the RTT controller.
        auto action = list->copyAction(name, this);
        actions_->addAction(name, action);
        if (name == QString::fromLatin1("chat_clear")) {
            connect(action, SIGNAL(triggered()), SLOT(doClearButton()));
        } else if (name == QString::fromLatin1("chat_find")) {
            // typeahead find
            connect(action, SIGNAL(triggered()), typeahead_, SLOT(toggleVisibility()));
            // -- typeahead
        } else if (name == QString::fromLatin1("chat_html_text")) {
            connect(action, SIGNAL(triggered()), chatEdit(), SLOT(doHTMLTextMenu()));
        } else if (name == QString::fromLatin1("chat_add_contact")) {
            connect(action, SIGNAL(triggered()), SLOT(addContact()));
        } else if (name == QString::fromLatin1("chat_icon")) {
            connect(action, &QAction::triggered, this,
                    [this]() { account()->psi()->iconSelectPopup()->popupForKeyboard(chatEdit()); });
            connect(account()->psi()->iconSelectPopup(), SIGNAL(emoticonSelected(QString,QString)), this,
                    SLOT(addEmoticon(QString,QString)));
            action->setMenu(account()->psi()->iconSelectPopup());
            ui_.tb_emoticons->setMenu(account()->psi()->iconSelectPopup());
        } else if (name == QString::fromLatin1("chat_voice")) {
            connect(action, SIGNAL(triggered()), SLOT(doVoice()));
        } else if (name == QLatin1String("chat_whiteboard")) {
            connect(action, &QAction::triggered, this, &PsiChatDlg::doWhiteboard);
        } else if (name == QString::fromLatin1("chat_file")) {
            connect(action, SIGNAL(triggered()), SLOT(doFile()));
        } else if (name == QString::fromLatin1("chat_pgp")) {
            // Keep the menu on the button, not on the shared action. Otherwise
            // the toolbar action itself becomes an extra "Encryption" submenu.
            ui_.tb_pgp->setDefaultAction(actions_->action("chat_pgp"));
            ui_.tb_pgp->setMenu(encryptionMenu_);
            ui_.tb_pgp->setPopupMode(QToolButton::InstantPopup);
        } else if (name == QString::fromLatin1("chat_info")) {
            connect(action, SIGNAL(triggered()), SLOT(doInfo()));
        } else if (name == QString::fromLatin1("chat_history")) {
            connect(action, SIGNAL(triggered()), SLOT(doHistory()));
        } else if (name == QString::fromLatin1("chat_compact")) {
            connect(action, SIGNAL(triggered()), SLOT(toggleSmallChat()));
        } else if (name == QString::fromLatin1("chat_active_contacts")) {
            connect(action, SIGNAL(triggered()), SLOT(actActiveContacts()));
        } else if (name == QString::fromLatin1("chat_share_files")) {
            connect(action, &QAction::triggered, this, [this]() { shareFiles(); });
        } else if (name == "chat_pin_tab") {
            connect(action, SIGNAL(triggered()), SLOT(pinTab()));
        } else if (name == "chat_templates") {
            action->setMenu(getTemplateMenu());
        } else if (name == "chat_paste_send") {
            connect(action, SIGNAL(triggered()), SLOT(doPasteAndSend()));
        }
    }

    list = account()->psi()->actionList()->actionLists(PsiActionList::Actions_Common).value(0);
    for (const QString &name : list->actions()) {
        IconAction *action = list->copyAction(name, this);
        actions_->addAction(name, action);
    }
}

void PsiChatDlg::initToolBar()
{
    rttController_->action()->setIcon(IconsetFactory::icon("psi/action_templates_edit").icon());
    ui_.toolbar->setWindowTitle(tr("Chat Toolbar"));
    updateToolbuttons();
}

void PsiChatDlg::contextMenuEvent(QContextMenuEvent *) { pm_settings_->exec(QCursor::pos()); }

void PsiChatDlg::capsChanged()
{
    ChatDlg::capsChanged();
    updateCallAction();
}

void PsiChatDlg::activated()
{
    ChatDlg::activated();

    updateCountVisibility();
    QTimer::singleShot(0, this, [this] { updateDisplayedState(); });
}

void PsiChatDlg::updateDisplayedState()
{
    if (!nativeTimeline_)
        return;
    const Jid syncChat(roomOccupantChat_ ? jid().full() : jid().bare());
    if (nativeTimeline_->applyDisplayedSync(account()->displayedSync()->ids(syncChat, false))) {
        const auto position = nativeTimeline_->displayedSyncPosition();
        account()->displayedSync()->notePosition(syncChat, false, position.first, position.second);
        applyDisplayedSyncUnreadCount(nativeTimeline_->unreadIncomingCount());
    }
    if (!account()->isConnected() || !isActiveTab() || !window()->isActiveWindow() || window()->isMinimized())
        return;
    if (account()->displayedSync()->ready() && (!mamBeforeId_.isEmpty() || mamExhausted_)) {
        const auto position = nativeTimeline_->visibleDisplayedSyncPosition(account()->displayedSync()->knownTime(syncChat, false));
        account()->displayedSync()->publish(syncChat, false, position.first, position.second);
    }

    using Manager = XMPP::EncryptionManager;
    if (account()->client()->encryptionManager()->notificationPolicy(encryptionMethodId(),
                                                                        Manager::Notification::DisplayedMarker)
            == Manager::NotificationPolicy::Suppress
        || !PsiOptions::instance()->getOption("options.ui.notifications.send-receipts").toBool())
        return;

    // The initial tail may carry our own earlier marker. Finish that replay
    // before deciding that a visible historical message needs a new one.
    if (mamBeforeId_.isEmpty() && !mamExhausted_)
        return;
    if (!displayedCursorRestored_) {
        if (!displayedCursorPending_) {
            displayedCursorPending_ = true;
            const auto peer = roomOccupantChat_ ? jid() : XMPP::Jid(jid().bare());
            const quint64 generation = localHistoryGeneration_;
            account()->edb()->requestSentDisplayedCursor(
                account()->id(), peer, this,
                [this, peer, generation](HistoryArchive::DisplayedCursor cursor, bool success) {
                    if (generation != localHistoryGeneration_)
                        return; // An older view must not clear a newer request's pending flag.
                    displayedCursorPending_ = false;
                    if (peer.full() != (roomOccupantChat_ ? jid().full() : jid().bare()))
                        return; // The conversation changed while SQLite was reading.
                    if (!success) {
                        qWarning() << "[history-db] Could not restore displayed cursor";
                        return; // Do not spin in an immediate retry loop.
                    }
                    nativeTimeline_->restoreDisplayedIncoming(cursor.messageId, cursor.time, cursor.eventId);
                    displayedCursorRestored_ = true;
                    QTimer::singleShot(0, this, &PsiChatDlg::updateDisplayedState);
                });
        }
        return; // Never send a marker before the saved read cursor is restored.
    }

    // Read markers reveal that we're present. For ordinary 1:1 conversations
    // send only to peers authorized to see our presence, even if someone else
    // manages to send us a markable message. Private MUC chats already share
    // our presence with room occupants.
    const bool privateRoomChat = isRoomOccupantChat();
    if (privateRoomChat && !account()->groupchats().contains(jid().bare()))
        return; // A delayed private message does not establish current room membership.
    if (!privateRoomChat && jid().bare() != account()->jid().bare()) {
        const auto *contact = account()->findFirstRelevant(jid());
        if (account()->status().isInvisible() || !contact
            || (contact->subscription().type() != Subscription::From
                && contact->subscription().type() != Subscription::Both))
            return;
    }

    // XEP-0333 is opt-in in one-to-one chats: only acknowledge an incoming
    // message explicitly marked <markable/> and actually visible to the user.
    const QString target = nativeTimeline_->takeVisibleMarkableIncomingId();
    if (target.isEmpty())
        return;

    XMPP::Message marker(privateRoomChat ? jid() : XMPP::Jid(jid().bare()));
    marker.setType(XMPP::Message::Type::Chat);
    marker.setId(account()->client()->genUniqueId());
    marker.setDisplayedMarkerId(target);
    marker.setProcessingHints(XMPP::Message::Store); // Keep the read cursor available through MAM.
    emit aSend(marker);
}

void PsiChatDlg::setContactToolTip(QString text)
{
    ui_.lb_status->setToolTip(text);
    ui_.avatar->setToolTip(text);
}

void PsiChatDlg::showOwnFingerprint()
{
#ifdef HAVE_PGPUTIL
    const QString &&fingerprint = PGPUtil::getFingerprint(account()->pgpKeyId());
    if (!fingerprint.isEmpty()) {
        const QString &&msg = tr("Fingerprint for account \"%1\": %2").arg(account()->name(), fingerprint);
        appendSysMsg(msg);
    }
#endif // HAVE_PGPUTIL
}

void PsiChatDlg::sendOwnPublicKey()
{
#ifdef HAVE_PGPUTIL
    if (!account()->hasPgp())
        return;

    const auto &&keyData = PGPUtil::getPublicKeyData(account()->pgpKeyId());
    sendMessage(keyData);

    const auto &&keyOwnerName = PGPUtil::getKeyOwnerName(account()->pgpKeyId());
    const auto &&shortId      = account()->pgpKeyId().right(8);
    appendSysMsg(tr("Public key \"%1\" sent").arg(keyOwnerName + " " + shortId));
#endif // HAVE_PGPUTIL
}

void PsiChatDlg::sendPublicKey()
{
#ifdef HAVE_PGPUTIL
    // Select a key
    QString &&keyId = PGPUtil::chooseKey(PGPKeyDlg::Public, QString(), tr("Choose Public Key"));
    if (keyId.isEmpty())
        return;

    const auto &&keyData = PGPUtil::getPublicKeyData(keyId);
    sendMessage(keyData);

    const auto &&keyOwnerName = PGPUtil::getKeyOwnerName(keyId);
    const auto &&shortId      = keyId.right(8);
    appendSysMsg(tr("Public key \"%1\" sent").arg(keyOwnerName + " " + shortId));
#endif // HAVE_PGPUTIL
}

void PsiChatDlg::sendMessage(const QString &body)
{
    // Copy-paste from PluginHost::sendMessage()!
    // TODO(mck): yeah, that's sick..
    const QString &&xml = QString("<message to='%1' type='%4'><subject>%3</subject><body>%2</body></message>")
                              .arg(TextUtil::escape(jid().bare()), TextUtil::escape(body), TextUtil::escape(""),
                                   TextUtil::escape("chat"));

    account()->client()->send(xml);
}

void PsiChatDlg::updateJidWidget(const QList<UserListItem *> &ul, int status, bool fromPresence)
{
    if (updatingJidWidget_ || ul.isEmpty())
        return;
    const QScopedValueRollback<bool> guard(updatingJidWidget_, true);
    {
        // Filling jid's combobox
        const UserListItem *u = ul.first();
        if (!u)
            return;
        UserResourceList resList  = u->userResourceList();
        const QString    name     = u->displayNick();
        QComboBox       *jidCombo = ui_.le_jid;
        if (!u->isPrivate()) {
            // If no conference private chat
            const int combo_idx = jidCombo->currentIndex();
            Jid       old_jid   = (combo_idx != -1) ? Jid(jidCombo->itemData(combo_idx).toString()) : Jid();
            // if (fromPresence || jid() != old_jid) {
            bool auto_mode    = autoSelectContact_;
            Jid  new_auto_jid = jid();
            if (auto_mode) {
                if (fromPresence && !resList.isEmpty()) {
                    UserResourceList::ConstIterator it = resList.priority();
                    new_auto_jid                       = jid().withResource((*it).name());
                }
            }
            // Filling address combobox
            QString   iconStr;
            const int resCnt = resList.size();
            if (resCnt == 1) {
                UserResourceList::ConstIterator it = resList.begin();
                if (it != resList.constEnd() && (*it).name().isEmpty()) {
                    // Empty resource,  but online. Transport?
                    QString client(u->findClient(*it));
                    if (!client.isEmpty()) {
                        iconStr = "clients/" + client;
                    }
                }
            }
            setJidComboItem(0, makeContactName(name, u->jid().bare()), u->jid().bare(), iconStr);
            int new_index  = -1;
            int curr_index = 1;
            for (const auto &resource : resList) {
                UserResource r = resource;
                if (!r.name().isEmpty()) {
                    Jid     tmp_jid(u->jid().withResource(r.name()));
                    QString client(u->findClient(r));
                    QString iconStr2;
                    if (!client.isEmpty()) {
                        iconStr2 = "clients/" + client;
                    }
                    setJidComboItem(curr_index, makeContactName(name, tmp_jid), tmp_jid, iconStr2);
                    if (new_index == -1 && tmp_jid == new_auto_jid) {
                        new_index = curr_index;
                    }
                    curr_index++;
                }
            }
            if (new_index == -1) {
                new_index = 0;
                if (autoSelectContact_) {
                    new_auto_jid = jid().bare();
                } else if (!jid().resource().isEmpty()) {
                    // Preserve the explicitly selected resource across temporary disconnects.
                    setJidComboItem(curr_index, makeContactName(name, jid()), jid(), iconStr);
                    new_index = curr_index++;
                }
            }
            // Сlean combobox's tail
            while (curr_index < jidCombo->count())
                jidCombo->removeItem(curr_index);

            ui_.le_jid->setCurrentIndex(new_index);
            if (new_auto_jid != jid()) {
                setJid(new_auto_jid);
                if (old_jid != new_auto_jid) {
                    if (autoSelectContact_ && (status != XMPP::Status::Offline || !new_auto_jid.resource().isEmpty())) {
                        appendSysMsg(tr("Contact has been switched: %1")
                                         .arg(TextUtil::escape(JIDUtil::toString(new_auto_jid, true))));
                    }
                }
            }
            //}
        } else {
            // Conference private chat
            QString                         iconStr;
            Jid                             tmp_jid = jid();
            UserResourceList::ConstIterator it      = resList.begin();
            if (it != resList.constEnd()) {
                QString client(u->findClient(*it));
                if (!client.isEmpty()) {
                    iconStr = "clients/" + client;
                }
                tmp_jid = u->jid().withResource((*it).name());
            } else if (jidCombo->count() > 0) {
                tmp_jid = Jid(jidCombo->itemData(0).toString());
            }
            if (tmp_jid.isValid()) {
                setJidComboItem(0, makeContactName(name, tmp_jid), tmp_jid, iconStr);
            }
            // Clean combobox's tail
            while (jidCombo->count() > 1)
                jidCombo->removeItem(1);
            //-
            jidCombo->setCurrentIndex(0);
        }
        jidCombo->setToolTip(Qt::convertFromPlainText(jidCombo->currentText()));
    }
}

void PsiChatDlg::actActiveContacts()
{
    ActiveContactsMenu *acm = new ActiveContactsMenu(account()->psi(), this);
    if (!acm->actions().isEmpty())
        acm->exec(QCursor::pos());
    delete acm;
}

void PsiChatDlg::contactUpdated(UserListItem *u, int status, const QString &statusString)
{
    Q_UNUSED(statusString);

    if (status == -1 || !u) {
        ui_.lb_status->setPsiIcon(IconsetFactory::iconPtr("status/noauth"));
        setTabIcon(IconsetFactory::iconPtr("status/noauth")->icon());
    } else {
        ui_.lb_status->setPsiIcon(PsiIconset::instance()->statusPtr(jid(), status));
        setTabIcon(PsiIconset::instance()->statusPtr(jid(), status)->icon());
    }

    if (u) {
        setContactToolTip(u->makeTip(true, false));
    } else {
        setContactToolTip(QString());
    }

    if (u) {
        UserResourceList srl = u->userResourceList();
        if (!srl.isEmpty()) {
            UserResource r;
            if (!jid().resource().isEmpty()) {
                QString                         res = jid().resource();
                UserResourceList::ConstIterator it  = srl.find(res);
                if (it != srl.constEnd())
                    r = *it;
            }
            if (r.clientName().isEmpty()) {
                srl.sort();
                r = srl.first();
            }
            QString client(u->findClient(r));
            if (!client.isEmpty()) {
                const QPixmap &pix
                    = IconsetFactory::iconPixmap("clients/" + client, int(fontInfo().pixelSize() * EqTextIconK + .5));
            }
            ui_.le_jid->setToolTip(r.versionString());
        }
    }
}

void PsiChatDlg::updateAvatar()
{
    QString res;
    QString client;

    if (!PsiOptions::instance()->getOption("options.ui.chat.avatars.show").toBool()) {
        ui_.avatar->hide();
        return;
    }

    UserListItem *ul       = account()->findFirstRelevant(jid());
    bool          private_ = false;
    if (ul && !ul->userResourceList().isEmpty()) {
        UserResourceList::Iterator it = ul->userResourceList().find(jid().resource());
        if (it == ul->userResourceList().end())
            it = ul->userResourceList().priority();

        res      = (*it).name();
        client   = (*it).clientName();
        private_ = ul->isPrivate();
    }
    int optSize = PsiOptions::instance()->getOption("options.ui.chat.avatars.size").toInt();
    // QPixmap p = account()->avatarFactory()->getAvatar(jid().withResource(res),client);
    QPixmap p = private_ ? account()->avatarFactory()->getMucAvatar(jid().withResource(res))
                         : account()->avatarFactory()->getAvatar(jid().withResource(res));
    if (p.isNull()) {
        if (!PsiOptions::instance()->getOption("options.ui.contactlist.avatars.use-default-avatar").toBool()) {
            ui_.avatar->hide();
            return;
        }
        p = IconsetFactory::iconPixmap("psi/default_avatar", optSize);
    }

    ui_.avatar->setResizePolicy(PixmapRatioLabel::Policy::FitVertical);
    ui_.avatar->setMaxPixmapSize(QSize(optSize, optSize) * devicePixelRatio());
    ui_.avatar->setPixmap(p);
    ui_.avatar->show();
}

void PsiChatDlg::optionsUpdate()
{
    smallChat_ = PsiOptions::instance()->getOption("options.ui.chat.use-small-chats").toBool();

    updateToolbuttons();
    ChatDlg::optionsUpdate();
    // typeahead find bar
    typeahead_->optionsUpdate();
}

void PsiChatDlg::updateEncryption()
{
    auto *controller = account()->encryptionController();
    auto *action     = actions_->action("chat_pgp"); // legacy action id, now generic encryption selector
    // A contact's preference may be switched externally by an incoming
    // plaintext message. Rebuilding the active session (not just the button)
    // is necessary or the next reply still uses stale OMEMO/OpenPGP.
    if (controller) {
        const QString selected = controller->selectedMethod(jid());
        if (selectedEncryptionMethod_ != selected) {
            selectedEncryptionMethod_ = selected;
            rebuildEncryptionSession();
        }
    }
    if (!controller) {
        action->setEnabled(false);
        action->setChecked(false);
        ui_.tb_pgp->setVisible(false);
        return;
    }

    if (!selectedEncryptionMethod_.isEmpty() && !isPgpEncryptionEnabled()) {
        const auto peer           = controller->capabilityJid(jid());
        const bool contextChanged = encryptionSession_
            && (encryptionSession_->context().recipients.size() != 1
                || encryptionSession_->context().recipients.constFirst() != peer);
        if (!encryptionSession_ || encryptionSession_->isClosing() || contextChanged)
            rebuildEncryptionSession();
    }

    const QString methodId   = selectedEncryptionMethod_;
    const auto    methods    = controller->methods(XMPP::EncryptionMethod::XmppStanza);
    const bool    hasMethods = !methods.isEmpty() || !methodId.isEmpty();

    action->setPsiIcon(methodId.isEmpty() ? "psi/cryptoNo" : "psi/cryptoYes");
    action->setEnabled(hasMethods);
    action->setChecked(!methodId.isEmpty());
    ui_.tb_pgp->setIcon(action->icon());

    const auto info = controller->methodInfo(methodId);
    if (methodId.isEmpty()) {
        action->setToolTip(tr("Encryption is disabled"));
    } else {
        const QString name         = info.name.isEmpty() ? methodId : info.name;
        const auto    availability = controller->availability(methodId, jid());
        action->setToolTip(availability == PsiEncryptionController::Availability::Unavailable
                               ? tr("Encryption: %1 (unavailable for this contact)").arg(name)
                               : tr("Encryption: %1").arg(name));
    }

    ui_.tb_pgp->setVisible(
        hasMethods && !smallChat_
        && !PsiOptions::instance()->getOption("options.ui.contactlist.toolbars.m0.visible").toBool());
}

void PsiChatDlg::buildEncryptionMenu()
{
    auto *controller = account()->encryptionController();
    if (!controller)
        return;

    delete encryptionMenu_->findChild<QMenu *>(QStringLiteral("encryptionExtraMenu"), Qt::FindDirectChildrenOnly);
    encryptionMenu_->clear();

    const auto method = controller->selectedMethod(jid());
    actions_->action("chat_pgp")->setChecked(!method.isEmpty());

    auto *extra = controller->populateMethodMenu(encryptionMenu_, jid(), XMPP::EncryptionMethod::XmppStanza,
        [this, controller](const QString &id) {
            return controller->availability(id, jid()) == PsiEncryptionController::Availability::Unavailable
                ? tr("This encryption method is not available for the selected resource.") : QString();
        },
        [this](const QString &id) { setEncryptionMethod(id, true); });
    if (!extra)
        return;

#ifdef HAVE_PGPUTIL
    if ((method == QLatin1String("openpgp") || method == QLatin1String("openpgp-ox"))
        && controller->hasMethod(method) && account()->hasPgp() && PGPUtil::instance().pgpAvailable()) {
        auto *pgpItem = account()->findFirstRelevant(jid());
        if (pgpItem) {
            auto *assignPgpKeyAction   = extra->addAction(tr("Assign Open&PGP Key"));
            auto *unassignPgpKeyAction = extra->addAction(tr("Unassign Open&PGP Key"));
            assignPgpKeyAction->setVisible(pgpItem->publicKeyID().isEmpty());
            unassignPgpKeyAction->setObjectName(QStringLiteral("unassignOpenPgpKey"));
            unassignPgpKeyAction->setVisible(!pgpItem->publicKeyID().isEmpty());
            connect(assignPgpKeyAction, &QAction::triggered, this, [this]() { account()->actionAssignPgpKey(jid()); });
            connect(unassignPgpKeyAction, &QAction::triggered, this,
                    [this]() { account()->actionUnassignPgpKey(jid()); });
            extra->addSeparator();
        }

        auto *showOwnFingerprintAction = extra->addAction(tr("Show own &fingerprint"));
        extra->addSeparator();
        auto *sendOwnPublicKeyAction = extra->addAction(tr("Send own public key"));
        auto *sendPublicKeyAction    = extra->addAction(tr("Send public key..."));
        connect(showOwnFingerprintAction, &QAction::triggered, this, &PsiChatDlg::showOwnFingerprint);
        connect(sendOwnPublicKeyAction, &QAction::triggered, this, &PsiChatDlg::sendOwnPublicKey);
        connect(sendPublicKeyAction, &QAction::triggered, this, &PsiChatDlg::sendPublicKey);
    }
#endif

#ifdef IRIS_ENABLE_OMEMO
    if (method == XMPP::OmemoEncryption::methodId() && controller->omemoEncryption()) {
        auto *showOmemoInfo = new QAction(tr("Devices and fingerprints…"), extra);
        showOmemoInfo->setObjectName(QStringLiteral("omemoDevicesAction"));
        extra->insertAction(extra->actions().value(0), showOmemoInfo);
        connect(showOmemoInfo, &QAction::triggered, this, [this, controller]() {
            auto *omemo = controller->omemoEncryption();
            if (!omemo)
                return;

            auto *dialog = new QDialog(this);
            dialog->setObjectName(QStringLiteral("omemoDeviceList"));
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            dialog->setWindowTitle(tr("OMEMO devices"));
            auto *layout = new QVBoxLayout(dialog);
            auto *keys = new KeyTreeWidget(dialog);
            keys->setRootIsDecorated(false);
            keys->setHeaderLabels({ tr("Device ID"), tr("Fingerprint"), tr("Trust") });
            layout->addWidget(keys);
            new QTreeWidgetItem(keys, { tr("Own device: %1").arg(omemo->ownDeviceId()),
                                        PsiOmemo::formatFingerprint(omemo->ownIdentityKey()) });
            const auto devices = omemo->devices(jid().bare());
            if (devices.isEmpty())
                layout->addWidget(new QLabel(tr("No remote OMEMO devices are known yet."), dialog));
            for (const auto &device : devices)
                new QTreeWidgetItem(keys, { QString::number(device.id), PsiOmemo::formatFingerprint(device.identityKey),
                                            PsiOmemo::trustText(device.trust) });
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
            auto *copy = buttons->addButton(tr("Copy fingerprint"), QDialogButtonBox::ActionRole);
            connect(keys, &QTreeWidget::currentItemChanged, dialog, [copy](QTreeWidgetItem *item) {
                copy->setEnabled(item && !item->text(1).isEmpty());
            });
            connect(copy, &QPushButton::clicked, dialog, [keys] {
                if (auto *item = keys->currentItem())
                    QApplication::clipboard()->setText(item->text(1));
            });
            keys->setCurrentItem(keys->topLevelItem(0));
            connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
            layout->addWidget(buttons);
            keys->fitDialog(this);
            dialog->open();
        });
    }
#endif
    extra->menuAction()->setVisible(!extra->isEmpty());
}

void PsiChatDlg::doClearButton()
{
    if (PsiOptions::instance()->getOption("options.ui.chat.warn-before-clear").toBool()) {
        auto result = QMessageBox::warning(
            this, tr("Warning"),
            tr("Are you sure you want to clear the chat window?\n(note: does not affect saved history)"),
            QMessageBox::Yes | QMessageBox::YesToAll | QMessageBox::No);
        if (result == QMessageBox::YesToAll) {
            PsiOptions::instance()->setOption("options.ui.chat.warn-before-clear", false);
        }
        if (result == QMessageBox::YesToAll || result == QMessageBox::Yes) {
            doClear();
        }
    } else {
        doClear();
    }
}

void PsiChatDlg::toggleSmallChat()
{
    smallChat_ = !smallChat_;
    setLooks();
}

void PsiChatDlg::buildMenu()
{
    // Dialog menu
    pm_settings_->clear();
    pm_settings_->addAction(actions_->action("chat_compact"));
    pm_settings_->addAction(actions_->action("chat_clear"));
    pm_settings_->addSeparator();

    pm_settings_->addAction(actions_->action("chat_voice"));
    pm_settings_->addAction(actions_->action("chat_whiteboard"));
    // The settings menu deliberately contains a named submenu, while the
    // encryption toolbutton shows its choices directly.
    encryptionMenu_->setIcon(actions_->action("chat_pgp")->icon());
    encryptionMenu_->menuAction()->setEnabled(actions_->action("chat_pgp")->isEnabled());
    pm_settings_->addMenu(encryptionMenu_);
    if (rttController_) {
        pm_settings_->addAction(rttController_->action());
        pm_settings_->setToolTipsVisible(true);
    }
    pm_settings_->addSeparator();

    pm_settings_->addAction(actions_->action("chat_info"));
    pm_settings_->addAction(actions_->action("chat_history"));
    auto dlg = getManagingTabDlg();
    if (dlg && PsiOptions::instance()->getOption("options.ui.tabs.multi-rows").toBool()) {
        pm_settings_->addAction(actions_->action("chat_pin_tab"));

    } // else it's not tabbed dialog
#ifdef PSI_PLUGINS
    if (!PsiOptions::instance()->getOption("options.ui.contactlist.toolbars.m0.visible").toBool()) {
        pm_settings_->addSeparator();
        PluginManager::instance()->addToolBarButton(this, pm_settings_, account(), jid().full());
    }
#endif
}

void PsiChatDlg::updateCounter() { ui_.lb_count->setNum(int(chatEdit()->messageText().length())); }

bool PsiChatDlg::isPgpEncryptionEnabled() const
{
    // Only the old plugin still needs ChatDlg's direct GnuPG path. A
    // registered OpenPGP provider owns a normal Iris encryption session.
    return selectedEncryptionMethod_ == QLatin1String("openpgp")
        && account()->encryptionController()->hasMethod(selectedEncryptionMethod_)
        && !account()->client()->encryptionManager()->method(selectedEncryptionMethod_);
}

void PsiChatDlg::appendSysMsg(const QString &str)
{
    MessageView mv = MessageView::systemMessage(str);
    dispatchMessage(mv);
}

MamChatWidget *PsiChatDlg::chatTimeline() const { return nativeTimeline_; }

ChatEdit *PsiChatDlg::chatEdit() const { return ui_.mle->chatEdit(); }

void PsiChatDlg::chatEditCreated()
{
    ChatDlg::chatEditCreated();

    connect(chatEdit(), SIGNAL(textChanged()), this, SLOT(updateCounter()));
    chatEdit()->installEventFilter(this);

    mCmdSite_.setInput(chatEdit());
    mCmdSite_.setPrompt(ui_.mini_prompt);
    tabCompletion.setTextEdit(chatEdit());

    connect(chatEdit(), &ChatEdit::fileSharingRequested, this,
            [this](const QMimeData *data) { shareFiles(data); });
}

void PsiChatDlg::sendButtonMenu()
{
    SendButtonTemplatesMenu *menu = getTemplateMenu();
    if (menu) {
        menu->setParams(true);
        menu->exec(QCursor::pos());
        menu->setParams(false);
        chatEdit()->setFocus();
    }
}

void PsiChatDlg::editTemplates()
{
    if (ChatDlg::isActiveTab()) {
        showTemplateEditor();
    }
}

void PsiChatDlg::doPasteAndSend()
{
    if (ChatDlg::isActiveTab()) {
        chatEdit()->paste();
        doSend();
        act_pastesend_->setEnabled(false);
        QTimer::singleShot(2000, this, SLOT(psButtonEnabled()));
    }
}

void PsiChatDlg::psButtonEnabled() { act_pastesend_->setEnabled(true); }

void PsiChatDlg::sendTemp(const QString &templText)
{
    if (ChatDlg::isActiveTab()) {
        if (!templText.isEmpty()) {
            chatEdit()->textCursor().insertText(templText);
            if (!PsiOptions::instance()->getOption("options.ui.chat.only-paste-template").toBool())
                doSend();
        }
    }
}

void PsiChatDlg::doSend()
{
    tabCompletion.reset();
    if (mCmdSite_.isActive()) {
        QString str = chatEdit()->messageText();
        if (!mCmdManager_.processCommand(str)) {
            appendSysMsg(tr("Error: Can not parse command: ") + TextUtil::escape(str));
        }
    } else {
        ChatDlg::doSend();
    }
}

void PsiChatDlg::doMiniCmd() { mCmdManager_.open(new MCmdSimpleState(MCMDCHAT, tr("Command") + '>'), QStringList()); }

void PsiChatDlg::addContact()
{
    Jid           j(realJid());
    UserListItem *uli  = account()->findFirstRelevant(jid());
    QString       name = uli && !uli->name().isEmpty() ? uli->name() : j.node();
    account()->openAddUserDlg(j.withResource(""), name.isEmpty() ? j.node() : name, "");
}

bool PsiChatDlg::eventFilter(QObject *obj, QEvent *ev)
{
    if (obj == chatEdit()) {
        if (ev->type() == QEvent::KeyPress) {
            QKeyEvent *e = static_cast<QKeyEvent *>(ev);

            if (e->key() == Qt::Key_Tab) {
                tabCompletion.tryComplete();
                return true;
            }

            tabCompletion.reset();
        }
    }

    return ChatDlg::eventFilter(obj, ev);
}

void PsiChatDlg::doMinimize() { window()->showMinimized(); }

QString PsiChatDlg::makeContactName(const QString &name, const Jid &jid) const
{
    QString name_;
    QString j = JIDUtil::toString(jid, true);
    if (!name.isEmpty())
        name_ = name + QString(" <%1>").arg(j);
    else
        name_ = j;
    return name_;
}

void PsiChatDlg::contactChanged() /* current jid was chanegd in Jid combobox.TODO rename this func*/
{
    int curr_index = ui_.le_jid->currentIndex();
    Jid jid_(ui_.le_jid->itemData(curr_index).toString());
    if (jid_ != jid()) {
        autoSelectContact_ = false;
        setJid(jid_);
        updateAutojidIcon();
        updateCallAction();
    }
}

void PsiChatDlg::updateAutojidIcon()
{
    QIcon   icon = IconsetFactory::iconPtr("psi/autojid")->icon();
    QPixmap pix;
    QString text;
    auto    iconSize = int(fontInfo().pixelSize() * EqTextIconK + .5);
    if (autoSelectContact_) {
        pix  = icon.pixmap(iconSize, QIcon::Normal, QIcon::Off);
        text = tr("turn off autojid");
    } else {
        pix  = icon.pixmap(iconSize, QIcon::Disabled, QIcon::Off);
        text = tr("turn on autojid");
    }
    act_autojid->setIcon(QIcon(pix));
    act_autojid->setText(text);
    act_autojid->setToolTip(text);
    act_autojid->setStatusTip(text);
}

void PsiChatDlg::setJidComboItem(int pos, const QString &text, const Jid &jid, const QString &icon_str)
{
    // Warning! If pos >= items count, the element will be added in a list tail
    //-
    QIcon      icon;
    QComboBox *jid_combo = ui_.le_jid;
    if (!icon_str.isEmpty()) {
        const PsiIcon picon = IconsetFactory::icon(icon_str);
        icon                = picon.icon();
    }
    if (jid_combo->count() > pos) {
        jid_combo->setItemText(pos, text);
        jid_combo->setItemData(pos, JIDUtil::toString(jid, true));
        jid_combo->setItemIcon(pos, icon);
    } else {
        jid_combo->addItem(icon, text, JIDUtil::toString(jid, true));
    }
}

void PsiChatDlg::doSwitchJidMode()
{
    autoSelectContact_ = !autoSelectContact_;
    // Selecting a particular resource in the combo remains temporary.
    if (!isRoomOccupantChat() && directRosterContact())
        account()->contactSettings()->setAutoJid(jid().bare(), autoSelectContact_, defaultAutoJid());
    updateAutojidIcon();
    if (autoSelectContact_) {
        const QList<UserListItem *> ul         = account()->findRelevant(jid().bare());
        UserStatus                  userStatus = userStatusFor(jid(), ul, false);
        updateJidWidget(ul, userStatus.statusType, true);
        userStatus = userStatusFor(jid(), ul, false);
        contactUpdated(userStatus.userListItem, userStatus.statusType, userStatus.status);
    }
    updateCallAction();
}

#include "psichatdlg.moc"
