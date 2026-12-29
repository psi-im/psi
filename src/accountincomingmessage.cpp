// SPDX-License-Identifier: GPL-2.0-or-later
#include "accountincomingmessage.h"
#include "historyarchivevalues.h"
#include "messagefileshares.h"

#include <iris/xmpp_client.h>
#include <iris/xmpp_forwarding.h>

namespace {
AccountIncomingMessage::Content classifyContent(const XMPP::Message &message)
{
    using namespace XMPP;
    const auto display = message.displayMessage();
    const auto body = display.body();
    const bool liveRtt = body.isEmpty()
        && ((display.type() == Message::Type::Chat && (display.rtt().has_value() || !body.isNull()))
            || (display.type() == Message::Type::Normal && !body.isNull()))
        && !display.spooled() && !display.hasMUCUser()
        && display.xencrypted().isEmpty() && message.decryptionFailure() == Message::DecryptionFailure::None
        && message.forwarded().type() == Forwarding::ForwardedNone;
    const bool normal = display.type() == Message::Type::Error || !body.isEmpty() || display.containsHTML()
        || MessageFileShares::hasFileShares(display)
        || !display.invite().isEmpty() || display.containsEvents() || display.chatState() != StateNone
        || !display.mucDecline().isNull() || !display.subject().isNull() || !display.rosterExchangeItems().isEmpty()
        || !display.mucInvites().isEmpty()
        || !display.getForm().fields().empty() || display.messageReceipt() != ReceiptNone
        || !display.displayedMarkerId().isEmpty() || !display.getMUCStatuses().isEmpty()
        || !display.reactions().targetId.isEmpty() || !display.retraction().isEmpty() || display.reply().isValid();
    return { normal, liveRtt };
}
} // namespace

AccountIncomingMessage::AccountIncomingMessage(const XMPP::Message &message, const XMPP::EncryptionMetadata *metadata) :
    message(message), content_(classifyContent(message))
{
    if (metadata && !metadata->methodId.isEmpty())
        encryption = *metadata;
    rttDelivery_ = classifyRttDelivery();
}

std::optional<AccountIncomingMessage> AccountIncomingMessage::takeTransientRtt()
{
    if (!content_.normal || rttDelivery_ == RttDelivery::None)
        return std::nullopt;

    const auto display = message.displayMessage();
    // Do not copy the final body, receipt, subject or any other ordinary
    // payload into the transient event. In particular, a final body is only
    // a marker to retire the live draft, not permission to display history.
    XMPP::Message transient(display.to());
    transient.setFrom(display.from());
    transient.setType(XMPP::Message::Type::Chat);
    transient.setId(display.id());
    if (rttDelivery_ != RttDelivery::Final) {
        if (const auto packet = display.rtt())
            transient.setRtt(packet->event, packet->sequence, packet->actions, packet->id);
        if (!display.body().isNull())
            transient.setBody(QStringLiteral(""));
    }
    AccountIncomingMessage result(transient);
    result.content_ = { false, true };
    result.rttDelivery_ = rttDelivery_;
    rttDelivery_ = RttDelivery::None;
    // A direct stanza's live packet must not persist with its ordinary part.
    message.clearRtt();
    return result;
}

const XMPP::EncryptionMetadata *AccountIncomingMessage::liveEncryption() const
{
    if (!encryption || encryption->details.value(QStringLiteral("archiveReplay")).toBool()
        || encryption->details.value(QStringLiteral("localMucEcho")).toBool())
        return nullptr;
    return &*encryption;
}

RttDelivery AccountIncomingMessage::classifyRttDelivery() const
{
    using namespace XMPP;
    const auto display = message.displayMessage();
    const bool chat = display.type() == Message::Type::Chat;
    if ((!chat && display.type() != Message::Type::Normal) || display.spooled() || display.hasMUCUser()
        || !display.xencrypted().isEmpty() || message.decryptionFailure() != Message::DecryptionFailure::None
        || !display.replaceId().isEmpty() || message.forwarded().type() != Forwarding::ForwardedNone)
        return RttDelivery::None;
    const auto *metadata = liveEncryption();
    if (metadata) {
        if (!metadata->protocolOnly && !display.body().isNull())
            return RttDelivery::Final;
        return chat && metadata->fullContentAuthenticated && display.rtt() ? RttDelivery::Protected : RttDelivery::None;
    }
    if (encryption || message.wasEncrypted() || display.wasEncrypted())
        return RttDelivery::None;
    if (!display.body().isEmpty())
        return RttDelivery::Final;
    return (chat && display.rtt()) || !display.body().isNull() ? RttDelivery::Plain : RttDelivery::None;
}

