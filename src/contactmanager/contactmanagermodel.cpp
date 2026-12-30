/*
 * contactmanagermodel.cpp
 * Copyright (C) 2010  Sergey Ilinykh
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

#include "contactmanagermodel.h"

#include "iris/xmpp_client.h"
#include "iris/xmpp_tasks.h"
#include "psiaccount.h"

#include "iris/xmpp_liveroster.h"

#include "psiiconset.h"

#include <QIcon>
#include <QSet>
#include <algorithm>
#include <optional>

class CMModelItem::Private : public QSharedData {
public:
    Private(const RosterItem &item) :
        jid(item.jid()), name(item.name()), groups(item.groups()), subscription(item.subscription())
    {
    }

    Jid          jid;
    QString      name;
    QStringList  groups;
    Subscription subscription;
};

CMModelItem::CMModelItem(const RosterItem &item) : d(new Private(item)) { }

CMModelItem::CMModelItem(const CMModelItem &other) : d(other.d) { }

CMModelItem &CMModelItem::operator=(const CMModelItem &other) = default;

CMModelItem::~CMModelItem() = default;

const Jid          &CMModelItem::jid() const { return d->jid; }
const QString      &CMModelItem::name() const { return d->name; }
const QStringList  &CMModelItem::groups() const { return d->groups; }
const Subscription &CMModelItem::subscription() const { return d->subscription; }

class ContactManagerModel::Private {
    ContactManagerModel *q;

public:
    PsiAccount *pa;
    UserList    userList;
    QStringList columnNames;
    Private(ContactManagerModel *q, PsiAccount *pa) : q(q), pa(pa)
    {
        columnNames << tr("Name") << tr("Groups") << tr("Node") << tr("Domain") << tr("Subscription");
        std::ranges::for_each(pa->client()->roster(), [this](const RosterItem &item) { userList.push_front(item); });

        connect(pa->client(), &XMPP::Client::rosterItemAdded, q,
                [this](const RosterItem &item) { contactAdded(item); });
        connect(pa->client(), &XMPP::Client::rosterItemRemoved, q,
                [this](const RosterItem &item) { contactRemoved(item); });
        connect(pa->client(), &XMPP::Client::rosterItemUpdated, q,
                [this](const RosterItem &item) { contactUpdated(item); });
    }

    void removeUsers(const UserList &users)
    {
        for (const auto &item : users) {
            if (item.jid().node().isEmpty() && !Jid(pa->client()->host()).compare(item.jid())) {
                JT_UnRegister *ju = new JT_UnRegister(pa->client()->rootTask());
                ju->unreg(item.jid());
                ju->go(true);
            }
            JT_Roster *r = new JT_Roster(pa->client()->rootTask());
            r->remove(item.jid());
            r->go(true);
        }
    }

private:
    inline std::optional<int> findRow(const CMModelItem &item)
    {
        auto it = std::ranges::find_if(userList, [&item](auto const &i) { return item.jid() == i.jid(); });
        if (it != userList.end()) {
            return std::distance(userList.begin(), it);
        }
        return {};
    }

    void contactAdded(const RosterItem &ri)
    {
        q->beginInsertRows({}, int(userList.size()), int(userList.size()));
        userList.push_back(ri);
        q->endInsertRows();
    }

    void contactRemoved(const RosterItem &ri)
    {
        auto row = findRow(ri);
        if (row) {
            q->beginRemoveRows(QModelIndex(), *row, *row);
            userList.erase(userList.begin() + *row);
            q->endRemoveRows();
        }
    }

    void contactUpdated(const RosterItem &ri)
    {
        auto row = findRow(ri);
        if (row) {
            userList[*row] = CMModelItem(ri);
            emit q->dataChanged(q->index(*row, 0), q->index(*row, columnNames.count() - 1));
        }
    }
};

ContactManagerModel::ContactManagerModel(QObject *parent, PsiAccount *pa) :
    QAbstractTableModel(parent), d(new Private(this, pa))
{
}

ContactManagerModel::~ContactManagerModel() = default;

int ContactManagerModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid())
        return 0;
    return int(d->userList.size());
}

int ContactManagerModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(d->columnNames.size());
}

QVariant ContactManagerModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= rowCount())
        return {};
    const auto &item = user(index.row());
    if (role == JidRole || role == Qt::ToolTipRole)
        return item.jid().bare();
    if (role == GroupsRole)
        return item.groups();
    if (role == Qt::DecorationRole && index.column() == SubscriptionColumn) {
        const auto sub = item.subscription().toString();
        return IconsetFactory::icon(sub == "both" ? "psi/ok" : sub == "none" ? "psi/cancel" : "status/ask").icon();
    }
    if (role != Qt::DisplayRole)
        return {};
    switch (index.column()) {
    case Nick:
        return item.name();
    case Group:
        return item.groups().join(", ");
    case Node:
        return item.jid().node();
    case Domain:
        return item.jid().domain();
    case SubscriptionColumn:
        return item.subscription().toString();
    }
    return {};
}

QVariant ContactManagerModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (role == Qt::DisplayRole) {
        if (orientation == Qt::Horizontal) {
            return d->columnNames.value(section);
        } else {
            return section + 1;
        }
    }
    return QVariant();
}

const CMModelItem &ContactManagerModel::user(int row) const { return d->userList.at(row); }

void ContactManagerModel::removeUsers(const UserList &users) { d->removeUsers(users); }

bool ContactManagerModel::changeDomain(const UserList &users, const QString &domain)
{
    auto          client = d->pa->client();
    const auto   &roster = client->roster();
    QSet<QString> destinations;
    for (const auto &item : users) {
        const auto destination = item.jid().withDomain(domain);
        if (item.jid().node().isEmpty() || !destination.isBare() || destinations.contains(destination.bare())
            || roster.find(destination) != roster.end() || roster.find(item.jid()) == roster.end())
            return false;
        destinations.insert(destination.bare());
    }
    for (const auto &item : users) {
        const auto original = item.jid();
        const auto current  = roster.find(original);
        if (current == roster.end())
            continue;
        auto task = new JT_Roster(client->rootTask());
        task->set(original.withDomain(domain), current->name(), current->groups());
        // Keep the old contact if the server rejects its replacement.
        connect(task, &Task::finished, task, [task, client, original] {
            if (!task->success())
                return;
            auto removal = new JT_Roster(client->rootTask());
            removal->remove(original);
            removal->go(true);
        });
        task->go(true);
    }
    return true;
}

void ContactManagerModel::editUsers(const UserList &users, const std::optional<QString> &name, const QStringList &add,
                                    const QStringList &remove)
{
    auto        client = d->pa->client();
    const auto &roster = client->roster();
    for (const auto &user : users) {
        const auto item = roster.find(user.jid());
        if (item == roster.end())
            continue;
        auto groups = item->groups();
        for (const auto &group : remove)
            groups.removeAll(group);
        for (const auto &group : add)
            if (!groups.contains(group))
                groups.append(group);
        const auto nick = name.value_or(item->name());
        if (nick == item->name() && groups == item->groups())
            continue;
        auto task = new JT_Roster(client->rootTask());
        task->set(item->jid(), nick, groups);
        task->go(true);
    }
}
