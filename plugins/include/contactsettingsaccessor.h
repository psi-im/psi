// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QtPlugin>
#include <QVariant>

// GUI thread only. Keys are private to the calling plugin and account.
// A missing value is invalid. Pass an invalid value to remove a setting.
class ContactSettingsAccessingHost {
public:
    enum class Lifetime { Session, Roster, Persistent, Expiring };
    virtual ~ContactSettingsAccessingHost() = default;
    virtual QVariant contactOption(int account, const QString &bareJid, const QString &key) const = 0;
    virtual bool setContactOption(int account, const QString &bareJid, const QString &key, const QVariant &value,
                                  Lifetime lifetime = Lifetime::Roster, qint64 expiresUtcMs = 0) = 0;
};

class ContactSettingsAccessor {
public:
    virtual ~ContactSettingsAccessor() = default;
    virtual void setContactSettingsAccessingHost(ContactSettingsAccessingHost *host) = 0;
    virtual void contactOptionChanged(int, const QString &, const QString &) { }
};

Q_DECLARE_INTERFACE(ContactSettingsAccessor, "org.psi-im.ContactSettingsAccessor/0.1")
Q_DECLARE_INTERFACE(ContactSettingsAccessingHost, "org.psi-im.ContactSettingsAccessingHost/0.1")
