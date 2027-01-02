/*
 * historydlg.cpp
 * Copyright (C) 2001-2010  Justin Karneges, Michail Pishchagin, Piotr Okonski, Evgeny Khryukin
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

#include "historydlg.h"

#include "avatars.h"
#include "bookmarkmanager.h"
#include "historysync.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_discoinfotask.h"
#include "iris/xmpp_serverinfomanager.h"
#include "nativechathistory.h"
#include "nativechattheme.h"
#include "widgets/MamChatWidget.h"

#include "coloropt.h"
#include "common.h"
#include "filesharingmanager.h"
#include "fileutil.h"
#include "jidutil.h"
#include "messagefileshares.h"
#include "messageview.h"
#include "psiaccount.h"
#include "psicon.h"
#include "psicontact.h"
#include "psiiconset.h"
#include "psioptions.h"
#include "shortcutmanager.h"
#include "textutil.h"
#include "userlist.h"

#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QProgressDialog>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QPointer>
#include <QTimer>
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
#include <QTimeZone>
typedef QTimeZone TimeZomeEnum;
#else
typedef Qt::TimeSpec TimeZomeEnum;
#endif

#define SEARCH_PADDING_SIZE 20
#define DISPLAY_PAGE_SIZE 200

static const QString geometryOption = "options.ui.history.size";

static bool isProtocolRecord(const EDBItemPtr &item)
{
    if (item->protocolOnly())
        return true;
    if (item->event()->type() != PsiEvent::Message)
        return false;
    MessageView event(MessageView::System);
    auto        message = item->event().staticCast<MessageEvent>();
    return MessageView::protocolMessage(message->message(), message->originLocal(), event);
}

static QString getNext(QString *str)
{
    int n = 0;
    // skip leading spaces (but *do* return them later!)
    while (n < int(str->length()) && str->at(n).isSpace()) {
        ++n;
    }
    if (n == int(str->length())) {
        return QString();
    }
    // find end or next space
    while (n < int(str->length()) && !str->at(n).isSpace()) {
        ++n;
    }
    QString result = str->mid(0, n);
    *str           = str->mid(n);
    return result;
}

// wraps a string against a fixed width
static QStringList wrapString(const QString &str, int wid)
{
    QStringList lines;
    QString     cur;
    QString     tmp = str;
    // printf("parsing: [%s]\n", tmp.latin1());
    while (1) {
        QString word = getNext(&tmp);
        if (word == QString()) {
            lines += cur;
            break;
        }
        // printf("word:[%s]\n", word.latin1());
        if (!cur.isEmpty()) {
            if (int(cur.length()) + int(word.length()) > wid) {
                lines += cur;
                cur = "";
            }
        }
        if (cur.isEmpty()) {
            // trim the whitespace in front
            for (int n = 0; n < int(word.length()); ++n) {
                if (!word.at(n).isSpace()) {
                    if (n > 0) {
                        word = word.mid(n);
                    }
                    break;
                }
            }
        }
        cur += word;
    }
    return lines;
}

SearchProxy::SearchProxy(PsiCon *p, DisplayProxy *d) : QObject(nullptr), active(false)
{
    psi = p;
    dp  = d;
}

void SearchProxy::find(const QString &str, const QString &acc_id, const Jid &jid, int dir)
{
    if (!active || total_found == 0 || str != s_string || acc_id != acc_ || jid != jid_) {
        active    = true;
        s_string  = str;
        acc_      = acc_id;
        jid_      = jid;
        direction = dir;
        emit needRequest();
        reqType = ReqFind;
        getEDBHandle()->find(acc_id, str, jid, QDateTime(), EDB::Forward);
        return;
    }

    movePosition(dir);
    if (!dp->moveSearchCursor(dir, 1)) { // tries to move the search cursor into the history widget
        direction = dir;
        emit needRequest();
        reqType   = ReqPadding;
        int r_dir = (dir == EDB::Forward) ? EDB::Backward : EDB::Forward;
        getEDBHandle()->get(acc_id, jid, position.date, r_dir, 0, SEARCH_PADDING_SIZE);
    }
}

void SearchProxy::handleResult()
{
    EDBHandle *h = qobject_cast<EDBHandle *>(sender());
    if (!h)
        return;

    const EDBResult r = h->result();
    switch (reqType) {
    case ReqFind:
        handleFoundData(r);
        emit found(total_found);
        break;
    case ReqPadding:
        handlePadding(r);
        break;
    }
    delete h;
}

void SearchProxy::reset()
{
    for (auto *pending : findChildren<EDBHandle *>()) {
        pending->disconnect(this);
        pending->deleteLater();
    }
    active   = false;
    acc_     = "";
    jid_     = XMPP::Jid();
    s_string = "";
    map.clear();
    list.clear();
    total_found = 0;
    general_pos = 0;
}

EDBHandle *SearchProxy::getEDBHandle()
{
    EDBHandle *h = new EDBHandle(psi->edb());
    h->setParent(this);
    connect(h, SIGNAL(finished()), this, SLOT(handleResult()));
    return h;
}

void SearchProxy::movePosition(int dir)
{
    int idx = map.value(position.date.toSecsSinceEpoch(), -1);
    Q_ASSERT(idx >= 0 && idx < list.count());
    if (dir == EDB::Forward) {
        if (list.at(idx).num == position.num) {
            position.num = 1;
            if (idx == list.size() - 1) {
                position.date = list.at(0).date;
                general_pos   = 0;
            } else
                position.date = list.at(idx + 1).date;
        } else
            ++position.num;
        ++general_pos;
    } else {
        if (position.num == 1) {
            if (idx == 0) {
                general_pos = total_found + 1;
                position    = list.last();
            } else
                position = list.at(idx - 1);
        } else
            --position.num;
        --general_pos;
    }
}

int SearchProxy::invertSearchPosition(const Position &pos, int dir)
{
    int num = pos.num;
    if (dir == EDB::Backward) {
        int idx = map.value(pos.date.toSecsSinceEpoch(), -1);
        Q_ASSERT(idx >= 0 && idx < list.count());
        num = list.at(idx).num - pos.num + 1;
        Q_ASSERT(num > 0);
    }
    return num;
}

void SearchProxy::handleFoundData(const EDBResult &r)
{
    int cnt = r.count();
    if (cnt == 0) {
        reset();
        return;
    }

    total_found  = 0;
    position.num = 1;
    map.clear();
    list.clear();
    for (int i = 0; i < cnt; ++i) {
        EDBItemPtr        item = r.value(i);
        PsiEvent::Ptr     e(item->event());
        if (e->type() != PsiEvent::Message || isProtocolRecord(item))
            continue;
        MessageEvent::Ptr me = e.staticCast<MessageEvent>();
        int               m  = me->message().body().count(s_string, Qt::CaseInsensitive);
        if (!m)
            continue;
        Position          pos;
        pos.date = me->timeStamp();
        auto t   = pos.date.toSecsSinceEpoch();
        int  idx = map.value(t, -1);
        if (idx == -1) {
            pos.num = m;
            map.insert(t, list.size());
            list.append(pos);
        } else
            list[idx].num += m;
        total_found += m;
    }
    if (!total_found) {
        reset();
        return;
    }
    position = direction == EDB::Forward ? list.first() : list.last();
    position.num = 1;
    position.num = invertSearchPosition(position, direction);
    general_pos  = (direction == EDB::Forward) ? 1 : total_found;

    reqType   = ReqPadding;
    int r_dir = (direction == EDB::Forward) ? EDB::Backward : EDB::Forward;
    getEDBHandle()->get(acc_, jid_, position.date, r_dir, 0, SEARCH_PADDING_SIZE);
}

void SearchProxy::handlePadding(const EDBResult &r)
{
    int s_pos = invertSearchPosition(position, direction);

    int cnt = r.count();
    if (cnt == 0) {
        dp->displayWithSearchCursor(acc_, jid_, position.date, direction, s_string, s_pos);
        return;
    }

    EDBItemPtr    item = r.value(cnt - 1);
    PsiEvent::Ptr e(item->event());
    QDateTime     s_date = e->timeStamp();
    int           idx    = map.value(position.date.toSecsSinceEpoch());
    int           off    = (direction == EDB::Forward) ? -1 : 1;
    idx += off;
    while (idx >= 0 && idx < list.count()) {
        const Position &pos = list.at(idx);
        if ((direction == EDB::Forward) ? (pos.date < s_date) : (pos.date > s_date))
            break;
        s_pos += pos.num;
        idx += off;
    }
    dp->displayWithSearchCursor(acc_, jid_, s_date, direction, s_string, s_pos);
}

DisplayProxy::DisplayProxy(PsiCon *p, MamChatWidget *v) : QObject(nullptr), psi(p), viewWid(v) { }

void DisplayProxy::setRoom(bool room, const QString &ownNick)
{
    room_ = room;
    ownNick_ = ownNick;
}

void DisplayProxy::invalidate()
{
    for (auto *handle : findChildren<EDBHandle *>()) {
        handle->disconnect(this);
        handle->deleteLater();
    }
    can_backward = can_forward = false;
    viewWid->setHistoryExhausted(true);
    viewWid->setNewerHistoryExhausted(true);
    searchString_.clear();
    pendingSearchMatches_ = 0;
    restartSearch_ = true;
    viewWid->setHistoryLoading(false);
    viewWid->stopHistoryFill();
}

void DisplayProxy::begin(const QString &acc, const Jid &jid, const QDateTime &date, int direction)
{
    invalidate();
    acc_ = acc;
    jid_ = jid;
    anchor_ = date;
    olderOffset_ = newerOffset_ = 0;
    emptyPagesLeft_ = 4;
    can_backward = date.isValid() || direction == EDB::Backward;
    can_forward = date.isValid() || direction == EDB::Forward;
    viewWid->clearMessages();
}

void DisplayProxy::displayLatest(const QString &acc, const Jid &jid)
{
    begin(acc, jid, {}, EDB::Backward);
    request(EDB::Backward);
}

void DisplayProxy::displayFromDate(const QString &acc, const Jid &jid, const QDateTime date)
{
    begin(acc, jid, date, EDB::Forward);
    request(EDB::Forward);
}

void DisplayProxy::displayNext()
{
    emptyPagesLeft_ = 4;
    request(EDB::Forward);
}

void DisplayProxy::displayPrevious()
{
    emptyPagesLeft_ = 4;
    request(EDB::Backward);
}

void DisplayProxy::request(int direction)
{
    const bool backwards = direction == EDB::Backward;
    if (!(backwards ? can_backward : can_forward)) {
        viewWid->stopHistoryFill();
        emit updated();
        return;
    }
    auto *handle = new EDBHandle(psi->edb());
    handle->setParent(this);
    viewWid->setHistoryLoading(true);
    connect(handle, &EDBHandle::finished, this, [this, handle, backwards, direction] {
        const auto rows = handle->result();
        const int previousCount = viewWid->messageCount();
        const bool first = previousCount == 0;
        if (backwards) {
            olderOffset_ += rows.size();
            can_backward = rows.size() == DISPLAY_PAGE_SIZE;
        } else {
            newerOffset_ += rows.size();
            can_forward = rows.size() == DISPLAY_PAGE_SIZE;
        }
        displayResult(rows, direction);
        if (first && !backwards && viewWid->messageCount())
            viewWid->scrollToIndex(0, Mattermost::LongListWidget::Alignment::Top);
        if (!pendingSearchMatches_ && previousCount == viewWid->messageCount() && emptyPagesLeft_ > 0) {
            --emptyPagesLeft_;
            if ((backwards ? can_backward : can_forward) && emptyPagesLeft_ > 0) {
                handle->deleteLater();
                request(direction);
                return;
            }
            // A date after the newest event should still show the nearest
            // available history, just as with an exhausted forward MAM query.
            if (!backwards && !can_forward && can_backward && first) {
                emptyPagesLeft_ = 4;
                handle->deleteLater();
                request(EDB::Backward);
                return;
            }
        }
        if (pendingSearchMatches_) {
            const int matches = pendingSearchMatches_;
            pendingSearchMatches_ = 0;
            moveSearchCursor(direction, matches);
        }
        viewWid->setHistoryLoading(false);
        viewWid->setHistoryExhausted(!can_backward);
        viewWid->setNewerHistoryExhausted(!can_forward);
        viewWid->stopHistoryFill();
        handle->deleteLater();
        emit updated();
    });
    handle->get(acc_, jid_, anchor_, direction, backwards ? olderOffset_ : newerOffset_, DISPLAY_PAGE_SIZE);
}

bool DisplayProxy::moveSearchCursor(int dir, int n)
{
    if (n <= 0 || searchString_.isEmpty())
        return false;
    for (int i = 0; i < n; ++i) {
        const bool restart = restartSearch_;
        restartSearch_ = false;
        if (!viewWid->findText(searchString_, dir == EDB::Backward, false, restart, true, false))
            return false;
    }
    emit searchCursorMoved();
    return true;
}

void DisplayProxy::displayWithSearchCursor(const QString &acc, const Jid &jid, QDateTime start, int dir,
                                           const QString &text, int num)
{
    if (dir == EDB::Backward && start.isValid())
        start = start.addSecs(1);
    begin(acc, jid, start, dir);
    searchString_ = text;
    pendingSearchMatches_ = num;
    request(dir);
}

void DisplayProxy::displayResult(const EDBResult &rows, int dir)
{
    QList<QPair<QString, MessageView>> page;
    auto project = [&](const EDBItemPtr &item) {
        const auto event = item->event();
        if (event->type() != PsiEvent::Message)
            return;
        const auto me = event.staticCast<MessageEvent>();
        const auto message = me->message();
        auto *pa = event->account();
        if (!pa && !acc_.isEmpty())
            pa = psi->contactList()->getAccount(acc_);
        const bool aggregate = jid_.isEmpty();
        const bool room = aggregate ? message.type() == Message::Type::Groupchat : room_;
        // Legacy EDB rows stored only the peer, decoded into from() in both directions.
        const auto remote = me->originLocal() && !message.to().isEmpty() ? message.to() : message.from();
        const Jid peer = aggregate ? remote.withResource({}) : jid_;
        auto view = nativeLocalHistoryMessage(item, pa, peer, room, room ? ownNick_ : pa ? pa->nick() : QString(),
                                              [this, pa, peer](bool local) {
                                                  return local ? (pa ? pa->nick() : tr("Me")) : getNick(pa, peer);
                                              }, false);
        if (!view)
            return;
        if (aggregate) {
            // IDs and protocol events are scoped to a conversation, not the
            // mixed local result set. Use the global durable EDB row ID only.
            if (view->type() != MessageView::Message && view->type() != MessageView::Subject)
                return;
            view->setArchiveId({});
            view->setMessageId({});
            view->setReplaceId({});
            view->setReactionTargetId({});
            view->setRetractionTargetId({});
            view->setReply({});
            const QString accountName = pa ? pa->name() : tr("Archived account");
            view->setNick(QStringLiteral("%1 [%2 / %3]").arg(view->nick(), peer.full(), accountName));
            view->setUserId(accountName + QLatin1Char('|') + peer.full() + QLatin1Char('|') + view->userId());
        }
        view->setMarkable(false);
        const QString key = view->archiveId().isEmpty()
            ? QStringLiteral("local:") + item->id() : view->archiveId();
        page.append(qMakePair(key, *view));
    };
    if (dir == EDB::Forward) {
        for (const auto &item : rows)
            project(item);
    } else {
        for (auto it = rows.crbegin(); it != rows.crend(); ++it)
            project(*it);
    }
    viewWid->prependArchivePage(page);
}

QString DisplayProxy::getNick(PsiAccount *pa, const Jid &jid) const
{
    if (pa) {
        auto *u = pa->findFirstRelevant(jid);
        if (u && !u->name().trimmed().isEmpty())
            return u->name().trimmed();
    }
    return jid.resource().isEmpty() ? jid.bare() : jid.resource();
}

class HistoryDlg::Private {
public:
    QAction *chat = nullptr, *exportLocal = nullptr, *deleteLocal = nullptr;
    Jid jid;
    QPointer<PsiAccount> pa;
    PsiCon *psi = nullptr;
    QString accountId;
    bool room = false;
    QString ownNick;
    QMetaObject::Connection disconnectConnection, accountDestroyedConnection;
    QPointer<XMPP::DiscoInfoTask> disco;
    QPointer<HistorySync> serverTask;
    XMPP::Features features;
    bool featuresKnown = false;
    QString serverTerm, olderCursor, newerCursor, contextAnchor;
    QString savedTerm;
    QDateTime serverDate, savedDate, calendarAnchor;
    int emptyPagesLeft = 0;
    bool continueBackwards = true;
    bool olderDone = true, newerDone = true;
    bool serverContext = false;
    bool unavailable = false;
    QSet<QString> visitedOlder, visitedNewer;
};

HistoryDlg::HistoryDlg(const Jid &jid, PsiAccount *pa) :
    AdvancedWidget<QDialog>(nullptr, Qt::Window), lastFocus(nullptr)
{
    ui_.setupUi(this);
    setAttribute(Qt::WA_DeleteOnClose);
    setModal(false);
    d      = new Private;
    d->psi = pa->psi();
    d->jid = jid;
    d->pa  = pa;
    d->accountId = pa->id();
    pa->dialogRegister(this, d->jid);

    ui_.msgLog->setHistoryBrowserMode(true);
    configureNativeChat(ui_.msgLog, pa, false);
    ui_.archiveMode->addItem(tr("Local history"));
    ui_.archiveMode->addItem(tr("Server archive"));
    ui_.archiveMode->addItem(tr("Scan server archive"));
    ui_.archiveMode->setToolTip(tr("Server archive uses advertised full-text search when available. "
                                  "Scan reads bounded MAM pages and matches readable messages locally."));
    ui_.searchResult->setTextFormat(Qt::PlainText);
    ui_.searchResult->setWordWrap(true);
    ui_.buttonCancel->hide();
    ui_.buttonContinue->hide();
    ui_.buttonBackToResults->hide();
    ui_.progressBar->hide();
    displayProxy = new DisplayProxy(pa->psi(), ui_.msgLog);
    searchProxy  = new SearchProxy(pa->psi(), displayProxy);
    connect(displayProxy, SIGNAL(updated()), this, SLOT(viewUpdated()));
    connect(displayProxy, SIGNAL(searchCursorMoved()), this, SLOT(updateSearchHint()));
    connect(searchProxy, SIGNAL(found(int)), this, SLOT(showFoundResult(int)));
    connect(searchProxy, SIGNAL(needRequest()), this, SLOT(startRequest()));

    ui_.contactPane->setMinimumWidth(ui_.calendar->minimumSizeHint().width());
    ui_.historySplitter->setStretchFactor(0, 0);
    ui_.historySplitter->setStretchFactor(1, 1);

#ifndef Q_OS_MACOS
    setWindowIcon(IconsetFactory::icon("psi/history").icon());
#endif
    ui_.tbFindBackward->setIcon(IconsetFactory::icon("psi/arrowUp").icon());
    ui_.tbFindForward->setIcon(IconsetFactory::icon("psi/arrowDown").icon());

    ui_.msgLog->setFont(fontForOption("options.ui.look.font.chat"));
    ui_.contactList->setFont(fontForOption("options.ui.look.font.contactlist"));

    ui_.calendar->setFirstDayOfWeek(QLocale().firstDayOfWeek());

    connect(ui_.searchField, SIGNAL(returnPressed()), SLOT(findMessages()));
    connect(ui_.searchField, &QLineEdit::textChanged, this, &HistoryDlg::highlightBlocks);
    connect(ui_.msgLog, &MamChatWidget::deleteHistoryMessagesRequested, this, &HistoryDlg::deleteLocalMessages);
    connect(ui_.archiveMode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
        ui_.msgLog->setLocalDeletionEnabled(canDeleteLocalMessages());
        searchProxy->invalidate();
        displayProxy->invalidate();
        cancelServerRequest();
        if (serverMode())
            beginServerHistory(ui_.searchField->text().trimmed(), d->calendarAnchor);
        else if (d->calendarAnchor.isValid())
            getDate();
        else
            getLatest();
    });
    connect(ui_.buttonCancel, &QPushButton::clicked, this, [this] {
        cancelServerRequest();
        d->olderDone = d->newerDone = true;
        updateServerStatus(tr("Request cancelled"));
    });
    connect(ui_.msgLog, &MamChatWidget::olderMessagesRequested, this, &HistoryDlg::getPrevious);
    connect(ui_.msgLog, &MamChatWidget::historyContextRequested, this, &HistoryDlg::showServerContext);
    connect(ui_.msgLog, &MamChatWidget::newerMessagesRequested, this, &HistoryDlg::getNext);
    connect(ui_.buttonContinue, &QPushButton::clicked, this, [this] {
        d->emptyPagesLeft = 4;
        requestServerPage(d->continueBackwards);
    });
    connect(ui_.buttonRefresh, SIGNAL(released()), SLOT(refresh()));
    connect(ui_.contactList, SIGNAL(clicked(QModelIndex)), SLOT(openSelectedContact()));
    connect(ui_.tbFindBackward, SIGNAL(clicked()), SLOT(findMessages()));
    connect(ui_.tbFindForward, SIGNAL(clicked()), SLOT(findMessages()));
    connect(ui_.buttonBackToResults, &QPushButton::clicked, this, [this] {
        beginServerHistory(d->savedTerm, d->savedDate);
    });
    connect(ui_.calendar, SIGNAL(selectionChanged()), SLOT(getDate()));
    // A click on the already selected day does not emit selectionChanged.
    connect(ui_.calendar, &QCalendarWidget::clicked, this, [this](const QDate &date) {
        if (!d->calendarAnchor.isValid() || d->calendarAnchor.date() != date)
            getDate();
    });
    connect(pa, SIGNAL(removedContact(PsiContact *)), SLOT(removedContact(PsiContact *)));

    connect(d->psi->edb(), &EDB::localMessagesDeleted, this,
            [this](const QString &account, const QString &peer, const HistoryArchive::LocalDeletionResult &) {
                if ((!getCurrentAccountId().isEmpty() && getCurrentAccountId() != account)
                    || (!d->jid.isEmpty() && d->jid.bare() != peer))
                    return;
                searchProxy->invalidate();
                displayProxy->invalidate();
                cancelServerRequest();
                ui_.msgLog->clearMessages();
                ui_.searchResult->clear();
                if (serverMode()) {
                    d->olderDone = d->newerDone = true;
                    updateServerStatus(tr("Local history changed. Refresh to search again."));
                } else
                    refresh();
            });

    listAccounts();

    ui_.contactList->installEventFilter(this);
    _contactListModel            = new HistoryContactListModel(this);
    QSortFilterProxyModel *proxy = new HistoryContactListProxyModel(this);
    proxy->setSourceModel(_contactListModel);
    ui_.contactList->setModel(proxy);
    {
        int f = d->psi->edb()->features();
        _contactListModel->displayPrivateContacts((f & EDB::PrivateContacts) != 0);
        _contactListModel->displayAllContacts((f & EDB::AllContacts) != 0);
    }
    _contactListModel->updateContacts(pa->psi(), getCurrentAccountId());
    if (selectContact(d->pa->id(), d->jid))
        openSelectedContact();
    else {
        if (jid.isEmpty())
            selectDefaultContact();
        if (ui_.contactList->currentIndex().isValid())
            openSelectedContact();
        else {
            d->room = pa->groupchats().contains(jid.bare())
                || (pa->bookmarkManager() && pa->bookmarkManager()->isBookmarked(jid));
            setWindowTitle(jid.full());
            configureScope();
            getLatest();
        }
    }
    connect(proxy, SIGNAL(layoutChanged()), ui_.contactList, SLOT(expandAll()));

    ui_.contactFilterEdit->setVisible(false);
    ui_.contactFilterEdit->installEventFilter(this);
    connect(ui_.contactFilterEdit, SIGNAL(textChanged(QString)), proxy, SLOT(setFilterFixedString(QString)));

    setGeometryOptionPath(geometryOption);
    const auto widthOption = QStringLiteral("options.ui.history.contact-list-width");
    const int preferred = PsiOptions::instance()->getOption(widthOption, 220).toInt();
    const int left = qMax(ui_.contactPane->minimumWidth(), preferred);
    ui_.historySplitter->setSizes({ left, qMax(1, width() - left) });
    connect(ui_.historySplitter, &QSplitter::splitterMoved, this, [this, widthOption] {
        PsiOptions::instance()->setOption(widthOption, ui_.contactPane->width());
    });
    setShortcuts();
}

void HistoryDlg::openRoomArchive(PsiAccount *account, const Jid &room)
{
    if (!account->bookmarkManager()->isBookmarked(room))
        return;
    auto *window = account->findDialog<HistoryDlg *>(room);
    // The user may have navigated elsewhere in an existing history window.
    if (!window || window->d->pa != account || window->d->jid.bare() != room.bare())
        window = new HistoryDlg(room, account);
    if (window->d->pa != account || window->d->jid.bare() != room.bare()) {
        window->deleteLater();
        return;
    }
    if (!window->d->room) {
        window->d->room = true;
        window->configureScope();
    }
    window->ui_.archiveMode->setCurrentIndex(1);
    window->show();
    window->raise();
    window->activateWindow();
}

HistoryDlg::~HistoryDlg()
{
    cancelServerRequest();
    delete searchProxy;
    delete displayProxy;
    ui_.msgLog->setAvatarResolver({});
    delete d;
}

bool HistoryDlg::eventFilter(QObject *obj, QEvent *e)
{
    if (e->type() == QEvent::ContextMenu) {
        if (obj == ui_.contactList) {
            e->accept();
            QTimer::singleShot(0, this, SLOT(doMenu()));
            return true;
        }
    } else if (e->type() == QEvent::KeyPress) {
        QKeyEvent *ke = static_cast<QKeyEvent *>(e);
        if (ke->key() == Qt::Key_Escape) {
            if (obj == ui_.contactList || obj == ui_.contactFilterEdit) {
                setFilterModeEnabled(false);
                ui_.contactFilterEdit->setText("");
                const QString paId = ui_.accountsBox->itemData(ui_.accountsBox->currentIndex()).toString();
                selectContact(paId, d->jid);
                return true;
            }
        } else if (ke->key() == Qt::Key_Enter || ke->key() == Qt::Key_Return) {
            if (obj == ui_.contactFilterEdit) {
                ui_.contactList->setFocus();
                return true;
            }
            if (obj == ui_.contactList) {
                openSelectedContact();
                return true;
            }
        } else if (obj == ui_.contactList) {
            if ((ke->modifiers() & ~Qt::ShiftModifier) == 0) {
                QString text = ke->text();
                if (!text.isEmpty() && (text[0].isLetterOrNumber() || text[0].isPrint())) {
                    setFilterModeEnabled(true);
                    ui_.contactFilterEdit->setText(text);
                    return true;
                }
            }
        }
    }

    return QDialog::eventFilter(obj, e);
}

void HistoryDlg::setFilterModeEnabled(bool enable)
{
    ui_.contactFilterEdit->setVisible(enable);
    if (enable)
        ui_.contactFilterEdit->setFocus();
}

QFont HistoryDlg::fontForOption(const QString &option)
{
    QFont font;
    font.fromString(PsiOptions::instance()->getOption(option).toString());
    return font;
}

void HistoryDlg::changeAccount()
{
    const auto previousPeer = d->jid;
    ui_.contactFilterEdit->clear();
    resetWidgets();
    d->jid = Jid();
    d->room = false;
    const QString paId = ui_.accountsBox->itemData(ui_.accountsBox->currentIndex()).toString();
    d->accountId = paId;
    d->pa = paId.isEmpty() ? nullptr : d->psi->contactList()->getAccount(paId);
    contactListModel()->updateContacts(d->psi, paId);
    // Keep the selected peer when switching to a copy of an older profile.
    // Archived accounts have no roster, so their General group is empty.
    if (previousPeer.isEmpty() || !selectContact(paId, previousPeer)) {
        if (paId.isEmpty() || d->pa || !selectContact(QStringList { QStringLiteral("*all") }))
            selectDefaultContact();
    }
    openSelectedContact();
}

bool HistoryDlg::selectContact(const QString &accId, const Jid &jid)
{
    QStringList ids(accId + "|" + jid.full());
    if (!jid.resource().isEmpty())
        ids.append(accId + "|" + jid.bare());
    return selectContact(ids);
}

bool HistoryDlg::selectContact(const QStringList &ids)
{
    QAbstractItemModel *model      = ui_.contactList->model();
    QModelIndex         startIndex = model->index(0, 0);
    for (const QString &id : ids) {
        QModelIndexList ilist = model->match(startIndex, HistoryContactListModel::ItemIdRole, id, -1,
                                             Qt::MatchRecursive | Qt::MatchFixedString);
        if (ilist.count() > 0) {
            ui_.contactList->selectionModel()->setCurrentIndex(ilist.at(0), QItemSelectionModel::SelectCurrent);
            return true;
        }
    }
    return false;
}

void HistoryDlg::selectDefaultContact(const QModelIndex &prefer_parent, int prefer_row)
{
    QVector<QModelIndex> ilist;
    ilist.append(prefer_parent);
    ilist.append(ui_.contactList->model()->index(0, 0));
    for (const QModelIndex &parent : ilist) {
        if (parent.isValid()) {
            for (int i = 1; i <= 2; ++i) {
                QModelIndex index = ui_.contactList->model()->index(prefer_row, 0, parent);
                if (index.isValid()) {
                    ui_.contactList->selectionModel()->clearSelection();
                    ui_.contactList->selectionModel()->setCurrentIndex(index, QItemSelectionModel::SelectCurrent);
                    return;
                }
                prefer_row = 0;
            }
        }
    }
}

void HistoryDlg::saveFocus() { lastFocus = ui_.contactList->hasFocus() ? ui_.contactList : nullptr; }

void HistoryDlg::restoreFocus()
{
    if (!isActiveWindow())
        return;
    if (lastFocus)
        lastFocus->setFocus();
    else
        setFocus();
}

void HistoryDlg::resetWidgets()
{
    ui_.msgLog->setLocalDeletionEnabled(false);
    searchProxy->invalidate();
    displayProxy->invalidate();
    cancelServerRequest();
    d->featuresKnown = false;
    d->features = {};
    d->olderDone = d->newerDone = true;
    d->serverContext = false;
    d->calendarAnchor = {};
    ui_.msgLog->clearMessages();
    ui_.searchField->clear();
    ui_.searchResult->setVisible(false);
    ui_.searchResult->clear();
}

void HistoryDlg::listAccounts()
{
    if ((d->psi->edb()->features() & EDB::AllAccounts) != 0)
        ui_.accountsBox->addItem(IconsetFactory::icon("psi/account").icon(), tr("All accounts"), QVariant());
    if (d->psi) {
        for (PsiAccount *account : d->psi->contactList()->enabledAccounts())
            ui_.accountsBox->addItem(IconsetFactory::icon("psi/account").icon(), account->nameWithJid(),
                                     QVariant(account->id()));
    }
    // Imported databases can refer to an account UUID that no longer
    // exists. Keep it strictly separate from any replacement account.
    for (const auto &id : d->psi->edb()->historyAccountIds()) {
        if (ui_.accountsBox->findData(id) >= 0)
            continue;
        auto *account = d->psi->contactList()->getAccount(id);
        ui_.accountsBox->addItem(account ? account->nameWithJid() : tr("Archived account %1").arg(id), id);
    }
    // select active account
    ui_.accountsBox->setCurrentIndex(ui_.accountsBox->findData(getCurrentAccountId()));
    // connect signal after the list is populated to prevent execution in the middle of the loop
    connect(ui_.accountsBox, qOverload<int>(&QComboBox::currentIndexChanged), this, &HistoryDlg::changeAccount);
}

void HistoryDlg::openSelectedContact()
{
    setFilterModeEnabled(false);
    ui_.contactFilterEdit->setText("");
    QModelIndex index = ui_.contactList->selectionModel()->currentIndex();
    if (index.isValid() && index.data(HistoryContactListModel::ItemTypeRole) != HistoryContactListModel::Group) {
        QString id = ui_.contactList->model()->data(index, HistoryContactListModel::ItemIdRole).toString();
        if (!id.isEmpty()) {
            resetWidgets();
            QString sTitle;
            if (id != "*all") {
                d->accountId = id.section('|', 0, 0);
                d->pa = d->psi->contactList()->getAccount(d->accountId);
                d->jid = XMPP::Jid(id.section('|', 1));
                d->room = index.parent().data(HistoryContactListModel::ItemIdRole).toString()
                    == QLatin1String("group-chats");
                UserListItem *u = currentUserListItem();
                if (u)
                    sTitle = u->name() + " (" + u->jid().full() + ")";
                else
                    sTitle = d->jid.full();
            } else {
                d->pa = nullptr;
                d->jid = Jid();
                d->room = false;
                QString paId = ui_.accountsBox->itemData(ui_.accountsBox->currentIndex()).toString();
                d->accountId = paId;
                if (!paId.isEmpty())
                    d->pa = d->psi->contactList()->getAccount(paId);
                sTitle = tr("All contacts");
            }
            setWindowTitle(sTitle);
            configureScope();
            getLatest();
        }
        ui_.contactList->scrollTo(index);
    }
}

void HistoryDlg::highlightBlocks()
{
    ui_.msgLog->clearTextSearch();
    if (!serverMode()) {
        searchProxy->invalidate();
        ui_.searchResult->clear();
        ui_.searchResult->hide();
    }
}

void HistoryDlg::findMessages()
{
    const QString str = ui_.searchField->text().trimmed();
    const bool backwards = sender() == ui_.tbFindBackward;
    if (!serverMode() && ui_.busy->isActive())
        return;
    if (serverMode()) {
        if (d->serverContext || str != d->serverTerm) {
            beginServerHistory(str, d->calendarAnchor);
            return;
        }
        if (!str.isEmpty())
            ui_.msgLog->findText(str, backwards);
        return;
    }
    if (str.isEmpty())
        return;
    searchProxy->find(str, getCurrentAccountId(), d->jid, backwards ? EDB::Backward : EDB::Forward);
}

void HistoryDlg::removeHistory()
{
    const auto account = getCurrentAccountId();
    const auto jid = d->jid;
    const int res = QMessageBox::question(
        this, tr("Remove history"),
        tr("Delete the entire local history for <b>%1</b>?").arg(jid.full().toHtmlEscaped()),
        QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel);
    const auto selected = ui_.contactList->currentIndex().data(HistoryContactListModel::ItemIdRole).toString();
    if (res == QMessageBox::Ok && d->pa && account == getCurrentAccountId() && jid == d->jid
        && selected == account + '|' + jid.full()) {
        getEDBHandle()->erase(getCurrentAccountId(), d->jid);
        QModelIndex i_index = ui_.contactList->selectionModel()->currentIndex();
        QModelIndex p_index = i_index.parent();
        QString     p_id    = p_index.data(HistoryContactListModel::ItemIdRole).toString();
        if (p_id == "not-in-list" || p_id == "conf-private") {
            ui_.contactList->model()->removeRow(i_index.row(), p_index);
            selectDefaultContact(p_index, i_index.row());
        }
        openSelectedContact();
    }
}

void HistoryDlg::openChat()
{
    if (d->pa && !d->jid.isEmpty() && !d->room && d->jid.resource().isEmpty())
        d->pa->actionOpenChat2(d->jid);
}

void HistoryDlg::exportHistory()
{
    QString       them;
    UserListItem *u = currentUserListItem();
    if (u)
        them = JIDUtil::nickOrJid(u->name(), u->jid().full());
    else
        them = d->jid.full();
    QString s     = (!them.isEmpty()) ? JIDUtil::encode(them).toLower() : "all_contacts";
    QString fname = FileUtil::getSaveFileName(this, tr("Export message history"), s + ".txt",
                                              tr("Text files (*.txt);;All files (*.*)"));
    if (fname.isEmpty())
        return;

    QFile f(fname);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QMessageBox::information(this, tr("Error"), tr("Error writing to file."));
        return;
    }
    QTextStream stream(&f);

    EDB *edb = d->pa ? d->pa->edb() : d->psi->edb();
    EDBHandle *h;
    int        start = 0;
    startRequest();
    QString paId = getCurrentAccountId();
    int     max  = 0;
    {
        quint64 edbCnt = d->psi->edb()->eventsCount(paId, d->jid);
        if (edbCnt > 1000) {
            max = int(edbCnt / 1000);
            if ((edbCnt % 1000) != 0)
                ++max;
            showProgress(max);
        }
    }
    PsiAccount *acc = nullptr;
    if ((d->psi->edb()->features() & EDB::SeparateAccounts) == 0) {
        Q_ASSERT(d->pa);
        acc = d->pa;
    }
    while (1) {
        h = new EDBHandle(edb);
        h->get(paId, d->jid, QDateTime(), EDB::Forward, start, 1000);
        while (h->busy()) {
            qApp->processEvents();
        }

        const EDBResult r   = h->result();
        int             cnt = r.count();

        // events are in forward order
        for (int i = 0; i < cnt; ++i) {
            EDBItemPtr    item = r.value(i);
            PsiEvent::Ptr e(item->event());
            if (isProtocolRecord(item))
                continue;
            QString       txt;

            QString ts = QLocale().toString(e->timeStamp(), QLocale::ShortFormat);

            QString nick;
            if (e->originLocal()) {
                if (acc)
                    nick = acc->nick();
                else if (e->account())
                    nick = e->account()->nick();
                else
                    nick = tr("Me");
            } else {
                if (!them.isEmpty())
                    nick = them;
                else
                    nick = e->from().full();
            }

            if (e->type() == PsiEvent::Message) {
                MessageEvent::Ptr me = e.staticCast<MessageEvent>();
                stream << QString("[%1] <%2>: ").arg(ts, nick) /* << endl*/;
                QStringList lines = me->message().body().split('\n', Qt::KeepEmptyParts);
                for (const QString &str : std::as_const(lines)) {
                    QStringList sub = wrapString(str, 72);
                    for (const QString &str2 : std::as_const(sub)) {
                        txt += str2 + "\n" + QString("    ");
                    }
                }
            } else {
                continue;
            }
            stream << txt << Qt::endl;
        }
        delete h;

        if (max > 0)
            incrementProgress();

        // done!
        if (cnt == 0)
            break;

        start += 1000;
    }
    f.close();
    stopRequest();
}

