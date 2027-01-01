/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "vcardfactory.h"
#include "vcardpublication.h"
#include "iris/xmpp_task.h"

#include "iris/xmpp_vcard.h"
#include "iris/xmpp_vcard4.h"

#include <QCoreApplication>
#include <QDomDocument>
#include <QFile>
#include <QMimeDatabase>
#include <QSet>

// Keep cache read and vCard field merging in one translation unit. Tests use
// these production private methods with real Iris without linking all of Psi.
// Only full, non-MUC requests consult the account's modern PEP vCard store.
// Caps advertised by a client's resources say nothing about that store.
bool VCardFactory::shouldFetchModern(Flags flags)
{
    return !(flags & (PhotoOnly | ForceVCardTemp | MucRoom | MucUser));
}

XMPP::VCard4::VCard VCardFactory::readCachedVCard(const QString &fileName)
{
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly))
        return {};

    XMPP::VCard4::VCard card = XMPP::VCard4::VCard::fromDevice(&file);
    if (!card) {
        file.seek(0);
        QDomDocument doc;
#if QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
        const bool parsed = doc.setContent(&file, false);
#else
        const auto parsed = doc.setContent(&file);
#endif
        if (parsed) {
            const XMPP::VCard legacy = XMPP::VCard::fromXml(doc.documentElement());
            if (!legacy.isNull())
                card.fromVCardTemp(legacy);
        }
    }
    return card;
}

// XEP-0292 and XEP-0054 expose separate account-level stores. Modern
// values take precedence; legacy values supplement missing modern fields.
void VCardFactory::supplementFromLegacy(XMPP::VCard4::VCard &modern, const XMPP::VCard4::VCard &legacy)
{
    if (!legacy)
        return;
    if (!modern || modern.isEmpty()) {
        modern = legacy;
        return;
    }
    // Iris vCard4 uses explicitly shared data: its setters do not detach.
    // Never mutate an unrelated cached copy when supplementing a card.
    modern.detach();
    if (modern.fullName().isEmpty()) modern.setFullName(legacy.fullName());
    if (modern.names().data.isEmpty()) modern.setNames(legacy.names());
    if (modern.nickName().isEmpty()) modern.setNickName(legacy.nickName());
    // Prefer a directly usable legacy PHOTO over a modern URI-only image.
    if (modern.photo().isEmpty()
        || (QByteArray(modern.photo()).isEmpty() && !QByteArray(legacy.photo()).isEmpty()))
        modern.setPhoto(legacy.photo());
    if (modern.emails().isEmpty()) modern.setEmails(legacy.emails());
    if (modern.phones().isEmpty()) modern.setPhones(legacy.phones());
    if (modern.addresses().isEmpty()) modern.setAddresses(legacy.addresses());
    if (modern.org().isEmpty()) modern.setOrg(legacy.org());
    if (modern.title().isEmpty()) modern.setTitle(legacy.title());
    if (modern.role().isEmpty()) modern.setRole(legacy.role());
    if (modern.note().isEmpty()) modern.setNote(legacy.note());
    if (modern.urls().isEmpty()) modern.setUrls(legacy.urls());
    if (QString(modern.bday()).isEmpty()) modern.setBday(legacy.bday());
    if (modern.gender() == VCard4::Gender::Undefined && legacy.gender() != VCard4::Gender::Undefined)
        modern.setGender(legacy.gender());
    if (modern.genderComment().isEmpty() && !legacy.genderComment().isEmpty())
        modern.setGenderComment(legacy.genderComment());
    if (modern.categories().isEmpty()) modern.setCategories(legacy.categories());
    if (modern.logo().isEmpty()) modern.setLogo(legacy.logo());
    if (modern.impp().isEmpty()) modern.setImpp(legacy.impp());
    if (modern.timeZone().isEmpty()) modern.setTimeZone(legacy.timeZone());
}

// vcard-temp can return the entire contact card even for an avatar refresh.
// Only the PHOTO field may change during such refreshes.
bool VCardFactory::applyLegacyPhoto(XMPP::VCard4::VCard &cached, const XMPP::VCard4::VCard &legacy)
{
    const auto photo = legacy.photo();
    if (photo.isEmpty())
        return false;
    if (cached)
        cached.detach();
    cached.setPhoto(photo);
    return true;
}

// After a confirmed write the chosen fields win, but the published legacy
// PHOTO is authoritative. A photo-only edit keeps the merged address book.
bool VCardFactory::applyPublishedCard(VCard4::VCard &card, const XMPP::VCard &published, bool photoOnly)
{
    if (!published)
        return false;
    if (!card)
        card.fromVCardTemp(published);
    else if (!published.photoURI().isEmpty() && published.photo().isEmpty()) {
        card.detach();
        card.setPhoto(VCard4::UriValue(published.photoURI()));
    } else {
        const bool changed = replacePhoto(card, published.photo());
        return changed || !photoOnly;
    }
    return true;
}

// A converted PEP avatar updates only the existing card's PHOTO field.
// Never create a partial contact record or mutate other shared snapshots.
bool VCardFactory::replacePhoto(XMPP::VCard4::VCard &cached, const QByteArray &photo)
{
    if (!cached || (photo.isEmpty() ? cached.photo().isEmpty() : QByteArray(cached.photo()) == photo))
        return false;
    cached.detach();
    if (photo.isEmpty())
        cached.setPhoto(VCard4::PAdvUris {});
    else
        cached.setPhoto(VCard4::UriValue(photo, QMimeDatabase().mimeTypeForData(photo).name()));
    return true;
}

