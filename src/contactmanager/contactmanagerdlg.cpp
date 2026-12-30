/*
 * contactmanagerdlg.cpp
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

#include "contactmanagerdlg.h"

#include "iris/xmpp_client.h"
#include "iris/xmpp_tasks.h"
#include "psiaccount.h"
#include "psiiconset.h"
#include "rostercsv.h"

#include <QAction>
#include <QDomDocument>
#include <QFileDialog>
#include <QInputDialog>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QSaveFile>
#include <QSet>
#include <QSortFilterProxyModel>
#include <QToolButton>

using Users = ContactManagerModel::UserList;

ContactManagerDlg::ContactManagerDlg(PsiAccount *pa) : QDialog(nullptr, Qt::Window), pa_(pa)
{
    setAttribute(Qt::WA_DeleteOnClose);
    ui_.setupUi(this);
    ui_.buttonBox->button(QDialogButtonBox::Close)->setAutoDefault(false);
    pa_->dialogRegister(this);
    setWindowTitle(tr("Contacts Manager") + " - " + pa->jid().bare());
    setWindowIcon(IconsetFactory::icon("psi/action_contacts_manager").icon());

    um         = new ContactManagerModel(this, pa_);
    auto proxy = new QSortFilterProxyModel(this);
    proxy->setSortCaseSensitivity(Qt::CaseInsensitive);
    proxy->setSourceModel(um);
    auto view = ui_.usersView;
    view->setModel(proxy);
    view->init();
    for (int col = 0; col < um->columnCount(); ++col)
        ui_.field->addItem(um->headerData(col, Qt::Horizontal).toString());

    auto filter
        = [this, view] { view->setFilter(ui_.search->text(), ui_.field->currentIndex() - 1, ui_.exact->isChecked()); };
    connect(ui_.search, &QLineEdit::textChanged, this, filter);
    connect(ui_.field, qOverload<int>(&QComboBox::currentIndexChanged), this, filter);
    connect(ui_.exact, &QCheckBox::toggled, this, filter);
    connect(view, &ContactManagerView::searchRequested, this, [this](const QString &text) {
        ui_.search->setFocus();
        ui_.search->selectAll();
        if (!text.isEmpty())
            ui_.search->insert(text);
    });
    connect(ui_.selectVisible, &QPushButton::clicked, view, &ContactManagerView::selectAll);
    connect(ui_.clearSelection, &QPushButton::clicked, view, &ContactManagerView::clearSelection);
    connect(ui_.buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(ui_.search, &QLineEdit::returnPressed, view, [view] { view->setFocus(); });

    connect(view, &QTableView::doubleClicked, this,
            [this, proxy](const QModelIndex &index) { editContacts({ um->user(proxy->mapToSource(index).row()) }); });
    setupActions();
}

void ContactManagerDlg::setupActions()
{
    auto             view    = ui_.usersView;
    auto             bar     = ui_.toolbar;
    auto             more    = new QMenu(bar);
    auto             context = new QMenu(view);
    QList<QAction *> actions;
    auto             add = [&](const QString &icon, const QString &label, auto run, bool secondary = false) {
        auto action = new QAction(IconsetFactory::icon(icon).icon(), label, this);
        connect(action, &QAction::triggered, this, [this, run] {
            const auto users = selectedUsers();
            if (users.empty())
                return;
            const auto hidden = ui_.usersView->hiddenSelectionCount();
            if (hidden
                && QMessageBox::question(
                       this, tr("Hidden contacts"),
                       tr("Apply this action to all %1 selected contacts, including %2 hidden by the filter?")
                           .arg(int(users.size()))
                           .arg(hidden),
                       QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
                    != QMessageBox::Yes)
                return;
            run(users);
        });
        actions.append(action);
        context->addAction(action);
        if (secondary)
            more->addAction(action);
        else
            bar->addAction(action);
        return action;
    };
    add("psi/sendMessage", tr("Message"), [this](const Users &users) {
        QList<Jid> addresses;
        for (const auto &item : users)
            addresses.append(item.jid());
        pa_->actionSendMessage(addresses);
    });
    auto edit = add("psi/action_templates_edit", tr("Edit…"), [this](const Users &users) { editContacts(users); });
    edit->setShortcut(Qt::Key_F2);
    edit->setShortcutContext(Qt::WidgetShortcut);
    view->addAction(edit);
    connect(view, &ContactManagerView::editSelectionRequested, edit, &QAction::trigger);
    add("psi/remove", tr("Remove…"), [this](const Users &users) {
        QStringList addresses;
        for (const auto &item : users)
            addresses.append(item.jid().bare());
        QMessageBox box(QMessageBox::Question, tr("Remove contacts"),
                        tr("Remove %1 contacts from the roster?").arg(addresses.size()),
                        QMessageBox::Yes | QMessageBox::Cancel, this);
        box.setDetailedText(addresses.join('\n'));
        box.setDefaultButton(QMessageBox::Cancel);
        if (box.exec() == QMessageBox::Yes)
            um->removeUsers(users);
    });
    bar->addSeparator();
    context->addSeparator();
    add("psi/cm_export", tr("Export…"), [this](const Users &users) { exportRoster(users); });
    auto importAction = bar->addAction(IconsetFactory::icon("psi/cm_import").icon(), tr("Import…"));
    connect(importAction, &QAction::triggered, this, &ContactManagerDlg::importRoster);
    context->addSeparator();
    add(
        "status/ask", tr("Request authorization"),
        [this](const Users &users) {
            for (const auto &item : users)
                pa_->dj_authReq(item.jid());
        },
        true);
    add(
        "status/ask", tr("Grant authorization"),
        [this](const Users &users) {
            for (const auto &item : users)
                pa_->dj_auth(item.jid());
        },
        true);
    add(
        "psi/info", tr("Resolve nicknames"),
        [this](const Users &users) {
            for (const auto &item : users)
                pa_->resolveContactName(item.jid());
        },
        true);
    add(
        "psi/command", tr("Change domain…"),
        [this](const Users &users) {
            const auto domain = QInputDialog::getText(this, tr("Change domain"),
                                                      tr("New domain for %1 selected contacts:").arg(int(users.size())))
                                    .trimmed();
            if (domain.isEmpty())
                return;
            const Jid target(domain);
            if (!target.isBare() || !target.node().isEmpty()) {
                QMessageBox::warning(this, tr("Change domain"), tr("Enter a domain without a username or resource."));
                return;
            }
            if (users.size() == 1 && users.front().jid().node().isEmpty()) {
                if (QMessageBox::question(
                        this, tr("Service registration"),
                        tr("Open registration for %1? The existing service will be kept.").arg(target.domain()))
                    == QMessageBox::Yes)
                    pa_->actionRegister(target);
                return;
            }
            if (!um->changeDomain(users, target.domain()))
                QMessageBox::warning(
                    this, tr("Change domain"),
                    tr("Select only contacts with distinct usernames and no existing address on the new domain."));
        },
        true);
    auto button = new QToolButton(bar);
    button->setText(tr("More"));
    button->setPopupMode(QToolButton::InstantPopup);
    button->setMenu(more);
    bar->addWidget(button);
    view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(view, &QWidget::customContextMenuRequested, this, [view, context](const QPoint &pos) {
        const auto index = view->indexAt(pos);
        if (!index.isValid())
            return;
        if (!view->selectionModel()->isSelected(index))
            view->selectRow(index.row());
        context->popup(view->viewport()->mapToGlobal(pos));
    });

    auto update = [this, view, actions, button] {
        const auto count  = view->selectionModel()->selectedRows().size();
        const int  hidden = view->hiddenSelectionCount();
        auto summary = tr("%1 of %2 visible · %3 selected").arg(view->visibleCount()).arg(um->rowCount()).arg(count);
        if (hidden)
            summary += tr(" (%1 hidden)").arg(hidden);
        ui_.summary->setText(summary);
        for (auto action : actions)
            action->setEnabled(count > 0);
        button->setEnabled(count > 0);
        ui_.clearSelection->setEnabled(count > 0);
        ui_.selectVisible->setEnabled(view->visibleCount() > 0);
    };
    connect(view, &ContactManagerView::filterChanged, this, update);
    connect(view->selectionModel(), &QItemSelectionModel::selectionChanged, this, update);
    update();
}

ContactManagerDlg::~ContactManagerDlg() { pa_->dialogUnregister(this); }

void ContactManagerDlg::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        ui_.retranslateUi(this);
}

Users ContactManagerDlg::selectedUsers() const
{
    Users      users;
    auto       proxy = static_cast<QSortFilterProxyModel *>(ui_.usersView->model());
    const auto rows  = ui_.usersView->selectionModel()->selectedRows();
    for (const auto &index : rows)
        users.push_back(um->user(proxy->mapToSource(index).row()));
    return users;
}

void ContactManagerDlg::editContacts(const Users &users)
{
    const bool single = users.size() == 1;
    QDialog    dialog(this);
    dialog.setWindowTitle(single ? tr("Edit %1").arg(users.front().jid().bare())
                                 : tr("Edit groups for %1 contacts").arg(int(users.size())));
    auto layout = new QVBoxLayout(&dialog);
    auto name   = new QLineEdit(users.front().name(), &dialog);
    if (single) {
        layout->addWidget(new QLabel(tr("Name"), &dialog));
        layout->addWidget(name);
    } else {
        name->hide();
    }
    layout->addWidget(
        new QLabel(single ? tr("Groups") : tr("Groups · partially checked keeps existing membership"), &dialog));
    auto list = new QListWidget(&dialog);
    layout->addWidget(list);
    auto                groups = pa_->groupList();
    QHash<QString, int> memberships;
    for (const auto &user : users) {
        for (const auto &group : user.groups())
            ++memberships[group];
    }
    groups.append(memberships.keys());
    groups.removeDuplicates();
    groups.sort(Qt::CaseInsensitive);
    for (const auto &group : std::as_const(groups)) {
        auto      item  = new QListWidgetItem(group, list);
        const int count = memberships.value(group);
        item->setCheckState(!count ? Qt::Unchecked : count == int(users.size()) ? Qt::Checked : Qt::PartiallyChecked);
        if (item->checkState() == Qt::PartiallyChecked)
            item->setFlags(item->flags() | Qt::ItemIsUserTristate);
        item->setData(Qt::UserRole, int(item->checkState()));
    }
    auto newGroup = new QLineEdit(&dialog);
    newGroup->setPlaceholderText(tr("Add to a new group…"));
    layout->addWidget(newGroup);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted)
        return;

    QStringList add, remove;
    for (int row = 0; row < list->count(); ++row) {
        const auto item = list->item(row);
        if (item->checkState() == item->data(Qt::UserRole).toInt())
            continue;
        if (item->checkState() == Qt::Checked)
            add.append(item->text());
        else if (item->checkState() == Qt::Unchecked)
            remove.append(item->text());
    }
    if (!newGroup->text().trimmed().isEmpty())
        add.append(newGroup->text().trimmed());
    const bool rename = single && name->text() != users.front().name();
    um->editUsers(users, rename ? std::optional<QString>(name->text()) : std::nullopt, add, remove);
}

void ContactManagerDlg::exportRoster(const ContactManagerModel::UserList &users)
{
    const auto xmlFilter = tr("XML roster (*.xml)");
    const auto csvFilter = tr("CSV roster (*.csv)");
    QFileDialog dialog(this, tr("Export roster"), QDir::homePath());
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setNameFilters({ xmlFilter, csvFilter });
    dialog.setDefaultSuffix("xml");
    connect(&dialog, &QFileDialog::filterSelected, &dialog, [&dialog, csvFilter](const QString &filter) {
        dialog.setDefaultSuffix(filter == csvFilter ? "csv" : "xml");
    });
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty())
        return;
    const QString fileName = dialog.selectedFiles().first();
    QByteArray data;
    if (fileName.endsWith(".csv", Qt::CaseInsensitive)
        || (dialog.selectedNameFilter() == csvFilter && !fileName.endsWith(".xml", Qt::CaseInsensitive))) {
        QList<RosterCsv::Contact> contacts;
        for (const auto &u : users)
            contacts.append(RosterCsv::Contact { u.jid().bare(), u.name(), u.groups() });
        data = RosterCsv::encode(contacts);
    } else {
        QDomDocument doc;
        QDomElement root = doc.createElement("roster");
        doc.appendChild(root);
        for (const auto &u : users) {
            QDomElement contact = root.appendChild(doc.createElement("contact")).toElement();
            contact.setAttribute("jid", u.jid().bare());
            for (const QString &group : u.groups())
                contact.appendChild(doc.createElement("group")).appendChild(doc.createTextNode(group));
            if (!u.name().isEmpty())
                contact.appendChild(doc.createElement("nick")).appendChild(doc.createTextNode(u.name()));
        }
        data = doc.toByteArray();
    }
    QSaveFile file(fileName);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        QMessageBox::critical(this, tr("Save error!"), tr("Can't write file %1").arg(fileName));
}

void ContactManagerDlg::importRoster()
{
    const auto fileName = QFileDialog::getOpenFileName(this, tr("Import roster"), QDir::homePath(),
                                                       tr("Roster files (*.xml *.csv);;All files (*)"));
    if (fileName.isEmpty())
        return;
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::critical(this, tr("Open error!"), tr("Can't open file %1 for reading").arg(fileName));
        return;
    }
    const auto data = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        QMessageBox::critical(this, tr("Open error!"), file.errorString());
        return;
    }
    QList<RosterCsv::Contact> contacts;
    QDomDocument doc;
    if (!fileName.endsWith(".csv", Qt::CaseInsensitive) && doc.setContent(data)) {
        const auto nodes = doc.documentElement().elementsByTagName("contact");
        for (int i = 0; i < nodes.size(); ++i) {
            const auto node = nodes.item(i).toElement();
            RosterCsv::Contact contact { node.attribute("jid"), node.firstChildElement("nick").text(), {} };
            for (auto group = node.firstChildElement("group"); !group.isNull(); group = group.nextSiblingElement("group"))
                contact.groups.append(group.text());
            contacts.append(contact);
        }
    } else {
        auto decoded = RosterCsv::decode(data);
        if (!decoded) {
            QMessageBox::critical(this, tr("Open error!"),
                                  tr("Invalid roster. Use XML or comma-separated UTF-8 CSV with a JID column "
                                     "and optional Name, Group 1, Group 2, ... columns."));
            return;
        }
        contacts = std::move(*decoded);
        QSet<QString> seen;
        for (int i = 0; i < contacts.size(); ++i) {
            auto &contact = contacts[i];
            const Jid address(contact.jid);
            if (!address.isBare() || seen.contains(address.bare())) {
                QMessageBox::warning(this, tr("Import error"),
                                     tr("Invalid or duplicate bare JID in CSV record %1.").arg(i + 2));
                return;
            }
            contact.jid = address.bare();
            seen.insert(contact.jid);
        }
    }
    if (contacts.isEmpty()) {
        QMessageBox::warning(this, tr("Nothing to do.."), tr("No contacts found in file %1").arg(fileName));
        return;
    }
    QStringList details;
    for (const auto &contact : std::as_const(contacts))
        details.append(QString("%1 (%2) %3").arg(contact.jid, contact.name, contact.groups.join(", ")));

    QMessageBox confirmDlg(QMessageBox::Question, tr("Confirm contacts importing"),
                           tr("Do you really want to import these contacts?"),
                           QMessageBox::Cancel | QMessageBox::Yes, this);
    confirmDlg.setDetailedText(details.join("\n"));
    confirmDlg.setDefaultButton(QMessageBox::Cancel);
    if (confirmDlg.exec() != QMessageBox::Yes)
        return;
    for (const auto &contact : std::as_const(contacts)) {
        JT_Roster *r = new JT_Roster(pa_->client()->rootTask());
        r->set(Jid(contact.jid), contact.name, contact.groups);
        r->go(true);
    }
}
