// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef PSI_RTT_XML_H
#define PSI_RTT_XML_H
#include "rttsession.h"
#include <QDomDocument>
#include <QString>
#include <QVector>
#include <QXmlStreamReader>
#include <limits>

namespace PsiRtt {
inline QString xmlNamespace() { return QStringLiteral("urn:xmpp:rtt:0"); }
inline QString serialize(const QDomDocument &document)
{
    // XML parsers normalize literal CR / CRLF. QDom's serializer leaves CR
    // literal, so use character references to preserve transmitted code points.
    return document.toString(-1).replace(QLatin1Char('\r'), QStringLiteral("&#13;"));
}
// Qt 5 / Qt 6.4 QDomDocument::setContent drops whitespace-only text nodes.
// Build the proof's DOM from stream tokens so <t> </t> stays a space. The native
// Iris integration must preserve the same invariant in its existing XML reader.
inline bool parseDocument(const QString &xml, QDomDocument &document)
{
    document.clear();
    if (xml.size() > 131072) return false;
    QXmlStreamReader reader(xml);
    std::vector<QDomNode> stack;
    int nodes = 0;
    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (++nodes > 16384 || token == QXmlStreamReader::DTD || token == QXmlStreamReader::EntityReference)
            return false;
        if (token == QXmlStreamReader::StartElement) {
            if (stack.size() >= 32) return false;
            auto element = document.createElementNS(reader.namespaceUri().toString(), reader.qualifiedName().toString());
            for (const auto &attribute : reader.attributes())
                element.setAttributeNS(attribute.namespaceUri().toString(), attribute.qualifiedName().toString(), attribute.value().toString());
            const auto inserted = stack.empty() ? document.appendChild(element) : stack.back().appendChild(element);
            if (inserted.isNull()) return false;
            stack.push_back(element);
        } else if (token == QXmlStreamReader::EndElement) {
            if (stack.empty()) return false;
            stack.pop_back();
        } else if (token == QXmlStreamReader::Characters && !stack.empty()) {
            stack.back().appendChild(document.createTextNode(reader.text().toString()));
        }
    }
    return !reader.hasError() && stack.empty() && !document.documentElement().isNull();
}
inline std::u32string codePoints(const QString &text)
{
    const auto points = text.toUcs4();
    return std::u32string(points.begin(), points.end());
}
inline QString qString(const std::u32string &text)
{
    // Avoid the changed uint/char32_t overload of fromUcs4 across Qt 5 / Qt 6.
    QString result;
    for (const auto point : text) {
        if (point <= 0xffff)
            result.append(QChar(static_cast<ushort>(point)));
        else {
            result.append(QChar(QChar::highSurrogate(static_cast<uint>(point))));
            result.append(QChar(QChar::lowSurrogate(static_cast<uint>(point))));
        }
    }
    return result;
}
inline QString eventName(Event event)
{
    switch (event) {
    case Event::New: return QStringLiteral("new");
    case Event::Reset: return QStringLiteral("reset");
    case Event::Edit: return QStringLiteral("edit");
    case Event::Init: return QStringLiteral("init");
    case Event::Cancel: return QStringLiteral("cancel");
    default: return {};
    }
}
inline Event parseEvent(const QString &event)
{
    if (event.isEmpty() || event == QLatin1String("edit")) return Event::Edit;
    if (event == QLatin1String("new")) return Event::New;
    if (event == QLatin1String("reset")) return Event::Reset;
    if (event == QLatin1String("init")) return Event::Init;
    if (event == QLatin1String("cancel")) return Event::Cancel;
    return Event::Unknown;
}
inline QDomElement toXml(QDomDocument &document, const Packet &packet)
{
    auto root = document.createElementNS(xmlNamespace(), QStringLiteral("rtt"));
    root.setAttribute(QStringLiteral("seq"), QString::number(packet.sequence));
    if (packet.event != Event::Edit)
        root.setAttribute(QStringLiteral("event"), eventName(packet.event));
    for (const auto &action : packet.actions) {
        const auto tag = action.kind == Kind::Insert ? "t" : (action.kind == Kind::Erase ? "e" : "w");
        auto child = document.createElementNS(xmlNamespace(), QLatin1String(tag));
        if (action.position)
            child.setAttribute(QStringLiteral("p"), QString::number(*action.position));
        if (action.kind == Kind::Insert)
            child.appendChild(document.createTextNode(qString(action.text)));
        else
            child.setAttribute(QStringLiteral("n"), QString::number(action.count));
        root.appendChild(child);
    }
    return root;
}
// Numeric overflow is clipped by sign. Non-numeric attributes are malformed.
inline bool integer(const QString &value, std::int64_t &result)
{
    if (value.isEmpty()) return false;
    int start = (value.at(0) == QLatin1Char('-') || value.at(0) == QLatin1Char('+')) ? 1 : 0;
    if (start == value.size()) return false;
    for (int i = start; i < value.size(); ++i)
        if (value.at(i) < QLatin1Char('0') || value.at(i) > QLatin1Char('9')) return false;
    bool ok = false;
    result = value.toLongLong(&ok);
    if (!ok) result = value.startsWith(QLatin1Char('-')) ? std::numeric_limits<std::int64_t>::min()
                                                       : std::numeric_limits<std::int64_t>::max();
    return true;
}
inline std::optional<Packet> fromXml(const QDomElement &root)
{
    if (root.namespaceURI() != xmlNamespace() || root.localName() != QLatin1String("rtt")) return {};
    Packet packet;
    packet.event = parseEvent(root.attribute(QStringLiteral("event")));
    if (packet.event == Event::Unknown) return packet;
    // seq is ignored for control events (XEP-0301 4.3). Some independent
    // clients omit it there. Remain strict for every text-changing event.
    if (packet.event != Event::Init && packet.event != Event::Cancel) {
        bool ok = false;
        const auto sequence = root.attribute(QStringLiteral("seq")).toULongLong(&ok);
        if (!ok || sequence > MaxSequence) return {};
        packet.sequence = static_cast<std::uint32_t>(sequence);
    }
    for (auto child = root.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        if (child.namespaceURI() != xmlNamespace()) continue;
        Action action;
        if (child.localName() == QLatin1String("t")) action.kind = Kind::Insert;
        else if (child.localName() == QLatin1String("e")) action.kind = Kind::Erase;
        else if (child.localName() == QLatin1String("w")) action.kind = Kind::Wait;
        else continue;
        if (packet.actions.size() >= MaxActions) return {};
        if (child.hasAttribute(QStringLiteral("p"))) {
            std::int64_t position;
            if (!integer(child.attribute(QStringLiteral("p")), position)) return {};
            action.position = position;
        }
        if (child.hasAttribute(QStringLiteral("n"))
            && !integer(child.attribute(QStringLiteral("n")), action.count)) return {};
        if (action.kind == Kind::Insert) {
            if (child.text().size() > static_cast<int>(MaxText * 2)) return {};
            action.text = codePoints(child.text());
        }
        packet.actions.push_back(std::move(action));
    }
    if ((packet.event == Event::Init || packet.event == Event::Cancel) && !root.firstChildElement().isNull()) return {};
    return packet;
}
} // namespace PsiRtt
#endif
