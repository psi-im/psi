/*
 * psirosterwidget.cpp
 * Copyright (C) 2010  Yandex LLC (Michail Pishchagin)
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

#include "psirosterwidget.h"

#include "contactlistdragmodel.h"
#include "contactlistitem.h"
#include "contactlistmodel.h"
#include "contactlistproxymodel.h"
#include "debug.h"
#include "eventdb.h"
#ifdef MODELTEST
#include "modeltest.h"
#endif
#include "psiaccount.h"
#include "psicontact.h"
#include "psicontactlist.h"
#include "psicon.h"
#include "psicontactlistview.h"
#include "psifilteredcontactlistview.h"
#include "psioptions.h"
#include "widgets/actionlineedit.h"
#include "widgets/OverlayScrollBarManager.h"
#include "widgets/iconaction.h"

#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QMimeData>
#include <QRegularExpression>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QSet>
#include <QTimer>
#include <QLabel>
#include <QPointer>
#include <QVBoxLayout>

static const QString contactSortStyleOptionPath   = "options.ui.contactlist.contact-sort-style";
static const QString showOfflineOptionPath        = "options.ui.contactlist.show.offline-contacts";
static const QString showAwayOptionPath           = "options.ui.contactlist.show.away-contacts";
static const QString showBusyOptionPath           = "options.ui.contactlist.show.busy-contacts";
static const QString showHiddenOptionPath         = "options.ui.contactlist.show.hidden-contacts-group";
static const QString showAgentsOptionPath         = "options.ui.contactlist.show.agent-contacts";
static const QString showSelfOptionPath           = "options.ui.contactlist.show.self-contact";
static const QString showStatusMessagesOptionPath = "options.ui.contactlist.status-messages.show";
static const QString allowAutoResizeOptionPath    = "options.ui.contactlist.automatically-resize-roster";
static const QString pendingFirstOptionPath      = "options.ui.contactlist.pending-events-first";
static const QString enableGroupsOptionPath       = "options.ui.contactlist.enable-groups";

//----------------------------------------------------------------------------
// PsiRosterFilterProxyModel
//----------------------------------------------------------------------------

class PsiRosterFilterProxyModel : public QSortFilterProxyModel {
    Q_OBJECT
public:
    PsiRosterFilterProxyModel(QObject *parent) : QSortFilterProxyModel(parent)
    {
        sort(0, Qt::AscendingOrder);
        setFilterCaseSensitivity(Qt::CaseInsensitive);
        setSortLocaleAware(true);
    }

protected:
    // reimplemented
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
    {
        QModelIndex index = sourceModel()->index(sourceRow, 0, sourceParent);

        QStringList data;
        if (index.isValid()) {
            // TODO: also check for vCard value
            data << index.data(Qt::DisplayRole).toString() << index.data(ContactListModel::JidRole).toString();
        }

        for (const QString &str : std::as_const(data)) {
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
            if (str.contains(filterRegExp()))
#else
            if (str.contains(filterRegularExpression()))
#endif
                return true;
        }

        return false;
    }

    // reimplemented
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const
    {
        ContactListItem *item1 = static_cast<ContactListItem *>(left.internalPointer());
        ContactListItem *item2 = static_cast<ContactListItem *>(right.internalPointer());
        if (!item1 || !item2)
            return false;
        return item1->lessThan(item2);
    }
};

//----------------------------------------------------------------------------
// PsiRosterWidget
//----------------------------------------------------------------------------

namespace {
class ActivityRosterModel final : public ContactListProxyModel {
public:
    ActivityRosterModel(PsiContactList *contacts, QObject *parent) : ContactListProxyModel(parent)
    {
        auto *flat = new ContactListDragModel(contacts, this);
        flat->invalidateLayout();
        setSourceModel(flat);
        refresh_.setSingleShot(true);
        connect(&refresh_, &QTimer::timeout, this, [this] { reload(); });
        auto bind = [this](EDB *db) {
            db_ = db;
            connect(db, &EDB::recentChatsChanged, this, [this] {
                // Coalesce bursts without postponing updates indefinitely.
                if (active_ && !refresh_.isActive())
                    refresh_.start(750);
            });
            if (active_)
                reload();
        };
        auto *psi = contacts->psi();
        if (psi->edb())
            bind(psi->edb());
        else
            connect(psi, &PsiCon::historyReady, this, [psi, bind] { bind(psi->edb()); });
    }

    void setActive(bool active)
    {
        active_ = active;
        if (active)
            reload();
        else
            refresh_.stop();
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override
    {
        auto *contact = contactAt(sourceModel()->index(row, 0, parent));
        if (!contact || !contact->account() || !contact->account()->enabled())
            return false;
        if (contact->alerting())
            return true;
        if ((contact->isHidden() && !showHidden()) || (contact->isAgent() && !showTransports())
            || (contact->isSelf() && !showSelf()))
            return false;
        return chats_.contains(key(contact));
    }

    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override
    {
        auto *lhs = contactAt(left);
        auto *rhs = contactAt(right);
        const bool leftPending  = lhs && lhs->alerting();
        const bool rightPending = rhs && rhs->alerting();
        if (leftPending != rightPending)
            return leftPending;
        const auto l = key(lhs);
        const auto r = key(rhs);
        const auto a = chats_.value(l);
        const auto b = chats_.value(r);
        return a == b ? l < r : a > b;
    }

private:
    static PsiContact *contactAt(const QModelIndex &index)
    {
        auto *item = index.data(ContactListModel::ContactListItemRole).value<ContactListItem *>();
        return item ? item->contact() : nullptr;
    }

    static QPair<QString, QString> key(PsiContact *contact)
    {
        if (!contact || !contact->account())
            return {};
        return { contact->account()->id(), contact->isPrivate() ? contact->jid().full() : contact->jid().bare() };
    }

    void reload()
    {
        if (!db_ || !active_)
            return;
        if (reading_) {
            dirty_ = true;
            return;
        }
        reading_ = true;
        db_->requestRecentChats(this, [this](HistoryArchive::RecentChats chats, bool ok) {
            reading_ = false;
            if (ok && chats_ != chats) {
                chats_ = std::move(chats);
                invalidate();
            }
            if (dirty_) {
                dirty_ = false;
                reload();
            }
        });
    }

    QPointer<EDB> db_;
    HistoryArchive::RecentChats chats_;
    QTimer refresh_;
    bool active_ = false, reading_ = false, dirty_ = false;
};
} // namespace

PsiRosterWidget::PsiRosterWidget(QWidget *parent) :
    QWidget(parent), stackedWidget_(nullptr), contactListPage_(nullptr), filterPage_(nullptr),
    contactListPageView_(nullptr), filterPageView_(nullptr), contactListModel_(nullptr), filterModel_(nullptr)
{
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    stackedWidget_ = new QStackedWidget(this);
    stackedWidget_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    layout->addWidget(stackedWidget_);

    // contactListPage_
    contactListPage_ = new QWidget(nullptr);
    contactListPage_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    stackedWidget_->addWidget(contactListPage_);

    QVBoxLayout *contactListPageLayout = new QVBoxLayout(contactListPage_);
    contactListPageLayout->setContentsMargins(0, 0, 0, 0);
    contactListPageView_ = new PsiContactListView(contactListPage_);
    Mattermost::OverlayScrollBarManager::attach(*contactListPageView_);
    contactListPageView_->installEventFilter(this);
    contactListPageView_->setObjectName("contactListView");
    contactListPageLayout->addWidget(contactListPageView_);

    // filterPage_
    filterPage_ = new QWidget(nullptr);
    filterPage_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    filterPage_->installEventFilter(this);
    stackedWidget_->addWidget(filterPage_);

    QVBoxLayout *filterPageLayout = new QVBoxLayout(filterPage_);
    filterPageLayout->setContentsMargins(0, 0, 0, 0);
    filterPageLayout->setSpacing(0);

    filterEdit_          = new ActionLineEdit(filterPage_);
    QAction *clearAction = new IconAction("", "psi/clearChat", tr("Clear"), 0, this);
    connect(clearAction, SIGNAL(triggered()), SLOT(clearFilterEdit()));
    filterEdit_->addAction(clearAction);
    connect(filterEdit_, SIGNAL(textChanged(const QString &)), SLOT(filterEditTextChanged(const QString &)));
    filterEdit_->installEventFilter(this);
    filterPageLayout->addWidget(filterEdit_);

    startChatButton_ = new QPushButton(tr("Start chat with this JID"), filterPage_);
    startChatButton_->setAutoDefault(false);
    startChatButton_->hide();
    connect(startChatButton_, &QPushButton::clicked, this, &PsiRosterWidget::startChat);
    filterPageLayout->addWidget(startChatButton_);

    filterPageView_ = new PsiFilteredContactListView(filterPage_);
    Mattermost::OverlayScrollBarManager::attach(*filterPageView_);
    connect(filterPageView_, SIGNAL(quitFilteringMode()), SLOT(quitFilteringMode()));
    filterPageView_->installEventFilter(this);
    filterPageLayout->addWidget(filterPageView_);
    connect(filterPageView_, &ContactListView::contactSelected, this, &PsiRosterWidget::contactPick);
}

PsiRosterWidget::~PsiRosterWidget() { }

void PsiRosterWidget::setContactList(PsiContactList *contactList)
{
    Q_ASSERT(contactList);
    Q_ASSERT(!contactList_);
    contactList_ = contactList;
    connect(contactList, &PsiContactList::accountCountChanged, this, &PsiRosterWidget::updateStartChat);
    updateStartChat();
    connect(PsiOptions::instance(), SIGNAL(optionChanged(const QString &)), SLOT(optionChanged(const QString &)));

    connect(contactList_, SIGNAL(showAgentsChanged(bool)), SLOT(showAgentsChanged(bool)));
    connect(contactList_, SIGNAL(showHiddenChanged(bool)), SLOT(showHiddenChanged(bool)));
    connect(contactList_, SIGNAL(showSelfChanged(bool)), SLOT(showSelfChanged(bool)));
    connect(contactList_, SIGNAL(showOfflineChanged(bool)), SLOT(showOfflineChanged(bool)));
    connect(contactList_, SIGNAL(showAwayChanged(bool)), SLOT(showAwayChanged(bool)));
    connect(contactList_, SIGNAL(showBusyChanged(bool)), SLOT(showBusyChanged(bool)));
    optionChanged(showAgentsOptionPath);
    optionChanged(showHiddenOptionPath);
    optionChanged(showSelfOptionPath);
    optionChanged(showOfflineOptionPath);
    optionChanged(showAwayOptionPath);
    optionChanged(showBusyOptionPath);
    optionChanged(contactSortStyleOptionPath);
    optionChanged(allowAutoResizeOptionPath);

    contactListModel_ = new ContactListDragModel(contactList_, this);
    optionChanged(pendingFirstOptionPath);
    contactListModel_->setAccountsEnabled(true);
    contactListModel_->setGroupsEnabled(PsiOptions::instance()->getOption(enableGroupsOptionPath).toBool());
    // connect
#ifdef MODELTEST
    new ModelTest(contactListModel_, this);
#endif

    ContactListProxyModel *contactListProxyModel = new ContactListProxyModel(this);
    contactListProxyModel->setSourceModel(contactListModel_);
#ifdef MODELTEST
    new ModelTest(contactListProxyModel, this);
#endif

    contactListPageView_->setModel(contactListProxyModel);
}

PsiContactListView *PsiRosterWidget::rosterView() const
{
    return activityView_ && !activityView_->isHidden() ? activityView_ : contactListPageView_;
}

void PsiRosterWidget::setActivityMode(bool active)
{
    if (pickContactMode_ || active == (rosterView() == activityView_))
        return;

    quitFilteringMode();
    filterEdit_->clear();
    const bool focused = rosterView()->hasFocus();
    if (active && !activityView_) {
        activityView_ = new PsiContactListView(contactListPage_);
        activityView_->setObjectName(QStringLiteral("activityView"));
        activityView_->setAcceptDrops(false);
        activityView_->installEventFilter(this);
        Mattermost::OverlayScrollBarManager::attach(*activityView_);
        auto *model = new ActivityRosterModel(contactList_, activityView_);
        activityView_->setModel(model);
        auto *empty = new QLabel(tr("No pending events or recent chats in local history."), activityView_->viewport());
        empty->setWordWrap(true);
        empty->setAlignment(Qt::AlignCenter);
        empty->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto *layout = new QVBoxLayout(activityView_->viewport());
        layout->addWidget(empty);
        auto updateEmpty = [model, empty] { empty->setVisible(!model->rowCount()); };
        updateEmpty();
        connect(model, &QAbstractItemModel::layoutChanged, empty, updateEmpty);
        connect(model, &QAbstractItemModel::modelReset, empty, updateEmpty);
        connect(model, &QAbstractItemModel::rowsInserted, empty, updateEmpty);
        connect(model, &QAbstractItemModel::rowsRemoved, empty, updateEmpty);
        contactListPage_->layout()->addWidget(activityView_);
    }
    if (activityView_) {
        activityView_->setVisible(active);
        static_cast<ActivityRosterModel *>(activityView_->model())->setActive(active);
    }
    contactListPageView_->setVisible(!active);
    if (focused)
        rosterView()->setFocus();
}

void PsiRosterWidget::optionChanged(const QString &option)
{
    if (!contactList_)
        return;
    if (option == contactSortStyleOptionPath) {
        contactList_->setContactSortStyle(PsiOptions::instance()->getOption(contactSortStyleOptionPath).toString());
    } else if (option == showAgentsOptionPath) {
        contactList_->setShowAgents(PsiOptions::instance()->getOption(showAgentsOptionPath).toBool());
    } else if (option == showHiddenOptionPath) {
        contactList_->setShowHidden(PsiOptions::instance()->getOption(showHiddenOptionPath).toBool());
    } else if (option == showSelfOptionPath) {
        contactList_->setShowSelf(PsiOptions::instance()->getOption(showSelfOptionPath).toBool());
    } else if (option == showOfflineOptionPath) {
        contactList_->setShowOffline(PsiOptions::instance()->getOption(showOfflineOptionPath).toBool());
    } else if (option == showAwayOptionPath) {
        contactList_->setShowAway(PsiOptions::instance()->getOption(showAwayOptionPath).toBool());
    } else if (option == showBusyOptionPath) {
        contactList_->setShowBusy(PsiOptions::instance()->getOption(showBusyOptionPath).toBool());
    } else if (option == allowAutoResizeOptionPath) {
        contactListPageView_->setAutoResizeEnabled(
            PsiOptions::instance()->getOption(allowAutoResizeOptionPath).toBool());
    } else if (option == pendingFirstOptionPath) {
        contactListModel_->setPendingFirst(PsiOptions::instance()->getOption(option).toBool());
    } else if (option == enableGroupsOptionPath) {
        contactListModel_->setGroupsEnabled(PsiOptions::instance()->getOption(enableGroupsOptionPath).toBool());
    }
}

void PsiRosterWidget::showAgentsChanged(bool enabled)
{
    PsiOptions::instance()->setOption(showAgentsOptionPath, enabled);
}

void PsiRosterWidget::showHiddenChanged(bool enabled)
{
    PsiOptions::instance()->setOption(showHiddenOptionPath, enabled);
}

void PsiRosterWidget::showSelfChanged(bool enabled) { PsiOptions::instance()->setOption(showSelfOptionPath, enabled); }

void PsiRosterWidget::showOfflineChanged(bool enabled)
{
    PsiOptions::instance()->setOption(showOfflineOptionPath, enabled);
}

void PsiRosterWidget::showAwayChanged(bool enabled) { PsiOptions::instance()->setOption(showAwayOptionPath, enabled); }
void PsiRosterWidget::showBusyChanged(bool enabled) { PsiOptions::instance()->setOption(showBusyOptionPath, enabled); }

void PsiRosterWidget::setShowStatusMsg(bool enabled)
{
    PsiOptions::instance()->setOption(showStatusMessagesOptionPath, enabled);
}

void PsiRosterWidget::updateStartChat()
{
    const auto text = filterEdit_->text().trimmed();
    // Restrict this shortcut to bare user addresses. A resource may identify
    // a private room conversation and must never be silently stripped.
    static const QRegularExpression address(QStringLiteral(R"(^[^@/\s]+@[^@/?#\s]+$)"));
    startChatButton_->setVisible(!pickContactMode_ && contactList_ && contactList_->haveEnabledAccounts()
                                 && address.match(text).hasMatch() && XMPP::Jid(text).isValid());
}

void PsiRosterWidget::startChat()
{
    if (startChatButton_->isHidden() || !contactList_)
        return;
    const XMPP::Jid jid(filterEdit_->text().trimmed());
    const auto open = [this, jid](PsiAccount *account) {
        if (!account || !account->enabled())
            return;
        if (PsiOptions::instance()->getOption("options.ui.contactlist.autohide-contact-filter").toBool())
            quitFilteringMode();
        account->actionOpenChat2(jid);
    };
    const auto &accounts = contactList_->enabledAccounts();
    if (accounts.size() == 1) {
        open(accounts.first());
    } else if (!accounts.isEmpty()) {
        auto *menu = new QMenu(startChatButton_);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for (auto *account : accounts) {
            auto *action = menu->addAction(account->nameWithJid().replace('&', "&&"));
            connect(action, &QAction::triggered, this, [open, guard = QPointer<PsiAccount>(account)] { open(guard); });
        }
        menu->popup(startChatButton_->mapToGlobal(startChatButton_->rect().bottomLeft()));
    }
}

void PsiRosterWidget::filterEditTextChanged(const QString &text)
{
    updateStartChat();
    if (filterModel_)
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        filterModel_->setFilterRegExp(QRegularExpression::escape(text));
#else
        filterModel_->setFilterRegularExpression(QRegularExpression::escape(text));
#endif
}

void PsiRosterWidget::quitFilteringMode()
{
    if (!pickContactMode_) {
        setFilterModeEnabled(false);
    }
}

void PsiRosterWidget::updateFilterMode()
{
    if (!pickContactMode_) {
        setFilterModeEnabled(!filterEdit_->text().isEmpty());
    }
}

void PsiRosterWidget::setFilterModeEnabled(bool enabled)
{
    SLOW_TIMER(100);
    bool currentlyEnabled = stackedWidget_->currentWidget() == filterPage_;
    if (enabled == currentlyEnabled)
        return;

    PsiContactListView *selectionSource      = nullptr;
    PsiContactListView *selectionDestination = nullptr;

    if (enabled) {
        Q_ASSERT(!filterModel_);
        filterModel_ = new PsiRosterFilterProxyModel(this);

        ContactListDragModel *clone = new ContactListDragModel(contactList_);
        clone->invalidateLayout();
        clone->setParent(filterModel_);

        filterModel_->setSourceModel(clone);
        filterPageView_->setModel(filterModel_);

        selectionSource      = rosterView();
        selectionDestination = filterPageView_;

        stackedWidget_->setCurrentWidget(filterPage_);

        filterEdit_->selectAll();
        filterEdit_->setFocus();
    } else {
        selectionSource      = filterPageView_;
        selectionDestination = rosterView();

        stackedWidget_->setCurrentWidget(contactListPage_);
        rosterView()->setFocus();
    }

    QMimeData *selection = selectionSource->selection();
    selectionDestination->restoreSelection(selection);
    delete selection;
    if (!enabled) {
        delete filterModel_;
        filterModel_ = nullptr;
    }
}

void PsiRosterWidget::setPickContactMode(bool value)
{
    pickContactMode_ = value;
    updateStartChat();
    if (value) {
        setFilterModeEnabled(true);
    }
    filterPageView_->setActivateAction(value ? ContactListView::SignalSelected : ContactListView::Activate);
}

QList<PsiContact *> PsiRosterWidget::selectedContacts() const
{
    // Pick mode displays the filtered view. Its proxy model preserves the
    // contact-item role, so selections must be read from the visible view,
    // not from the hidden unfiltered roster.
    const PsiContactListView *view
        = stackedWidget_->currentWidget() == filterPage_ ? static_cast<PsiContactListView *>(filterPageView_)
                                                         : rosterView();
    if (!view || !view->model())
        return {};

    QModelIndexList indexes = view->selectionModel() ? view->selectionModel()->selectedIndexes() : QModelIndexList();
    // Keyboard navigation may change the current item without selecting it.
    if (indexes.isEmpty() && view->currentIndex().isValid())
        indexes.append(view->currentIndex());

    QList<PsiContact *> contacts;
    QSet<PsiContact *>  seen;
    for (const auto &index : indexes) {
        auto *item = qvariant_cast<ContactListItem *>(index.data(ContactListModel::ContactListItemRole));
        auto *contact = item ? item->contact() : nullptr;
        if (contact && !seen.contains(contact)) {
            seen.insert(contact);
            contacts.append(contact);
        }
    }
    return contacts;
}

void PsiRosterWidget::clearFilterEdit()
{
    if (filterEdit_->text().isEmpty() && !pickContactMode_)
        setFilterModeEnabled(false);
    else
        filterEdit_->setText("");
}

bool PsiRosterWidget::eventFilter(QObject *obj, QEvent *e)
{
    if (e->type() == QEvent::DeferredDelete || e->type() == QEvent::Destroy) {
        return false;
    }

#if 0
    // we probably don't want this behavior in Psi
    if (e->type() == QEvent::WindowDeactivate) {
        setFilterModeEnabled(false);
    }
#endif

    if (!isActiveWindow())
        return false;

    if (e->type() == QEvent::KeyPress) {
        QKeyEvent *ke   = static_cast<QKeyEvent *>(e);
        QString    text = ke->text().trimmed();
        if (!text.isEmpty() && (obj == rosterView() || obj == contactListPage_)) {
            // Preserve the numeric keypad's tree expansion shortcuts.
            const auto mods = ke->modifiers();
            const bool expand = mods.testFlag(Qt::KeypadModifier)
                && (ke->key() == Qt::Key_Plus || ke->key() == Qt::Key_Minus);
            const bool correctChar = !expand && text.at(0).isPrint()
                && !(mods & ~(Qt::ShiftModifier | Qt::KeypadModifier | Qt::GroupSwitchModifier));
            if (correctChar && !rosterView()->textInputInProgress()) {
                setFilterModeEnabled(true);
                filterEdit_->setText(text);
                return true;
            }
        } else if (ke->key() == Qt::Key_F3 && !pickContactMode_) {
            setFilterModeEnabled(!(filterEdit_->isVisible() && filterEdit_->text().isEmpty()));
            filterEdit_->setText("");
            return true;
        }

        if (obj == filterEdit_ || obj == filterPageView_ || obj == filterPage_) {
            if (ke->key() == Qt::Key_Escape) {
                if (pickContactMode_) {
                    deleteLater();
                } else {
                    setFilterModeEnabled(false);
                }
                return true;
            }

            if (ke->key() == Qt::Key_Backspace && filterEdit_->text().isEmpty() && !pickContactMode_) {
                setFilterModeEnabled(false);
                return true;
            }

            if (ke->key() == Qt::Key_End) {
                filterEdit_->setCursorPosition(filterEdit_->text().length());
                return true;
            }

            if (ke->key() == Qt::Key_Home) {
                filterEdit_->setCursorPosition(0);
                return true;
            }

            if ((ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) && !startChatButton_->isHidden()
                && filterModel_ && !filterModel_->rowCount()) {
                startChat();
                return true;
            }
            if (filterPageView_->handleKeyPressEvent(ke)) {
                return true;
            }
        }
    }

    return QObject::eventFilter(obj, e);
}

#include "psirosterwidget.moc"
