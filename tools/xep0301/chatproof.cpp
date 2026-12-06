// SPDX-License-Identifier: GPL-2.0-or-later
// Isolated two-peer XML transport demonstration. No XMPP account or network.
#include "rtt/rttxml.h"
#include <QApplication>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>
#include <map>
#include <iostream>
#include <memory>

using namespace PsiRtt;
class Peer : public QWidget {
public:
    explicit Peer(QString jid) : jid_(std::move(jid)), sender_(QRandomGenerator::global()->generate())
    {
        auto *layout = new QVBoxLayout(this);
        layout->addWidget(new QLabel(jid_, this));
        enabled_ = new QCheckBox(tr("Share text while typing (local test)"), this);
        encrypted_ = new QCheckBox(tr("Simulate encrypted chat: block RTT"), this);
        layout->addWidget(enabled_); layout->addWidget(encrypted_);
        history_ = new QPlainTextEdit(this); history_->setReadOnly(true);
        history_->setAccessibleName(tr("Committed messages"));
        incoming_ = new QLabel(this); incoming_->setWordWrap(true); incoming_->setTextFormat(Qt::PlainText);
        incoming_->setAccessibleName(tr("Incoming text being composed"));
        input_ = new QPlainTextEdit(this); input_->setAccessibleName(tr("Message to compose"));
        layout->addWidget(history_); layout->addWidget(incoming_); layout->addWidget(input_);
        send_ = new QPushButton(tr("Send final message"), this); layout->addWidget(send_);
        clock_.start();
        connect(enabled_, &QCheckBox::toggled, this, [this](bool on) {
            policy();
            if (wire && !encrypted_->isChecked()) sendPacket({ on ? Event::Init : Event::Cancel, 0, {} });
        });
        connect(encrypted_, &QCheckBox::toggled, this, [this] { policy(); });
        connect(send_, &QPushButton::clicked, this, [this] {
            QDomDocument doc; auto message = envelope(doc);
            auto body = doc.createElementNS(QStringLiteral("jabber:client"), QStringLiteral("body"));
            body.appendChild(doc.createTextNode(input_->toPlainText())); message.appendChild(body);
            if (wire) wire(serialize(doc));
            history_->appendPlainText(tr("Me: ") + input_->toPlainText());
            sender_.finish(); input_->clear();
        });
        timer_.setInterval(50); // Sample document changes; sender limits transmission to 700ms.
        connect(&timer_, &QTimer::timeout, this, [this] {
            policy();
            const auto packet = sender_.update(codePoints(input_->toPlainText()), clock_.elapsed());
            if (packet && wire) sendPacket(*packet);
        });
        timer_.start();
    }
    std::function<void(const QString &)> wire;
    QString remote;
    // Narrow test driver used by --self-test. It exercises the real document,
    // timer, serializer, parser and final-message widgets, not a second model.
    void enable(bool value) { enabled_->setChecked(value); }
    void encrypt(bool value) { encrypted_->setChecked(value); }
    void compose(const QString &text) { input_->setPlainText(text); }
    void commit() { send_->click(); }
    QString draft() const { return incoming_->text(); }
    QString history() const { return history_->toPlainText(); }
    void receive(const QString &xml)
    {
        QDomDocument doc;
        if (!parseDocument(xml, doc)) return;
        const auto message = doc.documentElement();
        if (message.localName() != QLatin1String("message") || message.namespaceURI() != QLatin1String("jabber:client")
            || message.attribute(QStringLiteral("type")) != QLatin1String("chat")
            || message.attribute(QStringLiteral("to")) != jid_
            || message.attribute(QStringLiteral("from")) != remote) return;
        // Ignore delayed / forwarded traffic in this proof rather than replaying old drafts.
        for (auto e = message.firstChildElement(); !e.isNull(); e = e.nextSiblingElement())
            if (e.namespaceURI() == QLatin1String("urn:xmpp:delay") || e.namespaceURI() == QLatin1String("urn:xmpp:forward:0")) return;
        auto &receiver = receivers_[remote];
        int rttCount = 0;
        QDomElement rtt, body;
        for (auto e = message.firstChildElement(); !e.isNull(); e = e.nextSiblingElement()) {
            if (e.namespaceURI() == xmlNamespace() && e.localName() == QLatin1String("rtt")) { rtt = e; ++rttCount; }
            if (e.namespaceURI() == QLatin1String("jabber:client") && e.localName() == QLatin1String("body")) body = e;
        }
        if (rttCount == 1) {
            auto packet = fromXml(rtt);
            if (packet) {
                receiver.receive(*packet);
                if (packet->event == Event::Cancel) { enabled_->setChecked(false); sender_.finish(); }
                if (receiver.text().empty()) incoming_->clear();
                else incoming_->setText(tr("Draft: ") + qString(receiver.text())
                    + (receiver.synchronized() ? QString() : tr(" (waiting for refresh)")));
            }
        }
        if (!body.isNull()) {
            receiver.finish(); incoming_->clear();
            history_->appendPlainText(remote + QStringLiteral(": ") + body.text());
        }
    }
private:
    void        policy() { sender_.setEnabled(enabled_->isChecked() && !encrypted_->isChecked()); }
    QDomElement envelope(QDomDocument &doc)
    {
        auto message = doc.createElementNS(QStringLiteral("jabber:client"), QStringLiteral("message"));
        message.setAttribute(QStringLiteral("type"), QStringLiteral("chat"));
        message.setAttribute(QStringLiteral("from"), jid_); message.setAttribute(QStringLiteral("to"), remote);
        doc.appendChild(message); return message;
    }
    void sendPacket(const Packet &packet)
    {
        QDomDocument doc; auto message = envelope(doc); message.appendChild(toXml(doc, packet));
        wire(serialize(doc));
    }
    QString jid_;
    Sender sender_;
    std::map<QString, Receiver> receivers_;
    QCheckBox *enabled_, *encrypted_;
    QPlainTextEdit *history_, *input_;
    QPushButton *send_;
    QLabel *incoming_;
    QTimer timer_;
    QElapsedTimer clock_;
};
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QWidget window; window.setWindowTitle(QStringLiteral("XEP-0301 isolated two-peer proof"));
    auto *layout = new QHBoxLayout(&window);
    auto *alice = new Peer(QStringLiteral("alice@example.test/desktop"));
    auto *bob = new Peer(QStringLiteral("bob@example.test/laptop"));
    alice->remote = QStringLiteral("bob@example.test/laptop"); bob->remote = QStringLiteral("alice@example.test/desktop");
    alice->wire = [bob](const QString &xml) { bob->receive(xml); };
    bob->wire = [alice](const QString &xml) { alice->receive(xml); };
    layout->addWidget(alice); layout->addWidget(bob);
    window.resize(900, 600);
    if (app.arguments().contains(QStringLiteral("--self-test"))) {
        auto failures = std::make_shared<int>(0);
        const auto check = [failures](bool passed, const char *description) {
            if (!passed) { ++*failures; std::cerr << "FAIL: " << description << '\n'; }
        };
        alice->enable(true); bob->enable(true);
        alice->compose(qString(U"A\U0001f600B")); bob->compose(QStringLiteral("Hello Alice"));
        QTimer::singleShot(250, &window, [=] {
            check(bob->draft() == QStringLiteral("Draft: ") + qString(U"A\U0001f600B"), "Alice draft reaches Bob as XML");
            check(alice->draft() == QStringLiteral("Draft: Hello Alice"), "Bob draft reaches Alice as XML");
            const auto draft = bob->draft();
            const auto stanza = QStringLiteral("<message xmlns='jabber:client' type='chat' to='bob@example.test/laptop' from='%1'>%2</message>");
            const auto rtt = QStringLiteral("<rtt xmlns='urn:xmpp:rtt:0' event='new' seq='90'><t>stale</t></rtt>");
            bob->receive(stanza.arg(QStringLiteral("alice@example.test/other"), rtt));
            check(bob->draft() == draft, "different resource cannot replace session");
            bob->receive(stanza.arg(QStringLiteral("alice@example.test/desktop"),
                QStringLiteral("<delay xmlns='urn:xmpp:delay'/>") + rtt));
            check(bob->draft() == draft, "delayed draft is ignored");
            bob->receive(stanza.arg(QStringLiteral("alice@example.test/desktop"), rtt + rtt));
            check(bob->draft() == draft, "duplicate RTT element is ignored");
            alice->compose(QStringLiteral("AB"));
        });
        QTimer::singleShot(1100, &window, [=] {
            check(bob->draft() == QStringLiteral("Draft: AB"), "emoji erase through widgets and XML");
            alice->commit();
            check(bob->draft().isEmpty(), "final body clears draft");
            check(bob->history() == QStringLiteral("alice@example.test/desktop: AB"), "one final history message");
            alice->enable(false); alice->compose(QStringLiteral("private"));
        });
        QTimer::singleShot(2000, &window, [=] {
            check(bob->draft().isEmpty(), "opt out prevents draft sharing");
            alice->encrypt(true); alice->enable(true); alice->compose(QStringLiteral("secret"));
        });
        QTimer::singleShot(2900, &window, [=, &app] {
            check(bob->draft().isEmpty(), "encrypted conversation blocks RTT");
            std::cout << (*failures == 0 ? "PASS" : "FAIL") << ": 10 two-peer Qt chat integration checks\n";
            app.exit(*failures == 0 ? 0 : 1);
        });
    } else window.show();
    return app.exec();
}
