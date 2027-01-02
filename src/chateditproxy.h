/*
 * chateditproxy.h - chat editor and reply context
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
    void setPlainQuotes(bool enabled);
    void setReply(const ChatReply &);
    void clearReply();
    quint64 replyRevision() const { return replyRevision_; }
    void applyReply(XMPP::Message &);
    void insertAsQuote(const QString &text);

private:
    bool eventFilter(QObject *target, QEvent *event) override;
    void refreshReplyPreview();
    void refreshReplyTimestamp();

    ChatEdit *textEdit_ = nullptr;
    MessagePreview *replyPreview_ = nullptr;
    bool plainQuotes_ = false;
    ChatReply reply_;
    quint64 replyRevision_ = 0;
    QTimer *replyTimestampTimer_ = nullptr;
    QHash<QString, ChatReply> sentReplies_;
};

#endif // CHATEDITPROXY_H