bool HistoryDlg::updateContactActions()
{
    const auto index = ui_.contactList->currentIndex();
    const int type = index.data(HistoryContactListModel::ItemTypeRole).toInt();
    const auto id = index.data(HistoryContactListModel::ItemIdRole).toString();
    const auto account = id.section('|', 0, 0);
    const Jid jid(id.section('|', 1));
    const bool contact = (type == HistoryContactListModel::RosterContact
                          || type == HistoryContactListModel::NotInRosterContact) && !jid.isEmpty();
    const bool known = contact && !account.isEmpty() && d->psi->contactList()->getAccount(account);
    const bool room = index.parent().data(HistoryContactListModel::ItemIdRole).toString() == QLatin1String("group-chats");
    d->chat->setEnabled(known && !room && jid.resource().isEmpty());
    d->deleteLocal->setEnabled(known);
    d->exportLocal->setEnabled(contact && (known || (d->psi->edb()->features() & EDB::AllAccounts)));
    return contact;
}

void HistoryDlg::doMenu()
{
    if (!updateContactActions())
        return;
    QMenu menu(this);
    menu.addActions({ d->chat, d->exportLocal, d->deleteLocal });
    menu.exec(QCursor::pos());
}

void HistoryDlg::edbFinished()
{
    stopRequest();

    EDBHandle *h = qobject_cast<EDBHandle *>(sender());
    delete h;
}

