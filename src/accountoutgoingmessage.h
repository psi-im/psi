// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <functional>
#include <iris/xmpp_client.h>
#include <iris/xmpp_encryption.h>
#include <iris/xmpp_message.h>
#include <iris/xmpp_stanza.h>
#include <iris/xmpp_stream.h>

// Mediated MUC invitations are addressed to the room service, not to an
// encryption peer. The service must be able to read the MUC user extension.
// Groupchat payloads use their own explicit encryption path.
inline bool usesAutomaticContactEncryption(const XMPP::Message &message)
{
    return message.xencrypted().isEmpty() && message.type() != XMPP::Message::Type::Groupchat
        && message.mucInvites().isEmpty();
}

// Prepare direct messages using Iris's typed protection policy, but leave
// dispatch to the caller so it can recheck authorization after encryption.
inline XMPP::EncryptionJob *encryptOutgoingMessage(XMPP::Client *client, XMPP::Message &message,
                                                    XMPP::EncryptedSession *session, XMPP::EncryptionContext operation)
{
    if (!client->hasStream()) {
        auto *job = new XMPP::EncryptionJob(client->encryptionManager());
        job->fail(XMPP::EncryptionJob::Error::NetworkError, QStringLiteral("No active XMPP stream"));
        return job;
    }
    if (message.id().isEmpty())
        message.setId(client->genUniqueId());
    const auto stanza = message.toStanza(&client->stream());
    message.setWasEncrypted(true);
    message.setEncryptionProtocol(session->methodId());
    operation.requireFullContent |= message.requiresFullContentEncryption();
    return session->encrypt(stanza.element(), operation);
}

inline bool dispatchEncryptedMessage(XMPP::Client *client, XMPP::Stream *originalStream,
                                     XMPP::EncryptionJob *job, const std::function<bool()> &authorize)
{
    if (!job->success() || job->stanza().isNull() || !originalStream || !client->hasStream()
        || &client->stream() != originalStream || (authorize && !authorize()))
        return false;
    client->send(job->stanza());
    return true;
}
