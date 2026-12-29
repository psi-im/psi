// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <iris/xmpp_encryption.h>
#include <iris/xmpp_message.h>
#include <functional>
#include <optional>

namespace XMPP {
class Client;
}

enum class RttDelivery { None, Plain, Protected, Final };

// Retain authenticated encryption context while a message waits behind an
// asynchronous OpenPGP decryption. EME labels alone do not establish this context.
struct AccountIncomingMessage {
    explicit AccountIncomingMessage(const XMPP::Message &message, const XMPP::EncryptionMetadata *metadata = nullptr);

    // The caller applies the account's receipt/subscription policy first.
    using ReceiptSent = std::function<void(const XMPP::Message &, const QString &ciphertextFingerprint)>;
    void sendReceipt(XMPP::Client *client, ReceiptSent encryptedSent = {}) const;
    const XMPP::EncryptionMetadata *liveEncryption() const;
    struct Content {
        bool normal;
        bool liveRtt;
    };
    // Classification at intake, before application-level message type overrides.
    Content content() const { return content_; }
    RttDelivery rttDelivery() const { return rttDelivery_; }
    // Split live state from ordinary delivery before it can enter a retry queue.
    std::optional<AccountIncomingMessage> takeTransientRtt();
    // Keep returned payloads out of receipt, edit and retraction handling.
    XMPP::Message errorNotice() const;
    bool isRoomDecline() const;
    static bool isMarkedRoomPrivate(const XMPP::Message &message);
    bool isReceivedRoomPrivateCarbon() const;
    // True for live direct messages carrying ordinary user text.
    bool isLiveDirectMessage() const;
    bool isPlaintextDirectMessage() const;
    // No value keeps the current selection. An empty method requests plaintext.
    std::optional<QString> directReplyMethod(bool followPeer, const XMPP::Jid &local) const;
    // Accepted direct text that is safe to expose to a live relay observer.
    bool isRelayableText() const;
    // Protocol observations must be original live plaintext, not forwarded,
    // replayed, decrypted, or a message with a decryption error.
    bool isLivePlaintextProtocolMessage() const;

    XMPP::Message                           message;
    QString                                 mucAuthor; // Captured before asynchronous delivery.
    std::optional<XMPP::EncryptionMetadata> encryption;

private:
    RttDelivery classifyRttDelivery() const;
    Content content_;
    RttDelivery rttDelivery_;
};