bool AccountIncomingMessage::isMarkedRoomPrivate(const XMPP::Message &message)
{
    const auto dm = message.displayMessage();
    return dm.type() == XMPP::Message::Type::Chat && dm.hasMUCUser() && !message.displayJid().resource().isEmpty();
}

bool AccountIncomingMessage::isReceivedRoomPrivateCarbon() const
{
    return message.forwarded().type() == XMPP::Forwarding::ForwardedCarbonsReceived && isMarkedRoomPrivate(message);
}

XMPP::Message AccountIncomingMessage::errorNotice() const
{
    const auto original = message.displayMessage();
    Q_ASSERT(original.type() == XMPP::Message::Type::Error);
    const auto error = original.error();
    const auto description = error.description();
    QStringList lines { description.first, description.second, error.text };
    lines.removeAll(QString());
    if (!original.body().isEmpty())
        lines << QStringLiteral("------") << original.body();

    // An error can echo the entire original stanza, including its ID.
    // It is a separate event and must not acquire that message's identity.
    XMPP::Message notice(original.to());
    notice.setFrom(original.from());
    notice.setType(XMPP::Message::Type::Error);
    notice.setTimeStamp(original.timeStamp());
    notice.setSpooled(original.spooled());
    notice.setProcessingHints(original.processingHints());
    notice.setError(error);
    notice.setBody(lines.join(QLatin1Char('\n')));
    return notice;
}

bool AccountIncomingMessage::isRoomDecline() const
{
    const auto dm = message.displayMessage();
    return message.forwarded().type() == XMPP::Forwarding::ForwardedNone && !message.mamResult().isValid()
        && !dm.spooled() && !dm.from().node().isEmpty()
        && dm.type() == XMPP::Message::Type::Normal && dm.from().isValid() && dm.from().resource().isEmpty()
        && !dm.mucDecline().from().isEmpty() && dm.mucDecline().from().isValid();
}

bool AccountIncomingMessage::isLiveDirectMessage() const
{
    const auto display = message.displayMessage();
    if (display.spooled())
        return false;
    const auto forwarding = message.forwarded().type();
    if (forwarding != XMPP::Forwarding::ForwardedNone
        && forwarding != XMPP::Forwarding::ForwardedCarbonsReceived)
        return false;
    if (display.type() != XMPP::Message::Type::Chat
        && display.type() != XMPP::Message::Type::Normal)
        return false;
    // Do not change session policy based on chat states, receipts, forms,
    // or a message with only a subject/URL and no ordinary user text.
    return !display.body().isEmpty();
}

bool AccountIncomingMessage::isRelayableText() const
{
    using namespace XMPP;
    const auto dm = message.displayMessage();
    if (!isLiveDirectMessage() || message.forwarded().type() != Forwarding::ForwardedNone
        || message.mamResult().isValid() || !dm.from().isValid() || dm.from().node().isEmpty()
        || dm.hasMUCUser() || message.decryptionFailure() != Message::DecryptionFailure::None
        || dm.decryptionFailure() != Message::DecryptionFailure::None
        || !dm.replaceId().isEmpty() || !dm.retraction().isEmpty() || !dm.reactions().targetId.isEmpty()
        || !dm.invite().isEmpty() || !dm.mucInvites().isEmpty() || !dm.rosterExchangeItems().isEmpty()
        || !dm.getForm().fields().empty() || dm.messageReceipt() == ReceiptReceived
        || !dm.displayedMarkerId().isEmpty() || MessageFileShares::hasFileShares(dm)
        || (dm.processingHints() & (Message::NoCopy | Message::NoStore | Message::NoPermanentStore)))
        return false;
    const auto *metadata = liveEncryption();
    return metadata ? !metadata->protocolOnly
                    : !encryption && !message.wasEncrypted() && !dm.wasEncrypted()
                          && dm.xencrypted().isEmpty() && dm.encryptionProtocol().isEmpty();
}

