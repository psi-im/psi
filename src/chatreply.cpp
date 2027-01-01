/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "chatreply.h"
#include "iris/xmpp_message.h"
#include "iris/xmpp_reference.h"
#include <QStringList>
#include <algorithm>

namespace {
const QString          replyNamespace = QStringLiteral("urn:xmpp:reply:0");
QList<QPair<int, int>> fallbackRanges(const XMPP::Message &message)
{
    if (!message.reply().isValid())
        return {};
    auto result = message.bodyFallbackRangesUtf16(replyNamespace);
    std::sort(result.begin(), result.end());
    QList<QPair<int, int>> merged;
    for (const auto &range : result) {
        if (!merged.isEmpty() && range.first <= merged.last().second)
            merged.last().second = qMax(merged.last().second, range.second);
        else
            merged.append(range);
    }
    return merged;
}
}

ParsedMessageReply parseMessageReply(const XMPP::Message &message)
{
    const auto reply = message.reply();
    if (!reply.isValid())
        return { };
    ParsedMessageReply parsed;
    parsed.quote = {
        reply.id, reply.to.full(), reply.to.resource().isEmpty() ? reply.to.bare() : reply.to.resource(), { }
    };
    parsed.ranges = fallbackRanges(message);
    QStringList lines;
    for (const auto &range : parsed.ranges)
        lines.append(message.body().mid(range.first, range.second - range.first).split(QLatin1Char('\n')));
    for (auto &line : lines) {
        if (line.startsWith(QLatin1Char('>'))) {
            line.remove(0, 1);
            if (line.startsWith(QLatin1Char(' ')))
                line.remove(0, 1);
        }
    }
    parsed.quote.text = lines.join(QLatin1Char('\n')).trimmed();
    return parsed;
}

QString ParsedMessageReply::bodyWithoutQuote(QString body) const
{
    for (auto it = ranges.crbegin(); it != ranges.crend(); ++it)
        body.remove(it->first, it->second - it->first);
    return body;
}

QString messageReplyBody(const XMPP::Message &message)
{
    ParsedMessageReply parsed;
    parsed.ranges = fallbackRanges(message);
    return parsed.bodyWithoutQuote(message.body());
}

void applyMessageReply(XMPP::Message &message, const ChatReply &reply)
{
    if (!reply.isValid())
        return;
    const XMPP::Message::Reply reference { XMPP::Jid(reply.to), reply.id };
    // Without a referenceable id (a room without stanza-ids) send neither
    // <reply/> nor <fallback/>: the quote is ordinary body text.
    const bool referenced = reply.hasReference() && reference.isValid();
    if (referenced)
        message.setReply(reference);
    else if (reply.hasReference())
        return;
    // Explicit replies override the current conversation, including an unthreaded target.
    message.setThread(reply.thread, true);
    // Do not shift existing body-relative media references or fallback ranges
    // when adding the compatibility quote. An attachment-only message is the
    // exception: it has no body offsets to shift, and unpositioned references
    // can safely follow the new quote prefix.
    bool hasPositionedReferences = false;
    for (const auto &item : message.references()) {
        if (item.isValid() && item.begin() >= 0) {
            hasPositionedReferences = true;
            break;
        }
    }
    if (!message.fallbacks().isEmpty()
        || (!message.references().isEmpty() && (!message.body().isEmpty() || hasPositionedReferences)))
        return;
    QString fallback;
    if (!reply.author.isEmpty())
        fallback = QStringLiteral("> %1:\n").arg(reply.author);
    for (const auto &line : reply.text.split(QLatin1Char('\n')))
        fallback += QStringLiteral("> %1\n").arg(line);
    if (!referenced) {
        message.setBody(fallback + message.body());
        return;
    }
    auto fallbacks = message.fallbacks();
    fallbacks.append(XMPP::Message::Fallback { replyNamespace, { { 0, int(fallback.toUcs4().size()) } }, { } });
    message.setFallbacks(fallbacks);
    message.setBody(fallback + message.body());
}

int plainQuotePrefix(const QString &body, ChatReply *reply, bool hasMediaPayload)
{
    QStringList lines;
    int         end = 0;
    while (end < body.size() && body.at(end) == QLatin1Char('>')) {
        const int newline = body.indexOf(QLatin1Char('\n'), end);
        if (newline < 0)
            break; // A quote must be followed by the answer itself.
        QString line = body.mid(end + 1, newline - end - 1);
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
        if (line.startsWith(QLatin1Char(' ')))
            line.remove(0, 1);
        lines.append(line);
        end = newline + 1;
    }
    if (lines.isEmpty() || (body.mid(end).trimmed().isEmpty() && !hasMediaPayload))
        return 0;
    QString author;
    if (lines.size() > 1 && lines.first().endsWith(QLatin1Char(':'))) {
        author = lines.first().chopped(1).trimmed();
        lines.removeFirst();
    }
    const QString text = lines.join(QLatin1Char('\n')).trimmed();
    if (text.isEmpty())
        return 0;
    if (reply)
        *reply = ChatReply { { }, { }, author, text };
    return end;
}
