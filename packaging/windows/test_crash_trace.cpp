// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/tools/crash/crash.h"
#include <QCoreApplication>
#include <QFile>
#include <windows.h>

// Use a private exception and a previous filter to avoid Windows Error
// Reporting and verify that the tracer preserves the host's error policy.
static LONG WINAPI finishTest(EXCEPTION_POINTERS *exception)
{
    ExitProcess(exception->ExceptionRecord->ExceptionCode == 0xe0001234 ? 0 : 1);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc == 2)
        return QFile::copy(app.arguments().at(1), QStringLiteral("received.txt")) ? 0 : 1;
    SetUnhandledExceptionFilter(finishTest);
    Crash::registerSigsegvHandler(QString());
    RaiseException(0xe0001234, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    return 1;
}