QDomElement VCardPublication::nickPayload(QDomDocument &doc, const QString &nick)
{
    auto payload = doc.createElementNS(QStringLiteral("http://jabber.org/protocol/nick"), QStringLiteral("nick"));
    payload.appendChild(doc.createTextNode(nick));
    return payload;
}

QDomElement VCardPublication::withNickname(const QDomElement &original, const QString &nick)
{
    const auto ns = QStringLiteral("vcard-temp");
    if (original.namespaceURI() != ns || original.localName() != QLatin1String("vCard"))
        return {};
    // JT_VCard::edit skips the SET when we return the original node. Check
    // the actual value after PEP publication, not the avatar conversion flag.
    auto card = original.cloneNode(true).toElement();
    auto doc = card.ownerDocument();
    auto field = doc.createElementNS(ns, QStringLiteral("NICKNAME"));
    field.appendChild(doc.createTextNode(nick));
    for (auto child = card.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        if (child.namespaceURI() != ns || child.localName() != QLatin1String("NICKNAME"))
            continue;
        if (nick.isEmpty()) {
            card.removeChild(child);
            return card;
        }
        if (child.text() == nick)
            return original;
        card.replaceChild(field, child);
        return card;
    }
    if (nick.isEmpty())
        return original;
    card.appendChild(field);
    return card;
}

// Edit the server XML directly. Round-tripping through the profile form
// would drop extensions, aliases and parameters it cannot represent.
QDomElement VCardPublication::withModernNickname(const QDomElement &original, const QString &nick)
{
    const auto ns = QStringLiteral("urn:ietf:params:xml:ns:vcard-4.0");
    if (original.namespaceURI() != ns || original.localName() != QLatin1String("vcard"))
        return {};
    auto card = original.cloneNode(true).toElement();
    auto doc = card.ownerDocument();
    QDomElement primary;
    int preference = 0;
    for (auto child = card.firstChildElement(); !child.isNull();) {
        auto next = child.nextSiblingElement();
        if (child.namespaceURI() == ns && child.localName() == QLatin1String("nickname")) {
            if (nick.isEmpty()) {
                card.removeChild(child);
            } else {
                // Follow Iris TaggedList::preferred(), including tie order.
                const auto pref = child.firstChildElement(QStringLiteral("parameters"))
                                      .firstChildElement(QStringLiteral("pref")).text().toInt();
                if (primary.isNull() || pref < preference) {
                    primary = child;
                    preference = pref;
                }
            }
        }
        child = next;
    }
    if (nick.isEmpty())
        return card.childNodes().count() == original.childNodes().count() ? original : card;
    if (primary.isNull()) {
        primary = doc.createElementNS(ns, QStringLiteral("nickname"));
        card.appendChild(primary);
    }
    auto text = doc.createElementNS(ns, QStringLiteral("text"));
    text.appendChild(doc.createTextNode(nick));
    for (auto value = primary.firstChildElement(); !value.isNull(); value = value.nextSiblingElement()) {
        if (value.namespaceURI() != ns || value.localName() != QLatin1String("text"))
            continue;
        if (value.text() == nick)
            return original;
        primary.replaceChild(text, value);
        return card;
    }
    primary.appendChild(text);
    return card;
}

XMPP::VCard4::VCard VCardPublication::profileWithName(const QString &fullName)
{
    // A default-constructed card has no XML payload. Clearing the last field
    // must publish a vCard element without adding an empty <fn/> property.
    XMPP::VCard4::VCard card;
    if (fullName.isEmpty())
        card.setFullName(XMPP::VCard4::PStrings {});
    else
        card.setFullName(fullName);
    return card;
}

void VCardPublication::watchWrites(QObject *context, const QList<XMPP::Task *> &writes,
                                   std::function<void(const QStringList &)> finished)
{
    struct Save {
        QSet<int>   pending;
        QStringList errors;
    };
    const auto save = std::make_shared<Save>();
    for (int i = 0; i < writes.size(); ++i)
        save->pending.insert(i);
    if (writes.isEmpty()) {
        finished({ QCoreApplication::translate("InfoWidget", "Could not start the vCard update.") });
        return;
    }
    for (int i = 0; i < writes.size(); ++i) {
        // A task may be destroyed without finishing on disconnect. A normal
        // finished + destroyed pair must count only once.
        const auto complete = [save, finished, i](bool success, const QString &reason) {
            if (!save->pending.remove(i))
                return;
            if (!success)
                save->errors << (reason.isEmpty() ? QCoreApplication::translate(
                    "InfoWidget", "The server did not confirm the update.") : reason);
            if (save->pending.isEmpty())
                finished(save->errors);
        };
        auto *task = writes.at(i);
        if (!task) {
            complete(false, QCoreApplication::translate("InfoWidget", "Could not start the vCard update."));
            continue;
        }
        QObject::connect(task, &XMPP::Task::finished, context,
                         [task, complete] { complete(task->success(), task->statusString()); });
        QObject::connect(task, &QObject::destroyed, context, [complete] { complete(false, {}); });
    }
}