void HistoryDlg::setButtons()
{
    const bool remote = serverMode();
    const bool busy = d->serverTask || d->disco;
    ui_.buttonBackToResults->setVisible(remote && d->serverContext);
    ui_.buttonBackToResults->setEnabled(!busy);
    ui_.buttonCancel->setVisible(remote && busy);
    ui_.buttonContinue->setVisible(remote && !busy && !d->emptyPagesLeft
        && !(d->continueBackwards ? d->olderDone : d->newerDone));
    ui_.msgLog->setHistoryContextEnabled(remote && !d->serverContext && !d->serverTerm.isEmpty());
}

bool HistoryDlg::canDeleteLocalMessages() const
{
    return !serverMode() && !d->room && !d->jid.isEmpty() && d->jid.resource().isEmpty() && d->pa
        && d->pa->id() == getCurrentAccountId() && (d->pa->edb()->features() & EDB::LocalDeletion);
}

void HistoryDlg::deleteLocalMessages(const QList<qint64> &ids)
{
    if (!canDeleteLocalMessages() || ids.isEmpty())
        return;
    const HistoryArchive::Key key { d->pa->id(), d->pa->jid().bare(), d->jid.bare(), false };
    const auto answer = QMessageBox::question(
        this, tr("Delete locally"),
        tr("Delete %n selected message(s) from this device? The server archive and cached files will be kept.",
           nullptr, ids.size()), QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer != QMessageBox::Ok || !canDeleteLocalMessages() || key.account != d->pa->id()
        || key.archive != d->pa->jid().bare() || key.peer != d->jid.bare())
        return;
    // The normal localMessagesDeleted notification refreshes this view after commit.
    d->pa->edb()->requestDeleteLocalMessages(key, ids, this, [this, key](bool ok) {
        if (!ok && getCurrentAccountId() == key.account && d->jid.bare() == key.peer)
            QMessageBox::warning(this, tr("Delete locally"), tr("Could not delete the selected messages. Refresh history and try again."));
    });
}

