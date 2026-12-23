// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QStringList>
#include <functional>

namespace XMPP {
class Task;
namespace VCard4 {
    class VCard;
}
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

inline Targets targets(bool room, bool pep, bool conversion)
{
    if (room || !pep)
        return { false, true };
    return { true, !conversion };
}

} // namespace VCardPublication
