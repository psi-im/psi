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

// #include "contactview.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_tasks.h"
#include "psiaccount.h"
#include "psiiconset.h"
#include "rostercsv.h"
#include "userlist.h"
#include "vcardfactory.h"

#include <QCheckBox>
#include <QDomDocument>
#include <QFile>
#include <QFileDialog>
#include <QItemSelectionModel>
#include <QMessageBox>
#include <QScrollArea>
#include <QSaveFile>
#include <QSet>

ContactManagerDlg::ContactManagerDlg(PsiAccount *pa) : QDialog(nullptr, Qt::Window), pa_(pa), um(nullptr)
{
    setAttribute(Qt::WA_DeleteOnClose, true);
    ui_.setupUi(this);
    pa_->dialogRegister(this);
    setWindowTitle(tr("Contacts Manager") + " - " + pa->jid().bare());
    setWindowIcon(IconsetFactory::icon("psi/action_contacts_manager").icon());

    um = new ContactManagerModel(this, pa_);
    connect(um, &ContactManagerModel::modelReset, this, [this]() { ui_.usersView->viewport()->update(); });

    auto proxy = new QSortFilterProxyModel(this);
    proxy->setSourceModel(um);

    ui_.usersView->setModel(proxy);
    ui_.usersView->init();

    ui_.cbAction->addItem(IconsetFactory::icon("psi/sendMessage").icon(), tr("Message"), 1);
    ui_.cbAction->addItem(IconsetFactory::icon("psi/remove").icon(), tr("Remove"), 2);
    ui_.cbAction->addItem(IconsetFactory::icon("status/ask").icon(), tr("Auth request"), 3);
    ui_.cbAction->addItem(IconsetFactory::icon("status/ask").icon(), tr("Auth grant"), 4);
    ui_.cbAction->addItem(IconsetFactory::icon("psi/command").icon(), tr("Change domain"), 5);
    ui_.cbAction->addItem(IconsetFactory::icon("psi/info").icon(), tr("Resolve nicks"), 6);
    ui_.cbAction->addItem(IconsetFactory::icon("psi/browse").icon(), tr("Move to group"), 7);
    ui_.cbAction->addItem(IconsetFactory::icon("psi/cm_export").icon(), tr("Export"), 8);
    ui_.cbAction->addItem(IconsetFactory::icon("psi/cm_import").icon(), tr("Import"), 9);
    connect(ui_.cbAction, SIGNAL(currentIndexChanged(int)), this, SLOT(showParamField(int)));
    showParamField(0); // 0 - default index of combobox

    ui_.cmbField->insertItems(0, um->manageableFields());
    ui_.cmbMatchType->addItem(tr("Simple"), ContactManagerModel::SimpleMatch);
    ui_.cmbMatchType->addItem(tr("RegExp"), ContactManagerModel::RegexpMatch);
    connect(ui_.btnExecute, SIGNAL(clicked()), this, SLOT(executeCurrent()));
    connect(ui_.btnSelect, SIGNAL(clicked()), this, SLOT(doSelect()));

    connect(ui_.usersView, &ContactManagerView::doubleClicked, this, [this](const QModelIndex &index) {
        ContactManagerView *v = ui_.usersView;
        bool itemCS           = v->model()->data(v->model()->index(index.row(), 0), Qt::CheckStateRole) == Qt::Checked;
        for (int i = 0; i < v->model()->rowCount(); ++i) {
            if (v->model()->data(v->model()->index(i, index.column())) == index.data()) {
                v->model()->setData(v->model()->index(i, 0), !itemCS, ContactManagerModel::CheckRole);
            }
        }
    });
}

ContactManagerDlg::~ContactManagerDlg() { pa_->dialogUnregister(this); }

void ContactManagerDlg::changeEvent(QEvent *e)
{
    switch (e->type()) {
    case QEvent::LanguageChange:
        ui_.retranslateUi(this);
        break;
    default:
        break;
    }
}

void ContactManagerDlg::doSelect()
{
    int type       = ui_.cmbMatchType->itemData(ui_.cmbMatchType->currentIndex()).toInt();
    int coumnIndex = ui_.cmbField->currentIndex();
    um->invertByMatch(coumnIndex + 1, type, ui_.edtMatch->text());
}

void ContactManagerDlg::executeCurrent()
{
    int  action = ui_.cbAction->itemData(ui_.cbAction->currentIndex()).toInt();
    auto users  = um->checkedUsers();
    if (!users.size() && action != 9) {
        return;
    }
    switch (action) {
    case 1: // message
    {
        QList<XMPP::Jid> list;
        for (auto const &item : users) {
            list.append(item.jid().full());
        }
        pa_->actionSendMessage(list);
    } break;
    case 2: // remove
    {
        if (QMessageBox::question(this, tr("Removal confirmation"),
                                  tr("Are you sure want to delete selected contacts?"),
                                  QMessageBox::Yes | QMessageBox::No)
            != QMessageBox::Yes) {
            return;
        }
        um->removeUsers(users);
    } break;
    case 3: // Auth request
        for (auto const &item : users) {
            pa_->dj_authReq(item.jid());
        }
        break;
    case 4: // Auth grant
        for (auto const &item : users) {
            pa_->dj_auth(item.jid());
        }
        break;
    case 5: // change domain
    {
        QString domain = ui_.edtActionParam->text();
        if (domain.size()) {
            um->changeDomain(users, domain);
        } else {
            QMessageBox::warning(this, tr("Invalid"), tr("Please fill parameter field with new domain name"));
        }
    } break;
    case 6: // resolve nicks
        for (auto const &item : users) {
            pa_->resolveContactName(item.jid());
        }
        break;
    case 7: {
        QStringList groups(ui_.cmbActionParam->currentText());
        um->changeGroups(users, groups);
    } break;
    case 8: // export
        exportRoster(users);
        break;
    case 9: // import
        importRoster();
        break;
    default:
        QMessageBox::warning(this, tr("Invalid"), tr("This action is not supported atm"));
    }
}

void ContactManagerDlg::showParamField(int index)
{
    int action = ui_.cbAction->itemData(index).toInt();
    ui_.edtActionParam->hide();
    ui_.cmbActionParam->hide();
    switch (action) {
    case 5:
        ui_.edtActionParam->show();
        break;
    case 7:
        ui_.cmbActionParam->clear();
        ui_.cmbActionParam->addItems(pa_->groupList());
        ui_.cmbActionParam->show();
        break;
    }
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
