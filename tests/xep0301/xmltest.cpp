// SPDX-License-Identifier: GPL-2.0-or-later
#include "rtt/rttxml.h"
#include <QCoreApplication>
#include <iostream>
#include <stdexcept>
using namespace PsiRtt;
static int checks = 0;
static void check(bool value) { ++checks; if (!value) throw std::runtime_error("XML check " + std::to_string(checks) + " failed"); }
static std::optional<Packet> parse(const QString &xml)
{
    QDomDocument doc;
    if (!parseDocument(xml, doc)) return {};
    return fromXml(doc.documentElement());
}
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    try {
        Sender sender(400); Receiver receiver;
        sender.setPolicy(true, true, false);
        const std::vector<std::u32string> drafts = { U"A\U0001f600B", U"AB", U"<tag> & e\u0301\n\u4e2d", U"\r\n\t", U" ", U"" };
        std::int64_t time = 0;
        for (const auto &draft : drafts) {
            auto packet = sender.update(draft, time); time += 700;
            check(packet.has_value());
            QDomDocument doc;
            doc.appendChild(toXml(doc, *packet));
            const auto decoded = parse(serialize(doc));
            check(decoded.has_value());
            check(receiver.receive(*decoded) == Result::Applied);
            check(receiver.text() == draft);
        }
        const QString prefix = QStringLiteral("<rtt xmlns='urn:xmpp:rtt:0' ");
        check(!parse(prefix + "seq='-1'/>").has_value());
        check(!parse(prefix + "seq='2147483648'/>").has_value());
        check(!parse(prefix + "event='new'/>").has_value());
        check(!parse(prefix + "seq='1'><e n='bad'/></rtt>").has_value());
        check(!parse(prefix + "seq='1' event='cancel'><t>x</t></rtt>").has_value());
        check(parse(prefix + "event='init'/>").has_value());
        check(parse(prefix + "event='cancel'/>").has_value());
        check(parse(prefix + "seq='ignored' event='cancel'/>").has_value());
        auto p = parse(prefix + "seq='5' event='new'><t>AB</t><foreign xmlns='other'>no</foreign><t>C</t></rtt>");
        check(p.has_value()); receiver.receive(*p); check(receiver.text() == U"ABC");
        p = parse("<r:rtt xmlns:r='urn:xmpp:rtt:0' seq='6'><r:e p='999999999999999999999999' n='1'/></r:rtt>");
        check(p.has_value()); receiver.receive(*p); check(receiver.text() == U"AB");
        p = parse(prefix + "seq='7'><t p='-99999999999999999999999'>X</t><w n='30'/></rtt>");
        check(p.has_value()); receiver.receive(*p); check(receiver.text() == U"XAB");
        check(codePoints(qString(U"\U0001f600\u0301\u4e2d")) == U"\U0001f600\u0301\u4e2d");
        QDomDocument bounded;
        check(!parseDocument(QStringLiteral("<!DOCTYPE rtt [<!ENTITY x 'test'>]><rtt/>"), bounded));
        check(!parseDocument(QStringLiteral("<rtt/><rtt/>"), bounded));
        check(!parseDocument(QString(131073, QLatin1Char('x')), bounded));
        check(!parseDocument(QStringLiteral("<x>").repeated(33) + QStringLiteral("</x>").repeated(33), bounded));
        std::cout << "PASS: " << checks << " XML and Qt Unicode checks\n";
    } catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
