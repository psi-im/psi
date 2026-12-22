// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "iris/xmpp_status.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <optional>

// Only an authoritative vcard-temp result or successful legacy upload
// establishes XEP-0153 state. A merged address book entry cannot do that.
class OwnAvatarPresence {
public:
    void reset()
    {
        ++revision_;
        hash_.reset();
    }

    quint64 revision() const { return revision_; }
    const std::optional<QByteArray> &hash() const { return hash_; }

    // Decorate only the outgoing copy. The account status can be reused
    // for reconnects or copied to a different account.
    XMPP::Status forPresence(XMPP::Status status) const
    {
        if (hash_)
            status.setPhotoHash(*hash_);
        return status;
    }

    bool update(quint64 revision, const QByteArray &photo)
    {
        if (revision != revision_)
            return false;
        // Even an unchanged upload supersedes a pending login IQ.
        ++revision_;
        const auto hash = photo.isEmpty() ? QByteArray() : QCryptographicHash::hash(photo, QCryptographicHash::Sha1);
        if (hash_ == hash)
            return false;
        hash_ = hash;
        return true;
    }

private:
    quint64                   revision_ = 0;
    std::optional<QByteArray> hash_;
};
