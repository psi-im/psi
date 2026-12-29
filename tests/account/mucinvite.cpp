#include "mucinvite.h"
#include <QtTest>

class MucInviteTest : public QObject {
    Q_OBJECT
private slots:
    void recipient()
    {
        MucInviteDialog dialog(XMPP::Jid("room@conference.example.org/nick"), XMPP::Jid("me@example.org/psi"), nullptr);
        dialog.addContact("Sam", XMPP::Jid("b@example.org"));
        dialog.addContact("Sam", XMPP::Jid("a@example.org"));
        dialog.prepare();
        auto *contacts = dialog.findChild<QComboBox *>();
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        QVERIFY(contacts && buttons);
        QPushButton *invite = nullptr;
        for (auto *button : buttons->buttons()) {
            if (buttons->buttonRole(button) == QDialogButtonBox::AcceptRole)
                invite = qobject_cast<QPushButton *>(button);
        }
        QVERIFY(invite);
        QCOMPARE(contacts->currentIndex(), -1);
        QVERIFY(!invite->isEnabled());
        contacts->setCurrentIndex(1);
        QCOMPARE(dialog.recipient().bare(), QString("b@example.org"));
        QVERIFY(invite->isEnabled());
        for (const auto *text : { "Sam", "", "me@example.org", "room@conference.example.org", "user@host/resource",
                                  "a@b@c", "user@bad domain", "user@host?join", "xmpp:user@example.org" }) {
            contacts->setEditText(text);
            QVERIFY2(!dialog.recipient().isValid(), text);
            QVERIFY(!invite->isEnabled());
        }
        contacts->setEditText("  visitor@example.net  ");
        QCOMPARE(dialog.recipient().bare(), QString("visitor@example.net"));
        QVERIFY(invite->isEnabled());
        QSignalSpy accepted(&dialog, &QDialog::accepted);
        invite->click();
        QCOMPARE(accepted.size(), 1);
    }
};

QTEST_MAIN(MucInviteTest)
#include "mucinvite.moc"
