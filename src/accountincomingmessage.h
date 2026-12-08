// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <iris/xmpp_encryption.h>
#include <iris/xmpp_message.h>
#include <functional>
#include <optional>

namespace XMPP {
class Client;
}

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
    Content content(const XMPP::Message &display) const;
    using LiveRttDispatch = std::function<void(bool protectedRtt, bool authenticatedFinalBody)>;
    void dispatchLiveRtt(const XMPP::Message &display, const LiveRttDispatch &dispatch) const;
    // True for live direct messages carrying ordinary user text.
    bool isLiveDirectMessage() const;
    bool isPlaintextDirectMessage() const;

    XMPP::Message                           message;
    std::optional<XMPP::EncryptionMetadata> encryption;
};
