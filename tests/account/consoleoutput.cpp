// SPDX-License-Identifier: GPL-2.0-or-later
#include "consoleoutput.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QRegularExpression>
#include <QProcess>
#include <QTest>
#include <cstdio>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

static int exercise()
{
    QString output;
    auto capture = ConsoleOutput::acquire();
    if (!capture)
        return 1;
    QObject::connect(capture.get(), &ConsoleOutput::records,
                     [&](const QStringList &batch) { output += batch.join('\n') + '\n'; });
    auto second = ConsoleOutput::acquire();
    if (capture != second)
        return 2;
    second.reset();
    std::fputs("split-", stdout);
    std::fflush(stdout);
    QTest::qWait(160);
    std::fputs("line\n", stdout);
    std::fputs("error-line\n", stderr);
    qWarning("qt-warning");
#ifdef Q_OS_WIN
    DWORD written = 0;
    if (!WriteFile(GetStdHandle(STD_ERROR_HANDLE), "native\n", 7, &written, nullptr) || written != 7)
        return 3;
    if (!QTest::qWaitFor([&] { return output.contains("[stderr] native"); }))
        return 4;
#endif
    if (!QTest::qWaitFor([&] { return output.contains("[stdout] split-line") && output.contains("[stderr] error-line")
                                      && output.contains("qt-warning"); }))
        return 5;
    const QRegularExpression timestamp(QStringLiteral(
        R"((?:^|\n)\[\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3}\] \[stdout\] split-line)"));
    if (!timestamp.match(output).hasMatch())
        return 14;

    // A diagnostic generated before an XML stanza must not be grouped
    // behind later stdout just because the GUI drains both in one batch.
    output.clear();
    std::fputs("early-diagnostic\n", stderr);
    std::fflush(stderr);
    QTest::qSleep(120);
    std::fputs("later-output\n", stdout);
    std::fflush(stdout);
    QTest::qSleep(120);
    capture->drain();
    if (!output.contains("[stderr] early-diagnostic") || !output.contains("[stdout] later-output")
        || output.indexOf("early-diagnostic") > output.indexOf("later-output"))
        return 15;
    const QDateTime original(QDate(2026, 12, 29), QTime(14, 15, 16, 7));
    const auto time = original.toMSecsSinceEpoch();
    const auto xml = ConsoleOutput::formatXml(time, false, QStringLiteral("<iq>\r\n  <query/>\r\n</iq>\n"));
    if (xml != QStringLiteral("[2026-12-29 14:15:16.007] XML OUT\n  <iq>\n    <query/>\n  </iq>"))
        return 16;
    if (ConsoleOutput::formatXml(time, true, QStringLiteral("<stream:stream>"))
        != QStringLiteral("[2026-12-29 14:15:16.007] XML IN\n  <stream:stream>"))
        return 17;
    if (ConsoleOutput::formatRecord(time, QStringLiteral("stderr"), QStringLiteral("one\rtwo\n"))
        != QStringLiteral("[2026-12-29 14:15:16.007] [stderr] one\n[2026-12-29 14:15:16.007] [stderr] two"))
        return 18;

    const auto nested = ConsoleOutput::formatXml(time, true, QStringLiteral(
        "<message>\n<event>\n<items/>\n</event>\n<body>a &amp; b</body>\n</message>\n"));
    if (nested != QStringLiteral("[2026-12-29 14:15:16.007] XML IN\n  <message>\n    <event>\n"
                                 "      <items/>\n    </event>\n    <body>a &amp; b</body>\n  </message>"))
        return 19;
    if (ConsoleOutput::formatXml(time, false, QStringLiteral("<iq><query/></iq>")) != xml)
        return 20;

    const QString line = QStringLiteral("single");
    const QString pair = QStringLiteral("one\ntwo");
    if (ConsoleOutput::formatBatch({ line, line, pair, pair, line }, false)
        != QStringLiteral("single\nsingle\n\none\ntwo\n\none\ntwo\n\nsingle"))
        return 21;
    if (ConsoleOutput::formatBatch({ xml }, false) != xml + '\n'
        || ConsoleOutput::formatBatch({ xml }, true) != '\n' + xml + '\n')
        return 22;

    // Do not service the GUI event loop during a burst larger than the pipe and pending queue.
    const QByteArray burst(512 * 1024, 'x');
    std::fwrite(burst.constData(), 1, size_t(burst.size()), stdout);
    std::fputs("\ntail\n", stdout);
    std::fflush(stdout);
    if (!QTest::qWaitFor([&] { return output.contains("[stdout] tail"); }) || output.size() > 400000)
        return 6;
    capture.reset();
    std::fputs("restored\n", stdout);
    std::fflush(stdout);
    auto next = ConsoleOutput::acquire();
    if (!next)
        return 7;
    output.clear();
    QObject::connect(next.get(), &ConsoleOutput::records,
                     [&](const QStringList &batch) { output += batch.join('\n'); });
    std::fputs("second-session", stderr);
    if (!QTest::qWaitFor([&] { return output.contains("[stderr] second-session"); }) || output.contains("restored"))
        return 8;
    return 0;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc > 1)
        return exercise();

    QProcess child;
    child.start(app.applicationFilePath(), QStringList { "--child" });
    if (!child.waitForFinished(15000) || child.exitStatus() != QProcess::NormalExit || child.exitCode()) {
        qCritical() << "Capture failed" << child.exitCode() << child.readAllStandardError().right(300);
        return 9;
    }
    const auto out = child.readAllStandardOutput();
    const auto err = child.readAllStandardError();
    if (!out.contains("split-line") || !out.contains("restored") || !out.contains(QByteArray(512 * 1024, 'x'))
        || !err.contains("error-line") || !err.contains("second-session"))
        return 10;

#ifdef Q_OS_WIN
    // No inherited pipes, terminal or debugger, just like a GUI launch from Explorer.
    qunsetenv("QT_FORCE_STDERR_LOGGING");
    auto command = (QStringLiteral("\"") + app.applicationFilePath() + QStringLiteral("\" --detached")).toStdWString();
    STARTUPINFOW startup {};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process {};
    if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr,
                        &startup, &process))
        return 11;
    CloseHandle(process.hThread);
    DWORD code = 0;
    if (WaitForSingleObject(process.hProcess, 15000) != WAIT_OBJECT_0) {
        TerminateProcess(process.hProcess, 12);
        code = 12;
    } else if (!GetExitCodeProcess(process.hProcess, &code)) {
        code = 13;
    }
    CloseHandle(process.hProcess);
    return int(code);
#else
    return 0;
#endif
}
