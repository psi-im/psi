// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "iris/xmpp_jid.h"
#include <QList>

namespace UriAccount {
template <typename Account>
Account *find(const QList<Account *> &enabled, const XMPP::Jid &requested)
{
    if (!requested.isValid() || requested.node().isEmpty() || !requested.resource().isEmpty())
        return nullptr;
    Account *match = nullptr;
    for (auto *account : enabled) {
        if (!account->jid().compare(requested, false))
            continue;
        if (match)
            return nullptr;
        match = account;
    }
    return match;
}
} // namespace UriAccount
