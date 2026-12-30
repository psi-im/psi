/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QByteArray>
#include <QStringList>
#include <optional>

namespace RosterCsv {
struct Contact {
    QString     jid;
    QString     name;
    QStringList groups;
};

QByteArray                   encode(const QList<Contact> &contacts);
std::optional<QList<Contact>> decode(QByteArray data);
}
