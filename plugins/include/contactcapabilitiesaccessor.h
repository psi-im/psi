#ifndef CONTACTCAPABILITIESACCESSOR_H
#define CONTACTCAPABILITIESACCESSOR_H

#include <QStringList>
#include <QtPlugin>

// Optional interface: existing ContactInfoAccessingHost ABIs remain unchanged.
class ContactCapabilitiesAccessingHost {
public:
    virtual ~ContactCapabilitiesAccessingHost() = default;

    // Read the cached, verified features of exactly this JID on this account.
    // No network requests are made. False means unavailable; features is
    // cleared in that case. A known empty feature list returns true.
    virtual bool contactCapabilities(int account, const QString &jid, QStringList &features) const = 0;
};

Q_DECLARE_INTERFACE(ContactCapabilitiesAccessingHost, "org.psi-im.ContactCapabilitiesAccessingHost/0.1")

class ContactCapabilitiesAccessor {
public:
    virtual ~ContactCapabilitiesAccessor() = default;
    virtual void setContactCapabilitiesAccessingHost(ContactCapabilitiesAccessingHost *host) = 0;
};

Q_DECLARE_INTERFACE(ContactCapabilitiesAccessor, "org.psi-im.ContactCapabilitiesAccessor/0.1")

#endif // CONTACTCAPABILITIESACCESSOR_H
