// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "iris/xmpp_vcard4.h"
#include <optional>
#include <QList>
#include <QObject>
#include <QStringList>
#include <functional>

namespace XMPP {
class Task;
}

namespace VCardPublication {

XMPP::VCard4::VCard profileWithName(const QString &fullName);

// Report exactly one completion, after every requested store has replied.
void watchWrites(QObject *context, const QList<XMPP::Task *> &writes,
                 std::function<void(const QStringList &)> finished);

bool sameProfile(const XMPP::VCard4::VCard &baseline, const XMPP::VCard4::VCard &current);

struct Targets {
    bool pep;
    bool legacy;
};

// A missing item is a successful read of an empty card. A disengaged
// optional means we have no evidence about the contents of that store.
struct Snapshot {
    std::optional<XMPP::VCard4::VCard> pep;
    std::optional<XMPP::VCard4::VCard> legacy;
};

enum class Check { Unavailable, Changed, Ready };
Check checkPublication(Targets targets, const Snapshot &opened, const Snapshot &current,
                       const XMPP::VCard4::VCard &shown, const XMPP::VCard4::VCard &merged);

inline Targets targets(bool room, bool pep, bool conversion)
{
    if (room || !pep)
        return { false, true };
    return { true, !conversion };
}

} // namespace VCardPublication
