// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QDomDocument>
#include <QStringList>
#include <functional>

namespace XMPP {
class Task;
}

namespace VCardPublication {

// Report exactly one completion, after every requested store has replied.
void watchWrites(QObject *context, const QList<XMPP::Task *> &writes,
                 std::function<void(const QStringList &)> finished);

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

inline bool isLegacyCard(const QDomElement &card)
{
    return card.namespaceURI() == QLatin1String("vcard-temp") && card.localName() == QLatin1String("vCard");
}

inline QDomElement photoOf(const QDomElement &card)
{
    for (auto child = card.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        if (child.namespaceURI() == QLatin1String("vcard-temp") && child.localName() == QLatin1String("PHOTO"))
            return child;
    }
    return {};
}

// A text-only profile save must not copy a PEP thumbnail or stale cached
// PHOTO into the legacy store. Keep its original BINVAL or EXTVAL.
inline QDomElement withProfile(const QDomElement &original, QDomElement fields)
{
    if (!isLegacyCard(original) || !isLegacyCard(fields))
        return {};
    const auto photo = photoOf(original);
    if (!photo.isNull())
        fields.appendChild(fields.ownerDocument().importNode(photo, true));
    return fields;
}

// JT_VCard serializes the fields Iris understands. A photo-only edit must
// also preserve arbitrary extensions, repeated values and their attributes.
inline QDomElement withPhoto(const QDomElement &original, const QByteArray &png)
{
    const auto ns = QStringLiteral("vcard-temp");
    if (!isLegacyCard(original))
        return {};

    auto card = original.cloneNode(true).toElement();
    for (auto child = card.firstChildElement(); !child.isNull();) {
        const auto next = child.nextSiblingElement();
        if (child.namespaceURI() == ns && child.localName() == QStringLiteral("PHOTO"))
            card.removeChild(child);
        child = next;
    }
    if (!png.isEmpty()) {
        auto doc = card.ownerDocument();
        auto photo = doc.createElementNS(ns, QStringLiteral("PHOTO"));
        auto type = doc.createElementNS(ns, QStringLiteral("TYPE"));
        type.appendChild(doc.createTextNode(QStringLiteral("image/png")));
        photo.appendChild(type);
        auto data = doc.createElementNS(ns, QStringLiteral("BINVAL"));
        data.appendChild(doc.createTextNode(QString::fromLatin1(png.toBase64())));
        photo.appendChild(data);
        card.appendChild(photo);
    }
    return card;
}

} // namespace VCardPublication