bool HistoryDlg::serverMode() const { return ui_.archiveMode->currentIndex() != 0; }

bool HistoryDlg::canUseServer() const
{
    return d->pa && !d->jid.isEmpty() && d->jid.resource().isEmpty() && !d->pa->isServerless();
}

void HistoryDlg::configureScope()
{
    QObject::disconnect(d->disconnectConnection);
    QObject::disconnect(d->accountDestroyedConnection);
    d->featuresKnown = false;
    d->features = {};
    d->ownNick.clear();
    if (d->pa) {
        if (d->room) {
            d->ownNick = d->pa->client()->groupChatNick(d->jid.domain(), d->jid.node());
            if (d->ownNick.isEmpty() && d->pa->bookmarkManager()) {
                for (const auto &bookmark : d->pa->bookmarkManager()->conferences())
                    if (bookmark.jid().bare() == d->jid.bare()) {
                        d->ownNick = bookmark.nick();
                        break;
                    }
            }
        } else
            d->ownNick = d->pa->nick();
        d->disconnectConnection = connect(d->pa.data(), &PsiAccount::disconnected, this, [this] {
            cancelServerRequest();
            d->featuresKnown = false;
            if (serverMode())
                updateServerStatus(tr("Account is offline. Local history is still available."));
        });
        d->accountDestroyedConnection = connect(d->pa.data(), &QObject::destroyed, this, [this] {
            cancelServerRequest();
            d->pa.clear();
            ui_.msgLog->setLocalDeletionEnabled(false);
            ui_.msgLog->clearMessages();
            ui_.msgLog->setMediaOpener(nullptr);
            if (serverMode()) {
                const QSignalBlocker blocker(ui_.archiveMode);
                ui_.archiveMode->setCurrentIndex(0);
            }
            ui_.archiveMode->setEnabled(false);
            getLatest();
        });
    }
    displayProxy->setRoom(d->room, d->ownNick);
    ui_.msgLog->setGroupChat(d->room);
    ui_.msgLog->setMediaOpener(d->pa ? d->pa->fileSharingDeviceOpener() : nullptr);
    ui_.msgLog->setAvatarResolver([this](const MessageView &message) -> QPixmap {
        if (!d->pa || d->jid.isEmpty())
            return {};
        auto *avatars = d->pa->avatarFactory();
        if (d->room)
            return avatars->getMucAvatar(d->jid.withResource(message.nick()));
        if (message.isLocal())
            return avatars->getAvatar(d->pa->jid().withResource({}));
        return d->jid.resource().isEmpty() ? avatars->getAvatar(d->jid) : avatars->getMucAvatar(d->jid);
    }, [this] { return d->ownNick; });
    if (!canUseServer()) {
        const QSignalBlocker blocker(ui_.archiveMode);
        ui_.archiveMode->setCurrentIndex(0);
    }
    ui_.archiveMode->setEnabled(canUseServer());
    ui_.msgLog->setLocalDeletionEnabled(canDeleteLocalMessages());
}