bool AccountIncomingMessage::isPlaintextDirectMessage() const
{
    return !encryption && !message.wasEncrypted() && !message.displayMessage().wasEncrypted() && isLiveDirectMessage();
}

std::optional<QString> AccountIncomingMessage::directReplyMethod(bool followPeer, const XMPP::Jid &local) const
{
    if (!followPeer || !isLiveDirectMessage())
        return std::nullopt;
    // In a self-chat only another resource can set our reply preference.
    // A server echo may omit the recipient or outlive the recent ID cache.
    const auto dm = message.displayMessage();
    if (dm.from().compare(local, false)
        && (dm.from().resource().isEmpty() || dm.from() == local || local.resource().isEmpty()
            || (!dm.to().isEmpty() && !dm.to().compare(local, false)) || message.mamResult().isValid()
            || dm.decryptionFailure() != XMPP::Message::DecryptionFailure::None))
        return std::nullopt;
    if (const auto *metadata = liveEncryption(); metadata && !metadata->methodId.isEmpty())
        return metadata->methodId;
    // A file announcement can carry a compatibility URL or caption in the
    // clear even while the contact continues using encrypted chat.
    if (isPlaintextDirectMessage() && !MessageFileShares::hasFileShares(message.displayMessage()))
        return QString();
    return std::nullopt;
}

bool AccountIncomingMessage::isLivePlaintextProtocolMessage() const
{
    const auto display = message.displayMessage();
    return isPlaintextDirectMessage() && message.forwarded().type() == XMPP::Forwarding::ForwardedNone
        && !message.from().isEmpty() && display.from().isValid() && display.xencrypted().isEmpty()
        && display.encryptionProtocol().isEmpty() && display.decryptionFailure() == XMPP::Message::DecryptionFailure::None
        && display.replaceId().isEmpty() && display.mucInvites().isEmpty() && display.invite().isEmpty()
        && display.rosterExchangeItems().isEmpty();
}

void AccountIncomingMessage::sendReceipt(XMPP::Client *client, ReceiptSent encryptedSent) const
{
    // The original recipient resource owns the delivery receipt.
    if (isReceivedRoomPrivateCarbon())
        return;
    const auto request = message.displayMessage();
    if (!client || !client->hasStream() || request.messageReceipt() != XMPP::ReceiptRequest || request.id().isEmpty())
        return;

    XMPP::Message receipt(request.from());
    receipt.setId(client->genUniqueId());
    receipt.setMessageReceiptId(request.id());
    receipt.setMessageReceipt(XMPP::ReceiptReceived);
    // A protocol reply follows this request, independently of the user's
    // per-contact preference for newly composed messages.
    if (!encryption) {
        client->sendMessage(receipt);
        return;
    }
    using Manager = XMPP::EncryptionManager;
    const auto policy = client->encryptionManager()->notificationPolicy(
        encryption->methodId, Manager::Notification::DeliveryReceipt);
    if (policy == Manager::NotificationPolicy::Suppress)
        return;
    if (policy == Manager::NotificationPolicy::Plaintext) {
        // Only acknowledge successfully decrypted live direct messages.
        // This is an explicit protocol reply, never a fallback on failure.
        if (!liveEncryption() || !isLiveDirectMessage()
            || message.forwarded().type() != XMPP::Forwarding::ForwardedNone)
            return;
        receipt.setCarbonsPrivate(true);
        receipt.setProcessingHints(XMPP::Message::NoCopy | XMPP::Message::NoPermanentStore);
        client->sendMessage(receipt);
        return;
    }
    auto *job = client->replyEncrypted(receipt.toStanza(&client->stream()).element(), *encryption);
    receipt.setWasEncrypted(true);
    receipt.setEncryptionProtocol(encryption->methodId);
    const auto finish = [job, receipt, encryptedSent = std::move(encryptedSent)] {
        job->deleteLater();
        if (job->success() && encryptedSent)
            encryptedSent(receipt,
                          HistoryArchive::ciphertextIdentity(job->metadata().methodId,
                                                             job->metadata().ciphertextFingerprint));
    };
    if (job->isFinished())
        finish();
    else
        QObject::connect(job, &XMPP::EncryptionJob::finished, job, finish);
}
