// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QtPlugin>
#include <QString>

// GUI thread. A successful call queues a local note, subject to the account
// and contact history policy. No stanza, notification or MAM identity is created.
class HistoryAccessingHost {
public:
    virtual ~HistoryAccessingHost() = default;
    virtual bool appendTemporaryNote(int account, const QString &bareJid, const QString &text,
                                     int lifetimeSeconds) = 0;
};

class HistoryAccessor {
public:
    virtual ~HistoryAccessor() = default;
    virtual void setHistoryAccessingHost(HistoryAccessingHost *host) = 0;
};

Q_DECLARE_INTERFACE(HistoryAccessor, "org.psi-im.HistoryAccessor/0.1")
Q_DECLARE_INTERFACE(HistoryAccessingHost, "org.psi-im.HistoryAccessingHost/0.1")
