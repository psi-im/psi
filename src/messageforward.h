// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "chatreply.h"
#include "forwardedattachments.h"
#include "messagefileshares.h"
#include "forwardselection.h"
#include <limits>
#include <iris/xmpp_forwarding.h>
#include <iris/xmpp_htmlelement.h>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QJsonDocument>
#include <QLocale>
#include <QIODevice>

namespace MessageForward {
inline QString selectText(const XMPP::StringMap &fields, QString language)
{
    language.replace('_', '-');
    for (const auto &tag : { language, language.section('-', 0, 0), QString() }) {
        for (auto it = fields.cbegin(); it != fields.cend(); ++it)
            if (it.key().compare(tag, Qt::CaseInsensitive) == 0 && !it.value().trimmed().isEmpty())
                return it.value();
    }
    for (const auto &text : fields)
        if (!text.trimmed().isEmpty())
            return text;
    return {};
}

inline QString visibleText(const XMPP::Message &source, const QString &language)
{
    auto subject = selectText(source.subjectMap(), language);
    const auto body = selectText(source.bodyMap(), language);
    if (subject.isEmpty() || subject == body)
        return body;
    return body.isEmpty() ? subject : subject + QLatin1Char('\n') + body;
}

inline bool hasQuote(const XMPP::Message &message)
{
    return !message.isNull() && message.forwarded().type() == XMPP::Forwarding::ForwardedMessage
        && (!visibleText(message.forwarded().message(), {}).isEmpty()
            || !XMPP::Forwarding::attachments(message.forwarded().message()).isEmpty());
}

// Quoted authors and IDs are supplied by the forwarding party. Keep the
// reference fields empty so this can never resolve to another local message.
inline ChatReply quote(const XMPP::Message &message, const QString &language = QLocale().name())
{
    ChatReply result;
    if (!hasQuote(message))
        return result;
    const auto &forward = message.forwarded();
    const auto  source  = forward.message();
    result.author = source.from().isValid() && !source.from().isEmpty()
        ? QCoreApplication::translate("MessageForward", "Forwarded from %1").arg(source.from().full())
        : QCoreApplication::translate("MessageForward", "Forwarded message");
    result.text = visibleText(source, language);
    result.unstyled = source.stylingDisabled();
    const auto styles = XMPP::Forwarding::textStyles(source);
    if (!styles.isEmpty() && result.text.endsWith(source.body()))
        result.styles = QByteArray(result.text.size() - styles.size(), 0) + styles;
    const auto files = XMPP::Forwarding::attachments(source);
    for (const auto &file : files) {
        if (!result.text.isEmpty())
            result.text += QLatin1Char('\n');
        result.text += attachmentSummary(file);
    }
    if (!files.isEmpty()) {
        result.unstyled = true; // Names and descriptions are always literal.
        if (!result.styles.isEmpty())
            result.styles.append(QByteArray(result.text.size() - result.styles.size(), 0));
    }
    // Include undisplayed variants but never translated UI labels or theme markup.
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    // XML and JSON disagree about null versus empty strings.
    const auto normalized = [](const QString &s) { return s.isNull() ? QStringLiteral("") : s; };
    stream << normalized(source.from().full()) << normalized(source.id()) << normalized(source.lang());
    for (const auto &fields : { source.bodyMap(), source.subjectMap() }) {
        stream << quint32(fields.size());
        for (auto it = fields.cbegin(); it != fields.cend(); ++it)
            stream << normalized(it.key()) << normalized(it.value());
    }
    stream << styles << source.stylingDisabled() << forward.timeStamp().toUTC();
    if (!files.isEmpty())
        stream << QJsonDocument(encodeAttachments(files)).toJson(QJsonDocument::Compact);
    result.contentFingerprint = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    result.timestamp = forward.timeStamp().toLocalTime();
    return result;
}

inline QString plainText(const XMPP::Message &message, const QString &language = QLocale().name())
{
    auto quoted = quote(message, language);
    if (!quoted.isValid())
        return message.body();
    quoted.text.replace(QLatin1Char('\n'), QStringLiteral("\n> "));
    // Bound attribution, not the user's text. Flatten only the one passive quote.
    auto author = quoted.author.left(256);
    if (!author.isEmpty() && author.at(author.size() - 1).isHighSurrogate())
        author.chop(1);
    auto text = author + QStringLiteral("\n> ") + quoted.text;
    if (!message.body().isEmpty())
        text += QLatin1Char('\n') + message.body();
    return text;
}

inline bool restricted(const XMPP::Message &message)
{
    for (const auto &fields : { message.bodyMap(), message.subjectMap() })
        for (const auto &text : fields)
            if (MessageFileShares::containsKey(text))
                return true;
    return message.processingHints().testFlag(XMPP::Message::NoCopy)
        || message.decryptionFailure() != XMPP::Message::DecryptionFailure::None
        || MessageFileShares::requiresEncryption(message)
        || (message.containsHTML() && MessageFileShares::containsKey(message.html().toString("span")))
        || (MessageFileShares::hasFileShares(message) && !MessageFileShares::collect(message).files.isEmpty());
}

// Only keep verified metadata for the picker. Never carry source addresses or a local path.
inline QSharedPointer<ForwardFiles> publicFiles(const XMPP::Message &message, bool filtered, bool rich)
{
    if (!MessageFileShares::hasFileShares(message) || filtered || rich || message.wasEncrypted()
        || message.containsHTML() || message.processingHints().testFlag(XMPP::Message::NoCopy)
        || message.decryptionFailure() != XMPP::Message::DecryptionFailure::None || message.reply().isValid()
        || hasQuote(message) || MessageFileShares::requiresEncryption(message)
        || message.bodyMap().size() > 1 || !message.subjectMap().isEmpty())
        return {};
    const auto shares = MessageFileShares::forDisplay(message);
    if (shares.files.isEmpty() || !shares.links.isEmpty())
        return {};
    auto result = QSharedPointer<ForwardFiles>::create();
    QString caption = message.body();
    QMap<int, int> ranges;
    for (const auto &share : shares.files) {
        if (!share.hasContentHashes() || share.previewOnly || !share.repeats.isEmpty())
            return {};
        const auto media = share.reference.mediaSharing();
        const auto file = media.file;
        if (!file.size() || !*file.size() || *file.size() > quint64(std::numeric_limits<qint64>::max()))
            return {};
        ForwardFile item;
        item.size = *file.size();
        for (const auto &hash : file.computedHashes()) {
            if (hash.type() == XMPP::Hash::Sha256 && hash.data().size() == 32 && item.sha256.isEmpty())
                item.sha256 = hash.data();
            else if (hash.type() == XMPP::Hash::Sha1 && hash.data().size() == 20 && item.sha1.isEmpty())
                item.sha1 = hash.data();
            else
                return {};
        }
        if (item.sha256.isEmpty())
            return {};
        // Use the same bounded, literal display labels as passive quotes.
        XMPP::Forwarding::Attachment labels;
        labels.name = file.name();
        labels.mediaType = file.mediaType();
        XMPP::Message clean;
        XMPP::Forwarding::setAttachments(clean, { labels });
        const auto safe = XMPP::Forwarding::attachments(clean).first();
        if (safe.name.isEmpty() || safe.name == "." || safe.name == ".." || safe.name.contains(':'))
            return {};
        item.name = safe.name;
        item.mime = safe.mediaType.isEmpty() ? QStringLiteral("application/octet-stream") : safe.mediaType;
        result->items.append(item);
        const auto &ref = share.reference;
        if (ref.begin() >= 0) {
            if (ref.end() < ref.begin() || ref.end() >= caption.size())
                return {};
            const auto token = caption.mid(ref.begin(), ref.end() - ref.begin() + 1);
            if (!media.sources.contains(token) && token != ref.uri())
                return {};
            if (ranges.contains(ref.begin()))
                return {};
            ranges.insert(ref.begin(), token.size());
        }
    }
    // Reference offsets belong to the original body. Reject overlapping ranges.
    int boundary = caption.size();
    auto it = ranges.cend();
    while (it != ranges.cbegin()) {
        --it;
        if (it.key() + it.value() > boundary)
            return {};
        caption.remove(it.key(), it.value());
        boundary = it.key();
    }
    // An unlocated source, signed URL or another attachment must not leak via a caption.
    if (caption.contains("://") || caption.contains("xmpp:", Qt::CaseInsensitive)
        || caption.contains("cid:", Qt::CaseInsensitive) || caption.contains("SIMS("))
        return {};
    result->caption = caption.trimmed();
    return result;
}

// Null asks the renderer for visible text only. A non-null empty value
// explicitly forbids forwarding, including any nested preview.
inline QString sourceText(const XMPP::Message &message, bool filtered, bool rich,
                          const QString &language = QLocale().name())
{
    if (hasQuote(message) && !XMPP::Forwarding::attachments(message.forwarded().message()).isEmpty())
        return QStringLiteral("");
    if (filtered || restricted(message) || (hasQuote(message) && restricted(message.forwarded().message())))
        return QStringLiteral("");
    if (rich && XMPP::Forwarding::textStyles(message).isEmpty())
        return message.containsHTML() ? QStringLiteral("") : QString();
    if (hasQuote(message))
        return plainText(message, language);
    const auto reply  = parseMessageReply(message);
    const auto answer = reply.bodyWithoutQuote(message.body());
    // Keep only a compatibility excerpt carried by this very message. Never
    // consult the timeline's resolved reply, which can contain private text.
    if (answer != message.body() && !answer.trimmed().isEmpty() && !reply.quote.text.isEmpty())
        return message.body();
    return answer;
}

inline XMPP::Message compose(const XMPP::Jid &to, const XMPP::Jid &from, const QString &originalId,
                             const QString &text, const QDateTime &timestamp, bool structured,
                             bool unstyled = false, const QByteArray &styles = {})
{
    if (text.trimmed().isEmpty() || MessageFileShares::containsKey(text))
        return {};
    XMPP::Message original;
    original.setFrom(from);
    original.setId(originalId);
    original.setOriginId({});
    original.setBody(text);
    original.setStylingDisabled(unstyled);
    if (structured && !styles.isEmpty())
        XMPP::Forwarding::setTextStyles(original, styles);
    if (structured && XMPP::Forwarding::projectMessage(original).isNull())
        return {};
    XMPP::Forwarding forward;
    forward.setType(XMPP::Forwarding::ForwardedMessage);
    forward.setTimeStamp(timestamp);
    forward.setMessage(original);

    XMPP::Message message(to);
    message.setType(XMPP::Message::Type::Chat);
    message.setForwarded(forward);
    if (!structured) {
        message.setBody(plainText(message));
        message.setStylingDisabled(unstyled);
        message.setForwarded({});
    }
    return message;
}

// The destination publication is an ordinary outer share. Only attribution
// and the selected caption belong to the inert quote.
inline XMPP::Message withPublications(const XMPP::Message &quote, const ForwardFiles &files,
                                      const QMap<int, XMPP::Reference> &uploads, const XMPP::Features &peer)
{
    if (quote.isNull() || uploads.isEmpty() || uploads.size() != files.items.size())
        return {};
    for (int i = 0; i < files.items.size(); ++i) {
        const auto &file = files.items.at(i);
        const auto upload = uploads.value(i);
        if (!upload.isValid() || !upload.mediaSharing().isValid())
            return {};
        const auto media = upload.mediaSharing();
        const QUrl url(upload.uri(), QUrl::StrictMode);
        if (media.file.hash(XMPP::Hash::Sha256).data() != file.sha256 || media.file.size() != file.size
            || !url.isValid() || url.scheme() != QLatin1String("https") || url.host().isEmpty()
            || !url.userInfo().isEmpty() || url.hasFragment() || media.sources != QStringList { upload.uri() })
            return {};
    }
    auto message = MessageFileShares::composePlain(quote.body(), uploads, {}, peer);
    if (message.fileSharings().size() != uploads.size() || MessageFileShares::requiresEncryption(message))
        return {};
    message.setTo(quote.to());
    message.setType(quote.type());
    message.setStylingDisabled(quote.stylingDisabled());
    message.setForwarded(quote.forwarded());
    return message;
}
} // namespace MessageForward
