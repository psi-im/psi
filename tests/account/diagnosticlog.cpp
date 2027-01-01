// SPDX-License-Identifier: GPL-2.0-or-later
#include "diagnosticlog.h"
#include <QTemporaryDir>
#include <QTest>

class DiagnosticLogTest : public QObject {
    Q_OBJECT
private slots:
    void rotation()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto    path = dir.filePath("logs/application.log");
        DiagnosticLog log(path, 32);
        QVERIFY(!log.append("disabled"));
        QVERIFY(!QFile::exists(path));
        QVERIFY(log.open());
        QVERIFY(log.append(QString(20, 'a')));
        QVERIFY(log.append(QString(20, 'b')));
        QVERIFY(log.append(QString(20, 'c')));
        QFile current(path), previous(path + ".1");
        QVERIFY(current.open(QIODevice::ReadOnly));
        QVERIFY(previous.open(QIODevice::ReadOnly));
        QCOMPARE(current.readAll(), QByteArray(20, 'c') + '\n');
        QCOMPARE(previous.readAll(), QByteArray(20, 'b') + '\n');
#ifdef Q_OS_UNIX
        QVERIFY(!(current.permissions() & (QFile::ReadGroup | QFile::ReadOther)));
#endif
    }

    void isolation()
    {
        const auto first = DiagnosticLog::accountFile("../private/account");
        QVERIFY(!first.contains('/') && !first.contains("private"));
        QCOMPARE(first, DiagnosticLog::accountFile("../private/account"));
        QVERIFY(first != DiagnosticLog::accountFile("other"));
    }

    void privacy()
    {
        const auto summary = DiagnosticLog::xmlSummary(
            "<message type='chat' to='private'><body>private</body><x xmlns='jabber:x:data'>"
            "<value><![CDATA[private]]></value></x></message>");
        QVERIFY(summary.contains("type=\"chat\""));
        QVERIFY(summary.contains("jabber:x:data"));
        QVERIFY(!summary.contains("private"));
        for (const auto &input : { "<auth>private</auth>", "<iq password='private'/>", "<body>private",
                                   "<!DOCTYPE foo><foo>private</foo>", "<!--private--><presence/>" })
            QVERIFY(!DiagnosticLog::xmlSummary(input).contains("private"));
        for (const auto &line :
             { "Password=private", "Bearer private", "<auth>private</auth>", "https://u:private@host" })
            QVERIFY(!DiagnosticLog::applicationLine(line).contains("private"));
        QCOMPARE(DiagnosticLog::applicationLine("connected"), QString("connected"));
    }
};
QTEST_GUILESS_MAIN(DiagnosticLogTest)
#include "diagnosticlog.moc"