void HistoryDlg::cancelServerRequest()
{
    if (d->disco) {
        auto *task = d->disco.data();
        d->disco.clear();
        task->disconnect(this);
        task->safeDelete();
    }
    if (d->serverTask) {
        auto *task = d->serverTask.data();
        d->serverTask.clear();
        task->safeDelete();
    }
    d->emptyPagesLeft = 0;
    ui_.msgLog->setHistoryLoading(false);
    ui_.msgLog->setHistoryExhausted(true);
    ui_.msgLog->setNewerHistoryExhausted(true);
    ui_.msgLog->stopHistoryFill();
    ui_.busy->stop();
    ui_.buttonCancel->hide();
}

void HistoryDlg::beginServerHistory(const QString &term, const QDateTime &date)
{
    searchProxy->invalidate();
    displayProxy->invalidate();
    cancelServerRequest();
    ui_.msgLog->clearMessages();
    d->serverTerm = term;
    d->serverDate = date;
    const bool backwards = !date.isValid();
    d->olderCursor.clear();
    d->newerCursor.clear();
    d->visitedOlder.clear();
    d->visitedNewer.clear();
    d->olderDone = false;
    d->newerDone = backwards;
    d->emptyPagesLeft = 4;
    d->serverContext = false;
    d->contextAnchor.clear();
    d->unavailable = false;
    requestServerPage(backwards);
}

