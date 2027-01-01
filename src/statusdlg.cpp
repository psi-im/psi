/*
 * statusdlg.cpp - dialogs for setting and reading status messages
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

#include "statusdlg.h"

#include "common.h"
#include "jidutil.h"
#include "msgmle.h"
#include "presetpresenceeditor.h"
#include "priorityvalidator.h"
#include "psiaccount.h"
#include "psicon.h"
#include "psiiconset.h"
#include "psioptions.h"
#include "psitextview.h"
#include "shortcutmanager.h"
#include "statuscombobox.h"
#include "statuspreset.h"
#include "userlist.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

//----------------------------------------------------------------------------
// StatusShowDlg
// FIXME: Will no longer be needed once it is out of the groupchat contactview
//----------------------------------------------------------------------------
StatusShowDlg::StatusShowDlg(const UserListItem &u) : QDialog(nullptr)
{
    setAttribute(Qt::WA_DeleteOnClose);
    // build the dialog
    QVBoxLayout *vb = new QVBoxLayout(this);
    vb->setContentsMargins(8, 8, 8, 8);
    PsiTextView *te = new PsiTextView(this);
    vb->addWidget(te);
    QHBoxLayout *hb = new QHBoxLayout;
    vb->addLayout(hb);
    QPushButton *pb = new QPushButton(tr("&Close"), this);
    connect(pb, SIGNAL(clicked()), SLOT(close()));
    hb->addStretch(1);
    hb->addWidget(pb);
    hb->addStretch(1);

    // set the rest up
    te->setReadOnly(true);
    te->setAcceptRichText(true);
    te->setText(u.makeDesc());

    setWindowTitle(tr("Status for %1").arg(JIDUtil::nickOrJid(u.name(), u.jid().full())));
    setWindowIcon(IconsetFactory::icon("psi/action_direct_presence").icon());
    resize(400, 240);

    pb->setFocus();
}

//----------------------------------------------------------------------------
// StatusSetDlg
//----------------------------------------------------------------------------

class StatusSetDlg::Private {
public:
    Private() = default;

    PsiCon          *psi = nullptr;
    PsiAccount      *pa  = nullptr;
    Status           s;
    bool             withPriority = false;
    ChatEdit        *te           = nullptr;
    StatusComboBox  *cb_type      = nullptr;
    QComboBox       *cb_preset    = nullptr;
    QLineEdit       *le_priority  = nullptr;
    QCheckBox       *save         = nullptr;
    Jid              j;
    QList<XMPP::Jid> jl;
    PresetPresenceEditor *presence = nullptr;
    setStatusEnum    setStatusMode;
};

StatusSetDlg::StatusSetDlg(PsiCon *psi, const Status &s, bool withPriority) : QDialog(nullptr)
{
    setAttribute(Qt::WA_DeleteOnClose);
    d      = new Private;
    d->psi = psi;
    d->pa  = nullptr;
    d->psi->dialogRegister(this);
    d->s            = s;
    d->withPriority = withPriority;

    setWindowTitle(CAP(tr("Set Status: All accounts")));
    setWindowIcon(IconsetFactory::icon("psi/action_direct_presence").icon());
    d->setStatusMode = setStatusForAccount;
    init();
}

StatusSetDlg::StatusSetDlg(PsiAccount *pa, const Status &s, bool withPriority) : QDialog(nullptr)
{
    setAttribute(Qt::WA_DeleteOnClose);
    d      = new Private;
    d->psi = nullptr;
    d->pa  = pa;
    d->pa->dialogRegister(this);
    d->s            = s;
    d->withPriority = withPriority;

    setWindowTitle(CAP(tr("Set Status: %1").arg(d->pa->name())));
    setWindowIcon(IconsetFactory::icon("psi/action_direct_presence").icon());
    d->setStatusMode = setStatusForAccount;
    init();
}

void StatusSetDlg::setJid(const Jid &j)
{
    d->j = j;
    setWindowTitle(CAP(tr("Set Status for %1").arg(j.full())));
    d->presence->hide();
    d->setStatusMode = setStatusForJid;
}

void StatusSetDlg::setJidList(const QList<XMPP::Jid> &jl)
{
    d->jl = jl;
    setWindowTitle(CAP(tr("Set Status for group")));
    d->presence->hide();
    d->setStatusMode = setStatusForJidList;
}

void StatusSetDlg::init()
{
    int type = makeSTATUS(d->s);

    // build the dialog
    QVBoxLayout *vb = new QVBoxLayout(this);
    vb->setContentsMargins(8, 8, 8, 8);
    QHBoxLayout *hb1 = new QHBoxLayout;
    vb->addLayout(hb1);

    // Status
    QLabel *l;
    l = new QLabel(tr("Status:"), this);
    hb1->addWidget(l);
    d->cb_type = new StatusComboBox(this, static_cast<XMPP::Status::Type>(type));
    hb1->addWidget(d->cb_type, 3);

    // Priority
    l = new QLabel(tr("Priority:"), this);
    hb1->addWidget(l);
    d->le_priority = new QLineEdit(this);
    d->le_priority->setMinimumWidth(30);
    PriorityValidator *prValidator = new PriorityValidator(d->le_priority);
    d->le_priority->setValidator(prValidator);
    hb1->addWidget(d->le_priority, 1);

    // Status preset
    l = new QLabel(tr("Preset:"), this);
    hb1->addWidget(l);
    d->cb_preset = new QComboBox(this);
    d->cb_preset->addItem(tr("<None>"));
    const auto &names = PsiOptions::instance()->mapKeyList("options.status.presets", true);
    for (const QVariant &name : names) {
        StatusPreset sp;
        sp.fromOptions(PsiOptions::instance(), name.toString());
        sp.filterStatus();
#ifdef Q_OS_MACOS
        d->cb_preset->addItem(sp.name());
#else
        d->cb_preset->addItem(PsiIconset::instance()->status(sp.status()).icon(), sp.name());
#endif
    }
    connect(d->cb_preset, SIGNAL(currentIndexChanged(int)), SLOT(chooseStatusPreset(int)));
    hb1->addWidget(d->cb_preset, 3);

    d->te = new ChatEdit(this);
    d->te->setAcceptRichText(false);
    d->te->setMinimumHeight(50);
    vb->addWidget(d->te);
    d->presence = new PresetPresenceEditor(this);
    vb->addWidget(d->presence);
    QHBoxLayout *hb = new QHBoxLayout;
    vb->addLayout(hb);
    QPushButton *pb1 = new QPushButton(tr("&Set"), this);
    QPushButton *pb2 = new QPushButton(tr("&Cancel"), this);
    d->save          = new QCheckBox(this);
    d->save->setText(tr("Sa&ve as Preset"));
    d->save->setChecked(false);
    hb->addWidget(pb1);
    hb->addStretch(1);
    hb->addWidget(d->save);
    hb->addStretch(1);
    hb->addWidget(pb2);

    // set the rest up
    d->te->setAcceptRichText(false);
    d->te->setPlainText(d->s.status());
    d->te->selectAll();
    if (d->withPriority) {
        d->le_priority->setText(QString::number(d->s.priority()));
    }
    connect(pb1, SIGNAL(clicked()), SLOT(doButton()));
    connect(pb2, SIGNAL(clicked()), SLOT(cancel()));
    d->te->setFocus();

    ShortcutManager::connect("common.close", this, SLOT(close()));
    ShortcutManager::connect("status.set", this, SLOT(doButton()));

    // Give to a user 5s to type status and if not then just apply the empty
    QTimer::singleShot(5000, this, [this]() {
        // if user didn't started typing the status
        if (d->te->toPlainText().isEmpty()) {
            this->doButton();
        }
    });
    resize(400, 240);
}

StatusSetDlg::~StatusSetDlg()
{
    if (d->psi)
        d->psi->dialogUnregister(this);
    else if (d->pa)
        d->pa->dialogUnregister(this);
    delete d;
}

void StatusSetDlg::doButton()
{
    // Trim whitespace
    d->te->setPlainText(d->te->toPlainText().trimmed());

    // Save preset
    if (d->save->isChecked()) {
        QString text;
        while (1) {
            // Get preset
            bool ok = false;
            text    = QInputDialog::getText(this, CAP(tr("New Status Preset")),
                                            tr("Please enter a name for the new status preset:"), QLineEdit::Normal, text,
                                            &ok);
            if (!ok)
                return;

            // Check preset name
            if (text.isEmpty()) {
                QMessageBox::information(this, tr("Error"), tr("Can't create a blank preset!"));
            } else if (PsiOptions::instance()->mapKeyList("options.status.presets").contains(text)) {
                QMessageBox::information(this, tr("Error"), tr("You already have a preset with that name!"));
            } else
                break;
        }
        // Store preset
        StatusPreset sp(text, d->te->toPlainText(), XMPP::Status(d->cb_type->status()).type());
        if (!d->le_priority->text().isEmpty()) {
            sp.setPriority(d->le_priority->text().toInt());
        }

        if (d->setStatusMode == setStatusForAccount)
            sp.presence = d->presence->value();
        sp.toOptions(PsiOptions::instance());
        PsiOptions::instance()->mapPut("options.status.presets", text);

        // PsiCon will emit signal to refresh presets in all status menus
        (d->psi ? d->psi : d->pa->psi())->updateStatusPresets();
    }

    // Set status
    int     type = d->cb_type->status();
    QString str  = d->te->toPlainText();

    PsiOptions::instance()->setOption("options.status.last-priority", d->le_priority->text());
    PsiOptions::instance()->setOption("options.status.last-message", str);
    PsiOptions::instance()->setOption("options.status.last-status", XMPP::Status(d->cb_type->status()).typeString());

    if (d->le_priority->text().isEmpty())
        switch (d->setStatusMode) {
        case setStatusForAccount:
            emit set(makeStatus(type, str), false, true, d->presence->value());
            break;
        case setStatusForJid:
            emit setJid(d->j, makeStatus(type, str));
            break;
        case setStatusForJidList:
            emit setJidList(d->jl, makeStatus(type, str));
            break;
        }
    else {
        switch (d->setStatusMode) {
        case setStatusForAccount:
            emit set(makeStatus(type, str, d->le_priority->text().toInt()), true, true, d->presence->value());
            break;
        case setStatusForJid:
            emit setJid(d->j, makeStatus(type, str, d->le_priority->text().toInt()));
            break;
        case setStatusForJidList:
            emit setJidList(d->jl, makeStatus(type, str, d->le_priority->text().toInt()));
            break;
        }
    }
    close();
}

void StatusSetDlg::selectPreset(const QString &name)
{
    const int index = d->cb_preset->findText(name);
    if (index > 0)
        d->cb_preset->setCurrentIndex(index);
}

void StatusSetDlg::chooseStatusPreset(int x)
{
    StatusPreset preset;
    if (x > 0)
        preset.fromOptions(PsiOptions::instance(), d->cb_preset->itemText(x));
    d->presence->setValue(preset.presence);
    if (preset.name().isEmpty())
        return;
    d->te->setPlainText(preset.message());
    d->le_priority->setText(preset.priority().hasValue() ? QString::number(preset.priority().value()) : QString());
    d->cb_type->setStatus(preset.status());
}

void StatusSetDlg::cancel()
{
    emit cancelled();
    close();
}

void StatusSetDlg::reject()
{
    cancel();
    QDialog::reject();
}
