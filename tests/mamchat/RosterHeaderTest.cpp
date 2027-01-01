// SPDX-License-Identifier: GPL-2.0-or-later
#include "rosteravatarframe.h"
#include <psioptions.h>

#include <QAction>
#include <QMenu>
#include <QStyle>
#include <QtTest>

class RosterHeaderTest : public QObject {
    Q_OBJECT
private slots:
    void editorsFollowRosterFont()
    {
        RosterAvatarFrame header(nullptr);
        header.setAvatar(QPixmap(48, 48));
        header.setNick(QStringLiteral("rion"));
        header.setStatusMessage(QStringLiteral("At home"));
        header.show();
        auto *nick = header.findChild<QLineEdit *>("le_nick");
        auto *status = header.findChild<QLineEdit *>("le_status_text");
        QVERIFY(nick && status);
        auto *options = PsiOptions::instance();
        for (const auto size : { 14, 26, 17 }) {
            options->font.setPixelSize(size);
            emit options->optionChanged(QStringLiteral("options.ui.look.font.contactlist"));
            header.resize(215, header.sizeHint().height());
            QCoreApplication::processEvents();
            for (auto *edit : { nick, status }) {
                QCOMPARE(edit->font().pixelSize(), size);
                QVERIFY(edit->height() >= edit->fontMetrics().height() + 8);
                QVERIFY(header.rect().contains(edit->geometry()));
            }
        }
        QMenu menu;
        header.setStatusMenu(&menu);
        auto *button = header.findChild<QToolButton *>("tb_status");
        QVERIFY(button);
        QCOMPARE(button->menu(), &menu);
        QCOMPARE(button->popupMode(), QToolButton::InstantPopup);
        QCOMPARE(header.findChildren<QToolButton *>().size(), 2);
    }

    void savedRosterStyleKeepsStatusEditorWide()
    {
        RosterAvatarFrame header(nullptr);
        header.setAvatar(QPixmap(48, 48));
        QMenu menu;
        header.setStatusMenu(&menu);
        header.setStatusIcon(header.style()->standardIcon(QStyle::SP_DialogYesButton));
        QAction tune(header.style()->standardIcon(QStyle::SP_MediaVolume), QStringLiteral("Tune"));
        header.setTuneAction(&tune);
        // Older profiles retain this rule even after the defaults change.
        header.setStyleSheet(QStringLiteral("RosterAvatarFrame * { margin: 1px; }"
                                           "QToolButton#tb_status, #tb_mood, #tb_activity { width: 100%; }"));
        auto *nick = header.findChild<QLineEdit *>("le_nick");
        auto *status = header.findChild<QLineEdit *>("le_status_text");
        auto *button = header.findChild<QToolButton *>("tb_status");
        QVERIFY(nick && status && button);
        header.show();
        for (int width : { 265, 215, 380 }) {
            header.resize(width, header.sizeHint().height());
            QCoreApplication::processEvents();
            QVERIFY(status->width() >= nick->width() - 4);
            QVERIFY(button->width() <= button->iconSize().width() + 12);
        }
    }

    void submitAndCancel()
    {
        RosterAvatarFrame header(nullptr);
        header.setNick(QStringLiteral("Before"));
        header.setStatusMessage(QStringLiteral("At home"));
        header.show();
        auto *nick = header.findChild<QLineEdit *>("le_nick");
        auto *status = header.findChild<QLineEdit *>("le_status_text");
        QVERIFY(nick && status);
        QSignalSpy names(&header, &RosterAvatarFrame::nickSubmitted);
        QSignalSpy messages(&header, &RosterAvatarFrame::statusMessageChanged);
        QVERIFY(nick->isReadOnly());
        header.setNickEditable(true);
        nick->setFocus();
        QTRY_VERIFY(nick->hasFocus());
        nick->setText(QStringLiteral("Discard"));
        QTest::keyClick(nick, Qt::Key_Escape);
        QCOMPARE(nick->text(), QStringLiteral("Before"));
        QVERIFY(names.isEmpty());
        nick->setFocus();
        nick->setText(QStringLiteral("  New nick  "));
        QTest::keyClick(nick, Qt::Key_Return);
        QCOMPARE(names.size(), 1);
        QCOMPARE(names.first().first().toString(), QStringLiteral("New nick"));
        QVERIFY(messages.isEmpty());
        status->setFocus();
        status->setText(QStringLiteral("Away"));
        QTest::keyClick(status, Qt::Key_Return);
        QCOMPARE(messages.size(), 1);
        QCOMPARE(messages.first().first().toString(), QStringLiteral("Away"));
    }
};

QTEST_MAIN(RosterHeaderTest)
#include "RosterHeaderTest.moc"