void HistoryDlg::requestServerPage(bool backwards)
{
    if (!serverMode() || d->serverTask || d->disco) {
        ui_.msgLog->stopHistoryFill();
        return;
    }
    if (!canUseServer() || !d->pa->isConnected()) {
        ui_.msgLog->stopHistoryFill();
        updateServerStatus(tr("Server archive is unavailable while offline or for this selection."));
        return;
    }
    if (backwards ? d->olderDone : d->newerDone) {
        ui_.msgLog->stopHistoryFill();
        return;
    }
    ui_.msgLog->setHistoryLoading(true);
    ui_.busy->start();
    if (!d->featuresKnown) {
        // Account disco is already performed by Iris at login. Rooms need
        // their own disco result, never the service domain's capabilities.
        auto *info = d->pa->client()->serverInfoManager();
        if (!d->room && info->accountDiscovery() == XMPP::ServerInfoManager::AccountDiscovery::Succeeded) {
            d->features = info->accountFeatures();
            d->featuresKnown = true;
        } else {
            auto *task = new XMPP::DiscoInfoTask(d->pa->client()->rootTask());
            d->disco = task;
            task->setAllowCache(true);
            task->get(d->room ? Jid(d->jid.bare()) : Jid(d->pa->jid().bare()));
            connect(task, &XMPP::Task::finished, this, [this, task, backwards] {
                if (d->disco != task)
                    return;
                d->disco.clear();
                if (task->success()) {
                    d->features = task->item().features();
                    d->featuresKnown = true;
                }
                const QString error = task->success() ? QString() : task->statusString();
                task->deleteLater();
                if (!d->featuresKnown) {
                    cancelServerRequest();
                    updateServerStatus(tr("Could not discover archive capabilities: %1").arg(error));
                    return;
                }
                requestServerPage(backwards);
            });
            updateServerStatus();
            task->go();
            return;
        }
    }
    if (!d->features.test(QStringLiteral("urn:xmpp:mam:2"))) {
        cancelServerRequest();
        updateServerStatus(tr("This archive does not advertise MAM."));
        return;
    }
    HistorySync::Query query;
    query.mode = HistorySync::Query::Detached;
    query.backwards = backwards;
    query.cursor = backwards ? d->olderCursor : d->newerCursor;
    // Split at local midnight, with independent RSM cursors on both sides.
    // The one millisecond gap between inclusive bounds prevents duplication.
    if (d->serverDate.isValid() && !d->serverContext) {
        if (backwards)
            query.to = d->serverDate.addMSecs(-1);
        else
            query.from = d->serverDate;
    }
    query.archiveFeatures = d->features;
    if (!d->serverContext && ui_.archiveMode->currentIndex() == 1
        && d->features.test(QStringLiteral("urn:xmpp:fulltext:0")))
        query.fullText = d->serverTerm;
    const QString requestedCursor = query.cursor;
    const bool fulltext = !query.fullText.isEmpty();
    const QString term = d->serverContext ? QString() : d->serverTerm;
    auto *task = new HistorySync(d->pa.data(), query, d->jid.bare(), d->room, this);
    d->serverTask = task;
    connect(task, &HistorySync::finished, this, [this, task, backwards, requestedCursor, fulltext, term] {
        if (d->serverTask != task)
            return;
        d->serverTask.clear();
        const bool ok = task->success();
        QString error = ok ? QString() : task->statusString();
        int added = 0;
        if (ok && d->pa) {
            auto &cursor = backwards ? d->olderCursor : d->newerCursor;
            auto &visited = backwards ? d->visitedOlder : d->visitedNewer;
            auto &done = backwards ? d->olderDone : d->newerDone;
            const QString next = task->nextCursor();
            if (!requestedCursor.isEmpty())
                visited.insert(requestedCursor);
            if (!task->isComplete() && (next.isEmpty() || visited.contains(next))) {
                error = tr("Archive pagination did not advance");
                done = true;
            } else {
                cursor = next;
                done = task->isComplete();
            }
            d->unavailable |= task->hasUnavailablePlaintext();
            const auto page = nativeArchivePage(d->pa.data(), task, d->jid, d->room, d->ownNick,
                                                [this](bool local) {
                                                    auto *u = currentUserListItem();
                                                    return local ? d->ownNick : u ? u->name() : d->jid.bare();
                                                }, false);
            QList<QPair<QString, MessageView>> filtered;
            for (auto entry : page.messages) {
                if (!term.isEmpty()) {
                    if (entry.second.type() != MessageView::Message
                        && entry.second.type() != MessageView::Subject)
                        continue;
                    const auto resolved = task->resolvedMessage(entry.first);
                    const auto message = resolved.found ? resolved.message : task->message(entry.first);
                    if (entry.second.messageState().testFlag(MessageState::Retracted)
                        || entry.second.messageState().testFlag(MessageState::LocalDeleted)
                        || message.decryptionFailure() != Message::DecryptionFailure::None)
                        continue;
                    if (!fulltext && !message.body().contains(term, Qt::CaseInsensitive)
                        && !message.subject().contains(term, Qt::CaseInsensitive))
                        continue;
                }
                entry.second.setMarkable(false);
                filtered.append(entry);
            }
            const bool first = ui_.msgLog->messageCount() == 0;
            added = ui_.msgLog->prependArchivePage(filtered);
            if (first && !backwards && ui_.msgLog->messageCount())
                ui_.msgLog->scrollToIndex(0, Mattermost::LongListWidget::Alignment::Top);
            if (first && !term.isEmpty())
                ui_.msgLog->findText(term, backwards, false, true);
        }
        task->deleteLater();
        ui_.msgLog->setHistoryLoading(false);
        ui_.msgLog->setHistoryExhausted(d->olderDone);
        ui_.msgLog->setNewerHistoryExhausted(d->newerDone);
        ui_.msgLog->stopHistoryFill();
        ui_.busy->stop();
        // A gesture may traverse a bounded number of empty/protocol-only
        // pages. Never silently scan an entire remote archive.
        if (error.isEmpty() && !added && d->emptyPagesLeft > 0) {
            --d->emptyPagesLeft;
            if (!(backwards ? d->olderDone : d->newerDone) && d->emptyPagesLeft > 0) {
                requestServerPage(backwards);
                return;
            }
            if (!backwards && d->newerDone && !d->olderDone && !ui_.msgLog->messageCount()) {
                d->emptyPagesLeft = 4;
                requestServerPage(true);
                return;
            }
        }
        d->continueBackwards = backwards;
        if (added || (backwards ? d->olderDone : d->newerDone))
            d->emptyPagesLeft = 4;
        else
            d->emptyPagesLeft = 0;
        updateServerStatus(error);
    });
    updateServerStatus();
    task->go();
}

