/*
 * adduserdlg.cpp - dialog for adding contacts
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

#include "adduserdlg.h"

#include "busywidget.h"
#include "common.h"
#include "infodlg.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_tasks.h"
#include "iris/xmpp_vcard4.h"
#include "jidutil.h"
#include "psiaccount.h"
#include "psiiconset.h"
#include "tasklist.h"
#include "userlist.h"
#include "vcardfactory.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QStringList>
#include <utility>

class AddUserDlg::Private {
public:
    PsiAccount           *pa = nullptr;
    QPointer<JT_Gateway>  jt;
    TaskList              tasks;
};

AddUserDlg::AddUserDlg(PsiAccount *pa, const XMPP::Jid &jid, const QString &nick, const QString &group) :
    d(new Private)
{
    setupUi(this);
    setModal(false);
    setAttribute(Qt::WA_DeleteOnClose);
    connect(&d->tasks, &TaskList::started, busy, &BusyWidget::start);
    connect(&d->tasks, &TaskList::finished, busy, &BusyWidget::stop);

    setWindowTitle(CAP(windowTitle()));
    setWindowIcon(IconsetFactory::icon("psi/addContact").icon());
    setWindowFlags(Qt::Dialog | Qt::WindowTitleHint | Qt::WindowMinimizeButtonHint | Qt::WindowCloseButtonHint
                   | Qt::CustomizeWindowHint);

    cb_ident->setController(pa->psi());
    connect(cb_ident, &AccountsComboBox::senderAvailable, pb_add, &QWidget::setEnabled);
    connect(cb_ident, &AccountsComboBox::senderAvailable, w_serviceTranslation, &QWidget::setEnabled);
    connect(cb_ident, &AccountsComboBox::senderAvailable, this, &AddUserDlg::jid_Changed);
    cb_ident->setSendingAccount(pa);
    connect(cb_ident, qOverload<PsiAccount *>(&AccountsComboBox::activated), this, &AddUserDlg::setAccount);
    setAccount(pa);

    cb_service->setItemIcon(0, IconsetFactory::icon("psi/xmpp").icon());
    connect(cb_service, SIGNAL(activated(int)), SLOT(serviceActivated(int)));
    connect(le_transPrompt, SIGNAL(textChanged(const QString &)), SLOT(le_transPromptChanged(const QString &)));
    pb_transGet->setEnabled(false);

    pb_add->setDefault(true);
    connect(pb_add, SIGNAL(clicked()), SLOT(ok()));
    connect(pb_close, SIGNAL(clicked()), SLOT(cancel()));
    connect(pb_transGet, SIGNAL(clicked()), SLOT(getTransID()));

    connect(tb_vCard, SIGNAL(clicked()), SLOT(getVCardActivated()));
    connect(tb_resolveNick, SIGNAL(clicked()), SLOT(resolveNickActivated()));

    connect(le_jid, SIGNAL(textChanged(QString)), SLOT(jid_Changed()));

    ck_authreq->setChecked(true);
    ck_close->setChecked(true);

    if (!jid.isEmpty()) {
        le_jid->setText(jid.full());
        le_nick->setText(nick);
        if (!group.isEmpty()) {
            const int index = cb_group->findText(group, Qt::MatchContains);
            cb_group->setEditText(index < 0 ? group : cb_group->itemText(index));
        }
        QSize s(tb_info->width(), w_serviceTranslation->sizeHint().height());
        w_serviceTranslation->hide();
        tb_info->hide();
        resize(size() - s);
    }
    le_jid->setFocus();
}

void AddUserDlg::setAccount(PsiAccount *pa)
{
    if (!pa) {
        reject();
        return;
    }
    if (pa == d->pa)
        return;
    if (d->pa) {
        serviceActivated(0);
        cb_service->setEnabled(true);
        le_transPrompt->setEnabled(true);
        lb_transDesc->clear();
        d->pa->dialogUnregister(this);
    }
    d->pa = pa;
    pa->dialogRegister(this);

    while (cb_service->count() > 1)
        cb_service->removeItem(1);
    QStringList groups;
    for (const auto *user : std::as_const(*pa->userList())) {
        if (user->isTransport()) {
            const auto address = user->jid().full();
            cb_service->addItem(PsiIconset::instance()->status(address, STATUS_ONLINE).icon(),
                                JIDUtil::nickOrJid(user->name(), address), address);
        }
        groups.append(user->groups());
    }
    groups.removeDuplicates();
    groups.sort();
    cb_group->clear();
    cb_group->addItem(tr("<None>"));
    cb_group->addItems(groups);
    if (!groups.contains(tr("Hidden")))
        cb_group->addItem(tr("Hidden"));
}

AddUserDlg::~AddUserDlg()
{
    d->pa->dialogUnregister(this);
    delete d;
}

Jid AddUserDlg::jid() const { return Jid(le_jid->text().trimmed()); }

void AddUserDlg::cancel()
{
    le_jid->setText("");
    le_nick->setText("");
    cb_group->setCurrentIndex(0);
    reject();
}

void AddUserDlg::ok()
{
    if (cb_ident->currentIndex() < 0 || !d->pa->checkConnected()) {
        return;
    }

    if (le_jid->text().isEmpty()) {
        QMessageBox::information(this, tr("Add User: Error"),
                                 tr("Please fill in the XMPP address of the person you wish to add."));
        return;
    }
    if (!jid().isValid()) {
        QMessageBox::information(
            this, tr("Add User: Error"),
            tr("The XMPP address you entered is not valid!\nMake sure you enter a fully qualified XMPP address."));
        return;
    }

    QString     gname = cb_group->currentText();
    QStringList list;
    if (gname != tr("<None>")) {
        list += gname;
    }

    d->pa->dj_add(jid(), le_nick->text(), list, ck_authreq->isChecked());

    QMessageBox::information(this, tr("Add User: Success"), tr("Added %1 to your roster.").arg(jid().full()));
    le_jid->setText("");
    le_nick->setText("");
    if (ck_close->isChecked()) {
        cb_group->setCurrentIndex(0);
        accept();
    } else {
        le_jid->setFocus();
    }
}

void AddUserDlg::serviceActivated(int x)
{
    if (d->jt) {
        delete d->jt;
        d->jt = nullptr;
    }
    gb_trans->setEnabled(false);
    le_transPrompt->setText("");

    if (x > 0 && x < cb_service->count()) {
        d->jt = new JT_Gateway(d->pa->client()->rootTask());
        connect(d->jt, SIGNAL(finished()), SLOT(jt_getFinished()));
        d->jt->get(Jid(cb_service->itemData(x).toString()));
        d->tasks.append(d->jt);
        d->jt->go(true);
    }
}

void AddUserDlg::le_transPromptChanged(const QString &str) { pb_transGet->setEnabled(!str.isEmpty()); }

void AddUserDlg::getTransID()
{
    cb_service->setEnabled(false);
    le_transPrompt->setEnabled(false);
    pb_transGet->setEnabled(false);

    d->jt = new JT_Gateway(d->pa->client()->rootTask());
    connect(d->jt, SIGNAL(finished()), SLOT(jt_setFinished()));
    d->jt->set(Jid(cb_service->currentData().toString()), le_transPrompt->text());
    d->tasks.append(d->jt);
    d->jt->go(true);
}

void AddUserDlg::jt_getFinished()
{
    JT_Gateway *jt = d->jt;
    d->jt          = nullptr;

    if (jt->success()) {
        gb_trans->setEnabled(true);
        lb_transDesc->setText(jt->desc());
    } else {
        errorGateway(cb_service->currentText(), jt->statusString());
    }
}

void AddUserDlg::jt_setFinished()
{
    cb_service->setEnabled(true);
    le_transPrompt->setEnabled(true);
    pb_transGet->setEnabled(true);

    JT_Gateway *jt = d->jt;
    d->jt          = nullptr;

    if (jt->success()) {
        QString jid = jt->translatedJid().full();
        if (jid.isEmpty()) {
            jid = jt->prompt();
            // we used to read only prompt() in the past,
            // and many gateways still send it
        }
        le_jid->setText(jid);
        le_nick->setText(le_transPrompt->text());
        le_transPrompt->setText("");
        le_jid->setCursorPosition(0);
        le_nick->setCursorPosition(0);

        le_nick->setFocus();
        le_nick->selectAll();
    } else {
        errorGateway(cb_service->currentText(), jt->statusString());
        le_transPrompt->setFocus();
    }
}

void AddUserDlg::errorGateway(const QString &str, const QString &err)
{
    QMessageBox::information(this, CAP(tr("Error")),
                             tr("<qt>\n"
                                "There was an error getting the Service ID translation information from \"%1\".<br>"
                                "Reason: %2<br>"
                                "<br>"
                                "The service may not support this feature.  In this case you "
                                "will need to enter the XMPP address manually for the contact you wish "
                                "to add.  Examples:<br>"
                                "<br>"
                                "&nbsp;&nbsp;xmppUser@somehost.com<br>"
                                "&nbsp;&nbsp;1234567@[XMPP address of Transport]<br>"
                                "&nbsp;&nbsp;joe%gmail.com@[XMPP address of Transport]<br>"
                                "</qt>")
                                 .arg(str, QString(err).replace('\n', "<br>")));
}

void AddUserDlg::getVCardActivated()
{
    const auto vcard = VCardFactory::instance()->vcard(jid());

    InfoDlg *w = new InfoDlg(InfoWidget::Contact, jid(), vcard, d->pa, nullptr);
    w->show();

    // automatically retrieve info if it doesn't exist
    if (!vcard)
        w->infoWidget()->doRefresh();
}

void AddUserDlg::resolveNickActivated()
{
    auto *jt = VCardFactory::instance()->getVCard(d->pa, jid());
    connect(jt, &VCardRequest::finished, this, [this, jt, account = d->pa]() {
        if (account != d->pa || !jt->success() || jt->jid().bare() != jid().bare()) {
            return;
        }
        auto vcard = jt->vcard();
        if (vcard) {
            QString nickname = vcard.nickName().preferred().data.value(0);
            if (nickname.isEmpty()) {
                nickname = vcard.fullName().preferred();
            }
            if (nickname.isEmpty()) {
                auto names   = vcard.names();
                nickname     = names.data.given.value(0);
                auto middle  = names.data.additional.value(0);
                auto surname = names.data.surname.value(0);

                if (nickname.isEmpty()) {
                    nickname = middle;
                } else if (!middle.isEmpty()) {
                    nickname += " " + middle;
                }
                if (nickname.isEmpty()) {
                    nickname = surname;
                } else if (!surname.isEmpty()) {
                    nickname += " " + surname;
                }
            }

            if (nickname.isEmpty()) {
                nickname = jt->jid().bare();
            }
            le_nick->setText(nickname);
        }
    });
}

/**
 * Called when the Jid changes to enable the vcard and nick resolution buttons.
 */
void AddUserDlg::jid_Changed()
{
    bool enableVCardButtons = cb_ident->currentIndex() >= 0 && jid().isValid();
    tb_vCard->setEnabled(enableVCardButtons);
    tb_resolveNick->setEnabled(enableVCardButtons);
}
