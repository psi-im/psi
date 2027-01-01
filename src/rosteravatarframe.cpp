/*
 * rosteravatarframe.cpp
 * Copyright (C) 2010  Evgeny Khryukin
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

#include "rosteravatarframe.h"

#include <psioptions.h>
#include "qpainter.h"

#include <QPainterPath>
#include <QMenu>

RosterAvatarFrame::RosterAvatarFrame(QWidget *parent) : QFrame(parent), statusMessage_("")
{
    ui_.setupUi(this);
    auto margin = PsiOptions::instance()->getOption("options.ui.contactlist.roster-avatar-frame.avatar.margin").toInt();
    layout()->setContentsMargins(margin, margin, margin, margin);
    layout()->setSpacing(6);
    // Override the old header rules also in profiles with a saved roster stylesheet.
    ui_.lb_avatar->setStyleSheet(QStringLiteral("border: none; margin: 0;"));
    ui_.tb_status->setStyleSheet(QStringLiteral(
        "QToolButton { margin: 0; padding: 2px; }"
        "QToolButton::menu-indicator { image: none; width: 0; height: 0; }"));
    // Old profiles specify width: 100% for tb_status. Reserve the same
    // icon-sized column on both rows and give the editors the remaining width.
    const int buttonWidth = qMax(ui_.tb_status->iconSize().width(), ui_.tb_tune->iconSize().width()) + 8;
    ui_.tb_status->setFixedWidth(buttonWidth);
    ui_.tb_tune->setFixedWidth(buttonWidth);
    for (auto *edit : { ui_.le_nick, ui_.le_status_text }) {
        edit->setFrame(false);
        edit->setStyleSheet(QStringLiteral(
            "QLineEdit { margin: 0; padding: 3px 8px; background: palette(alternate-base);"
            " color: palette(text); border: 1px solid transparent; border-radius: 10px; }"
            "QLineEdit:focus:!read-only { border-color: palette(highlight); }"));
    }
    setFont();

    connect(ui_.le_status_text, SIGNAL(returnPressed()), this, SLOT(statusMessageReturnPressed()));
    connect(ui_.le_nick, &QLineEdit::returnPressed, this, [this] {
        if (ui_.le_nick->isReadOnly())
            return;
        const auto nick = ui_.le_nick->text().trimmed();
        ui_.le_nick->clearFocus();
        if (nick.isEmpty() || nick == nick_)
            setNick(nick_);
        else
            emit nickSubmitted(nick);
    });
    connect(PsiOptions::instance(), SIGNAL(optionChanged(QString)), this, SLOT(optionChanged(QString)));

    bool publishingEnabled = PsiOptions::instance()->getOption("options.extended-presence.tune.publish").toBool();
    ui_.tb_tune->setChecked(publishingEnabled);
}

void RosterAvatarFrame::setStatusMessage(const QString &message)
{
    ui_.le_status_text->setText(message);
    ui_.le_status_text->setCursorPosition(0);
    statusMessage_ = message;
}

void RosterAvatarFrame::setAvatar(const QPixmap &avatar)
{
    avatarPixmap = avatar;
    drawAvatar();
}

void RosterAvatarFrame::drawAvatar()
{
    int avSize = PsiOptions::instance()->getOption("options.ui.contactlist.roster-avatar-frame.avatar.size").toInt();
    QPixmap av = avatarPixmap;
    if (!av.isNull()) {
        int radius = PsiOptions::instance()->getOption("options.ui.contactlist.avatars.radius").toInt();
        if (!radius)
            av = av.scaled(avSize, avSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        else {
            avSize         = qMax(avSize, radius * 2);
            av             = av.scaled(avSize, avSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            int          w = av.width(), h = av.height();
            QPainterPath pp;
            pp.addRoundedRect(0, 0, w, h, radius, radius);
            QPixmap avatar_icon = QPixmap(w, h);
            avatar_icon.fill(QColor(0, 0, 0, 0));
            QPainter mp(&avatar_icon);
            mp.setBackgroundMode(Qt::TransparentMode);
            mp.setRenderHints(QPainter::Antialiasing, true);
            mp.fillPath(pp, QBrush(av));
            av = avatar_icon;
        }
    }
    ui_.lb_avatar->setPixmap(av);
    ui_.lb_avatar->setFixedSize(avSize, avSize);
}

void RosterAvatarFrame::setStatusIcon(const QIcon &ico) { ui_.tb_status->setIcon(ico); }

void RosterAvatarFrame::setNick(const QString &nick)
{
    nick_ = nick;
    ui_.le_nick->setText(nick);
    ui_.le_nick->setCursorPosition(0);
}

void RosterAvatarFrame::setNickEditable(bool editable) { ui_.le_nick->setReadOnly(!editable); }

void RosterAvatarFrame::setFont()
{
    QFont f;
    f.fromString(PsiOptions::instance()->getOption("options.ui.look.font.contactlist").toString());
    for (auto *edit : { ui_.le_nick, ui_.le_status_text }) {
        edit->setFont(f);
        edit->setMinimumHeight(edit->fontMetrics().height() + 10);
    }
}

void RosterAvatarFrame::statusMessageReturnPressed()
{
    statusMessage_ = ui_.le_status_text->text();
    ui_.le_status_text->setCursorPosition(0);
    ui_.le_status_text->clearFocus();
    emit statusMessageChanged(statusMessage_);
}

void RosterAvatarFrame::setStatusMenu(QMenu *menu)
{
    ui_.tb_status->setMenu(menu);
    ui_.tb_status->setPopupMode(QToolButton::InstantPopup);
}

void RosterAvatarFrame::setTuneAction(QAction *action) { ui_.tb_tune->setDefaultAction(action); }

void RosterAvatarFrame::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape) {
        if (ui_.le_nick->hasFocus()) {
            setNick(nick_);
            ui_.le_nick->clearFocus();
        } else {
            setStatusMessage(statusMessage_);
            ui_.le_status_text->clearFocus();
        }
        e->accept();
    } else {
        e->ignore();
    }
}

void RosterAvatarFrame::optionChanged(QString option)
{
    if (option == "options.ui.contactlist.avatars.radius"
        || option == "options.ui.contactlist.roster-avatar-frame.avatar.size")
        drawAvatar();
    else if (option == "options.ui.look.font.contactlist")
        setFont();
    else if (option == "options.ui.contactlist.roster-avatar-frame.avatar.margin") {
        auto margin = PsiOptions::instance()->getOption(option).toInt();
        layout()->setContentsMargins(margin, margin, margin, margin);
    } else if (option == "options.extended-presence.tune.publish") {
        bool publishingEnabled = PsiOptions::instance()->getOption(option).toBool();
        ui_.tb_tune->setChecked(publishingEnabled);
    }
}