void HistoryDlg::updateServerStatus(const QString &error)
{
    QStringList status;
    if (!error.isEmpty())
        status << error;
    else if (d->disco || d->serverTask)
        status << tr("Loading server archive…");
    else if (d->serverContext)
        status << tr("Message context");
    else if (!d->serverTerm.isEmpty())
        status << tr("%1 results loaded").arg(ui_.msgLog->messageCount());
    else
        status << tr("%1 messages loaded").arg(ui_.msgLog->messageCount());
    if (d->serverDate.isValid() && !d->serverContext)
        status << tr("Around %1.").arg(QLocale().toString(d->serverDate.toLocalTime().date(), QLocale::ShortFormat));
    if (!d->serverTerm.isEmpty() && !d->serverContext && d->featuresKnown) {
        const bool fulltext = ui_.archiveMode->currentIndex() == 1
            && d->features.test(QStringLiteral("urn:xmpp:fulltext:0"));
        status << (fulltext ? tr("Server full-text search cannot search encrypted message bodies.")
                            : tr("Matching readable messages locally, one bounded archive page at a time."));
    }
    if (d->unavailable)
        status << tr("Some encrypted messages have no available plaintext and were not searched.");
    if (!(d->disco || d->serverTask) && (!d->olderDone || !d->newerDone))
        status << (!d->emptyPagesLeft ? tr("No new visible messages in this batch. Scroll or continue scanning.")
                                      : tr("Scroll to load more."));
    else if (error.isEmpty() && !(d->disco || d->serverTask) && !d->serverTerm.isEmpty() && !d->serverContext)
        status << tr("End of this search.");
    ui_.searchResult->setText(status.join(QLatin1Char(' ')));
    ui_.searchResult->show();
    setButtons();
}

