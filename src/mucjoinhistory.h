/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <QDateTime>

namespace MucJoinHistory {
// Iris serializes the last received time as (time + 1s) at second precision.
// Request the boundary second as well: several room messages can share it.
// A bad future timestamp must not suppress the entire join backlog.
inline QDateTime irisSince(const QDateTime &last, const QDateTime &now)
{
    return last.isValid() && last <= now ? last.toUTC().addSecs(-1) : QDateTime();
}
}
