#ifndef CONTACTCAPABILITIESACCESSOR_H
#define CONTACTCAPABILITIESACCESSOR_H

#include <QMetaObject>
#include <QStringList>
#include <QtPlugin>

#include <functional>

// Optional interface: existing ContactInfoAccessingHost ABIs remain unchanged.
class ContactCapabilitiesAccessingHost {
public:
    virtual ~ContactCapabilitiesAccessingHost() = default;

    // Read the cached, verified features of exactly this JID on this account.
    // No network requests are made. False means unavailable; features is
    // cleared in that case. A known empty feature list returns true.
    virtual bool contactCapabilities(int account, const QString &jid, QStringList &features) const = 0;

    // Request discovery for the currently advertised caps of exactly this JID.
    // The existing CapsManager coalesces requests for the same verification
    // tuple. No request is needed if the verified result is already cached.
    // The completion is called on a later caps change (true for a verified
    // result, false if the announcement changed). Network errors may produce no
    // notification; the caller should bound the wait and disconnect on timeout.
    // An invalid connection means there is nothing to wait for. The context
    // owns the connection; disconnect it when the selection changes or the
    // request is no longer needed. Call and handle completion on the GUI thread.
    using Completion = std::function<void(bool available, const QStringList &features)>;
    virtual QMetaObject::Connection requestContactCapabilities(int account, const QString &jid, QObject *context,
                                                               Completion completion) = 0;
};

Q_DECLARE_INTERFACE(ContactCapabilitiesAccessingHost, "org.psi-im.ContactCapabilitiesAccessingHost/0.2")

class ContactCapabilitiesAccessor {
public:
    virtual ~ContactCapabilitiesAccessor() = default;
    virtual void setContactCapabilitiesAccessingHost(ContactCapabilitiesAccessingHost *host) = 0;
};

Q_DECLARE_INTERFACE(ContactCapabilitiesAccessor, "org.psi-im.ContactCapabilitiesAccessor/0.2")

#endif // CONTACTCAPABILITIESACCESSOR_H