void HistoryDlg::showServerContext(const MessageView &message)
{
    if (!serverMode() || d->serverContext || d->serverTerm.isEmpty() || message.archiveId().isEmpty())
        return;
    // The context-menu signal may refer to a row owned by this widget.
    const auto anchor = message;
    cancelServerRequest();
    d->savedTerm = d->serverTerm;
    d->savedDate = d->serverDate;
    d->serverContext = true;
    d->contextAnchor = anchor.archiveId();
    d->olderCursor = d->newerCursor = d->contextAnchor;
    d->olderDone = d->newerDone = false;
    d->visitedOlder.clear();
    d->visitedNewer.clear();
    d->serverDate = {};
    d->emptyPagesLeft = 4;
    ui_.msgLog->clearMessages();
    ui_.msgLog->prependArchivePage({ qMakePair(anchor.archiveId(), anchor) });
    ui_.msgLog->scrollToArchiveMessage(anchor.archiveId());
    requestServerPage(true);
}

void HistoryDlg::refresh()
{
    const QSignalBlocker blocker(ui_.calendar);
    ui_.calendar->setSelectedDate(QDate::currentDate());
    ui_.searchField->clear();
    getLatest();
}

void HistoryDlg::getLatest()
{
    d->calendarAnchor = {};
    if (serverMode()) {
        ui_.searchField->clear();
        beginServerHistory({});
        return;
    }
    ui_.searchField->clear();
    searchProxy->invalidate();
    startRequest();
    displayProxy->displayLatest(getCurrentAccountId(), d->jid);
}

void HistoryDlg::getPrevious()
{
    if (serverMode()) {
        d->emptyPagesLeft = 4;
        requestServerPage(true);
        return;
    }
    if (ui_.busy->isActive()) {
        ui_.msgLog->stopHistoryFill();
        return;
    }
    searchProxy->invalidate();
    ui_.busy->start();
    displayProxy->displayPrevious();
}

void HistoryDlg::getNext()
{
    if (serverMode()) {
        d->emptyPagesLeft = 4;
        requestServerPage(false);
        return;
    }
    if (ui_.busy->isActive()) {
        ui_.msgLog->stopHistoryFill();
        return;
    }
    searchProxy->invalidate();
    ui_.busy->start();
    displayProxy->displayNext();
}

void HistoryDlg::getDate()
{
    const QDateTime ts = ui_.calendar->selectedDate().startOfDay();
    d->calendarAnchor = ts;
    if (serverMode()) {
        beginServerHistory(ui_.searchField->text().trimmed(), ts);
        return;
    }
    searchProxy->invalidate();
    startRequest();
    displayProxy->displayFromDate(getCurrentAccountId(), d->jid, ts);
}

void HistoryDlg::removedContact(PsiContact *pc)
{
    Q_UNUSED(pc);

    QString     cid;
    QModelIndex index = ui_.contactList->selectionModel()->currentIndex();
    if (index.isValid())
        cid = ui_.contactList->model()->data(index, HistoryContactListModel::ItemIdRole).toString();

    contactListModel()->updateContacts(d->psi, getCurrentAccountId());

    if (!cid.isEmpty() && !selectContact(QStringList(cid)))
        resetWidgets();
}

void HistoryDlg::viewUpdated()
{
    setButtons();
    if (!isEnabled())
        stopRequest();
    else
        ui_.busy->stop();
}

void HistoryDlg::showFoundResult(int rows)
{
    if (rows == 0)
        stopRequest();
    if (searchProxy->totalFound() == 0)
        updateSearchHint();
}

void HistoryDlg::updateSearchHint()
{
    int cnt = searchProxy->totalFound();
    if (cnt > 0)
        ui_.searchResult->setText(tr("%1 of %2 matches").arg(searchProxy->cursorPosition()).arg(cnt));
    else
        ui_.searchResult->setText(tr("No matches were found"));
    ui_.searchResult->setVisible(true);
}

UserListItem *HistoryDlg::currentUserListItem() const
{
    UserListItem *u = nullptr;
    if (d->pa && !d->jid.isEmpty())
        u = d->pa->findFirstRelevant(d->jid);
    return u;
}

void HistoryDlg::startRequest()
{
    if (!ui_.busy->isActive()) {
        ui_.busy->start();
    }
    saveFocus();
    setEnabled(false);
}

void HistoryDlg::stopRequest()
{
    if (ui_.busy->isActive()) {
        ui_.busy->stop();
    }
    ui_.progressBar->setVisible(false);
    setEnabled(true);
    restoreFocus();
}

void HistoryDlg::showProgress(int max)
{
    ui_.progressBar->setValue(0);
    ui_.progressBar->setMaximum(max);
    ui_.progressBar->setVisible(true);
}

void HistoryDlg::incrementProgress() { ui_.progressBar->setValue(ui_.progressBar->value() + 1); }

EDBHandle *HistoryDlg::getEDBHandle()
{
    EDBHandle *h = new EDBHandle(d->psi->edb());
    connect(h, SIGNAL(finished()), SLOT(edbFinished()));
    return h;
}

QString HistoryDlg::getCurrentAccountId() const
{
    return d->accountId;
}

HistoryContactListModel *HistoryDlg::contactListModel() { return _contactListModel; }

void HistoryDlg::setShortcuts()
{
    QAction *act = new QAction(this);
    act->setShortcuts(ShortcutManager::instance()->shortcuts("history.find"));
    connect(act, SIGNAL(triggered(bool)), ui_.searchField, SLOT(setFocus()));
    connect(act, SIGNAL(triggered(bool)), ui_.searchField, SLOT(selectAll()));
    addAction(act);

    // Keep navigation local to the history pane. In live chats Ctrl+PgUp
    // and Ctrl+PgDown belong to tab switching. Use scrollbar actions so an
    // outward key at either boundary can request another archive page.
    const auto historyEdge = [log = ui_.msgLog](const QKeySequence &key, QAbstractSlider::SliderAction edge) {
        auto *action = new QAction(log);
        action->setShortcut(key);
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        log->addAction(action);
        connect(action, &QAction::triggered, log, [log, edge] { log->verticalScrollBar()->triggerAction(edge); });
    };
    historyEdge(QKeySequence(QStringLiteral("Ctrl+PgUp")), QAbstractSlider::SliderToMinimum);
    historyEdge(QKeySequence(QStringLiteral("Ctrl+PgDown")), QAbstractSlider::SliderToMaximum);

    auto contactAction = [this](const QString &icon, const QString &text, const QString &key, auto slot) {
        auto *action = new QAction(IconsetFactory::icon(icon).icon(), text, this);
        action->setShortcuts(ShortcutManager::instance()->shortcuts(key));
        action->setAutoRepeat(false);
        action->setShortcutVisibleInContextMenu(true);
        addAction(action);
        connect(action, &QAction::triggered, this, [this, action, slot] {
            if (!updateContactActions() || !action->isEnabled())
                return;
            // Moving the selection with the keyboard does not load its history.
            const auto id = ui_.contactList->currentIndex().data(HistoryContactListModel::ItemIdRole).toString();
            const auto matches = [this, &id] { return id == d->accountId + '|' + d->jid.full(); };
            if (!matches())
                openSelectedContact();
            if (matches())
                (this->*slot)();
        });
        return action;
    };
    d->chat = contactAction("psi/chat", tr("&Open chat"), "history.open-chat", &HistoryDlg::openChat);
    d->exportLocal = contactAction("psi/save", tr("&Export local history"), "history.export", &HistoryDlg::exportHistory);
    d->deleteLocal = contactAction("psi/clearChat", tr("&Delete local history"), "history.delete",
                                   &HistoryDlg::removeHistory);
    connect(ui_.contactList->selectionModel(), &QItemSelectionModel::currentChanged, this,
            &HistoryDlg::updateContactActions);
    updateContactActions();
}
