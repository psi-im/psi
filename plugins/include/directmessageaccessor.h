// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef DIRECTMESSAGEACCESSOR_H
#define DIRECTMESSAGEACCESSOR_H

#include <QString>
#include <QtPlugin>

// A live, accepted one-to-one text message, after decryption and filtering.
// No history, carbons, room messages or protocol-only messages are observed.
struct PluginDirectMessage {
    QString from;
    QString fromBare;
    QString id;
    QString body;
    // Reply routing metadata is omitted when body-only encryption does not authenticate it.
    QString replyId;
    QString replyToBare;
    bool encrypted = false;
};

class DirectMessageAccessingHost {
public:
    virtual ~DirectMessageAccessingHost() = default;
    // Normalize a user JID, or return an empty string for invalid addresses.
    virtual QString normalizeDirectJid(const QString &jid) const = 0;
    // Submit an ordinary chat message through the account's encryption policy.
    // If requireEncryption is true, never submit plaintext. An empty result
    // means immediate rejection; a nonempty ID is not a delivery receipt.
    virtual QString sendDirectMessage(int account, const QString &jid, const QString &body,
                                      bool requireEncryption) = 0;
};
Q_DECLARE_INTERFACE(DirectMessageAccessingHost, "org.psi-im.DirectMessageAccessingHost/0.1")

class DirectMessageAccessor {
public:
    virtual ~DirectMessageAccessor() = default;
    virtual void setDirectMessageAccessingHost(DirectMessageAccessingHost *host) = 0;
    // Observation only: the original message continues through Psi normally.
    virtual void incomingDirectMessage(int account, const PluginDirectMessage &message) = 0;
};
Q_DECLARE_INTERFACE(DirectMessageAccessor, "org.psi-im.DirectMessageAccessor/0.1")
#endif
