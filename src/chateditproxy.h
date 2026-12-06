/*
 * chateditproxy.h - abstraction to change ChatEdit type in runtime
 * Copyright (C) 2007  Michail Pishchagin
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

#ifndef CHATEDITPROXY_H
#define CHATEDITPROXY_H

#include <QWidget>
#include <QHash>
#include "chatreply.h"

class ChatEdit;
class QLayout;
class QTextEdit;
class MessagePreview;
class QTimer;

class ChatEditProxy : public QWidget {
    Q_OBJECT
public:
    ChatEditProxy(QWidget *parent);

    /**
     * Returns encapsulated QTextEdit widget.
     */
    ChatEdit *chatEdit() const { return textEdit_; }
    void      optionsChanged(const QString &option);
    void      setFileSharingEnabled(bool enabled);
    void setReply(const ChatReply &);
    void clearReply();
    void applyReply(XMPP::Message &);
    void insertAsQuote(const QString &text);

signals:
    /**
     * Emitted when internal QTextEdit gets replaced with
     * another one.
     */
    void textEditCreated();

protected:
    /**
     * Returns true if line edit mode is enabled.
     */
    bool lineEditEnabled() const { return lineEditEnabled_; }

private:
    virtual ChatEdit *createTextEdit();
    void              moveData(QTextEdit *newTextEdit, QTextEdit *oldTextEdit) const;
    void              updateLayout();
    void              refreshReplyTimestamp();

    bool      fileSharingEnabled_ = true;
    bool      lineEditEnabled_;
    ChatEdit *textEdit_;
    QLayout  *layout_;
    MessagePreview *replyPreview_ = nullptr;
    ChatReply reply_;
    QTimer *replyTimestampTimer_ = nullptr;
    QHash<QString, ChatReply> sentReplies_;
};

#endif // CHATEDITPROXY_H
