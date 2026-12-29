// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef PSI_MUCINVITE_H
#define PSI_MUCINVITE_H

#include "iris/xmpp_jid.h"
#include <QComboBox>
#include <QCompleter>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>

class MucInviteDialog : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(MucInviteDialog)
public:
    MucInviteDialog(const XMPP::Jid &room, const XMPP::Jid &self, QWidget *parent) :
        QDialog(parent), room_(room.bare()), self_(self.bare()), contacts_(new QComboBox(this))
    {
        setWindowTitle(tr("Invite to %1").arg(room_));
        auto *layout = new QFormLayout(this);
        contacts_->setEditable(true);
        contacts_->setInsertPolicy(QComboBox::NoInsert);
        contacts_->setMinimumContentsLength(32);
        contacts_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        contacts_->lineEdit()->setPlaceholderText(tr("Contact name or JID"));
        contacts_->completer()->setCompletionMode(QCompleter::PopupCompletion);
        contacts_->completer()->setFilterMode(Qt::MatchContains);
        layout->addRow(tr("Contact:"), contacts_);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
        auto *invite = buttons->addButton(tr("Invite"), QDialogButtonBox::AcceptRole);
        invite->setDefault(true);
        invite->setEnabled(false);
        layout->addRow(buttons);
        connect(contacts_, &QComboBox::editTextChanged, this, [this, invite] {
            invite->setEnabled(recipient().isValid());
        });
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    }

    void addContact(const QString &name, const XMPP::Jid &jid)
    {
        const QString address = jid.bare();
        const QString label = name.isEmpty() || name == address ? address : QStringLiteral("%1 <%2>").arg(name, address);
        contacts_->addItem(label, address);
    }

    void prepare()
    {
        contacts_->model()->sort(0);
        // Adding the first item selects it. Never preselect an invitation recipient.
        contacts_->setCurrentIndex(-1);
    }

    XMPP::Jid recipient() const
    {
        const QString text = contacts_->currentText().trimmed();
        const int row = contacts_->findText(text);
        const QString address = row < 0 ? text : contacts_->itemData(row).toString();
        const XMPP::Jid jid(address);
        if (!jid.isValid() || jid.node().isEmpty() || jid.domain().isEmpty() || address.contains('/')
            || address.count('@') != 1 || address.contains('?') || address.contains('#') || address.contains(' ')
            || jid.bare() == self_ || jid.bare() == room_)
            return {};
        return jid;
    }

private:
    QString room_, self_;
    QComboBox *contacts_;
};

#endif
