/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CHATREPLY_H
#define CHATREPLY_H
#include <QDateTime>
#include <QList>
#include <QMetaType>
#include <QPair>
#include <QString>

namespace XMPP {
class Message;
}

// UI-independent context shared by the composer and native history.
struct ChatReply {
    QString id;
    QString to;
    QString author;
    QString text;
    QDateTime timestamp; // Local UI context only; XEP-0461 does not carry this field.
    QString thread;
    QByteArray contentFingerprint; // Passive forward only, never a navigable reference.
    bool unstyled = false;
    QByteArray styles; // Inert per-character formatting for a forwarded body.
    // A reply normally references the quoted message by id (XEP-0461). In
    // rooms that do not assign stanza-ids (e.g. old ejabberd without MAM) a
    // quote may have no usable id; it is then sent as plain quoted body text.
    bool hasReference() const { return !id.isEmpty(); }
    bool isValid() const { return hasReference() || !text.isEmpty(); }
};
Q_DECLARE_METATYPE(ChatReply)

struct ParsedMessageReply {
    ChatReply              quote;
    QList<QPair<int, int>> ranges; // Sorted, merged UTF-16 intervals in the original body.
    QString                bodyWithoutQuote(QString body) const;
};

ParsedMessageReply parseMessageReply(const XMPP::Message &);
inline ChatReply messageReply(const XMPP::Message &message) { return parseMessageReply(message).quote; }
QString   messageReplyBody(const XMPP::Message &);
void      applyMessageReply(XMPP::Message &, const ChatReply &);
// Recognizes a leading plain-text quote ("> Nick:" then "> line"...), as sent
// for rooms without stanza-ids or by clients without XEP-0461. Normally it
// must be followed by text; hasMediaPayload also accepts a reply consisting
// of the quoted prefix followed only by a SIMS/OOB media attachment.
// Returns the quote's UTF-16 length including its last newline, or 0.
int plainQuotePrefix(const QString &body, ChatReply *reply = nullptr, bool hasMediaPayload = false);
#endif
