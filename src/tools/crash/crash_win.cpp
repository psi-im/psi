// SPDX-License-Identifier: GPL-2.0-or-later
// Local diagnostics for x64 Windows builds. Keep Qt, the CRT heap, and
// symbol resolution out of the exception filter. Do not dump process memory.
#include "crash.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <windows.h>

namespace {
wchar_t                     reportPath[MAX_PATH];
LPTOP_LEVEL_EXCEPTION_FILTER previousFilter;
LONG                        reporting;
char                        identity[256];
DWORD                       identitySize;
wchar_t                     reporter[MAX_PATH];
wchar_t                     command[2 * MAX_PATH + 8];

void writeBytes(HANDLE file, const char *data, DWORD count)
{
    DWORD written;
    WriteFile(file, data, count, &written, nullptr);
}

void writeHex(HANDLE file, DWORD64 value)
{
    char hex[16];
    for (int i = 15; i >= 0; --i) {
        hex[i] = "0123456789abcdef"[value & 15];
        value >>= 4;
    }
    writeBytes(file, hex, sizeof(hex));
}

void writeFrame(HANDLE file, DWORD64 pc)
{
    MEMORY_BASIC_INFORMATION info {};
    if (!VirtualQuery(reinterpret_cast<void *>(pc), &info, sizeof(info)) || info.Type != MEM_IMAGE)
        return;
    auto module = static_cast<HMODULE>(info.AllocationBase);
    char path[MAX_PATH];
    const DWORD size = GetModuleFileNameA(module, path, MAX_PATH);
    if (!size || size >= MAX_PATH)
        return;
    DWORD start = size;
    while (start && path[start - 1] != '\\' && path[start - 1] != '/')
        --start;
    writeBytes(file, path + start, size - start);
    writeBytes(file, "+0x", 3);
    writeHex(file, pc - reinterpret_cast<DWORD64>(module));
    writeBytes(file, "\r\n", 2);
}

LONG WINAPI reportException(EXCEPTION_POINTERS *exception)
{
    if (InterlockedExchange(&reporting, 1))
        return EXCEPTION_CONTINUE_SEARCH;
    HANDLE file = CreateFileW(reportPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        writeBytes(file, "Exception 0x", 12);
        writeHex(file, exception->ExceptionRecord->ExceptionCode);
        writeBytes(file, "\r\n", 2);
        writeBytes(file, identity, identitySize);
        CONTEXT context = *exception->ContextRecord;
        for (int frame = 0; frame < 64 && context.Rip; ++frame) {
            writeFrame(file, context.Rip);
            DWORD64 base = 0;
            auto entry = RtlLookupFunctionEntry(context.Rip, &base, nullptr);
            const auto sp = context.Rsp;
            if (entry) {
                void   *data = nullptr;
                DWORD64 establisher = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, entry, &context, &data, &establisher, nullptr);
            } else {
                // Leaf functions have no unwind metadata on Windows x64.
                if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(sp), &context.Rip,
                                       sizeof(context.Rip), nullptr))
                    break;
                context.Rsp += sizeof(context.Rip);
            }
            if (context.Rsp <= sp)
                break;
        }
        CloseHandle(file);
        // Best effort only. The raw trace survives a failure to start the UI.
        if (*reporter) {
            STARTUPINFOW startup {};
            startup.cb = sizeof(startup);
            PROCESS_INFORMATION process {};
            if (CreateProcessW(reporter, command, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
                CloseHandle(process.hThread);
                CloseHandle(process.hProcess);
            }
        }
    }
    return previousFilter ? previousFilter(exception) : EXCEPTION_CONTINUE_SEARCH;
}
} // namespace

void Crash::registerSigsegvHandler(QString)
{
    const auto mode = qgetenv("PSI_CRASH_TRACE");
    if (mode == "0")
        return;
    DWORD length = GetTempPathW(MAX_PATH, reportPath);
    if (!length || length > MAX_PATH - 48)
        return;
    const auto name = QStringLiteral("psi-crash-%1-%2.txt").arg(GetCurrentProcessId()).arg(GetTickCount());
    name.toWCharArray(reportPath + length);
    reportPath[length + name.size()] = 0;
    const auto root = QCoreApplication::applicationDirPath();
    QFile id(root + QStringLiteral("/psi-crash.id"));
    if (id.open(QIODevice::ReadOnly) && id.size() > 0 && id.size() <= qint64(sizeof(identity))) {
        const auto bytes = id.read(identity, sizeof(identity));
        if (bytes > 0)
            identitySize = DWORD(bytes);
    }
    const auto exe = QDir::toNativeSeparators(root + QStringLiteral("/PsiCrashReporter.exe"));
    if (mode != "raw" && exe.size() < MAX_PATH && QFile::exists(exe)) {
        exe.toWCharArray(reporter);
        const auto line = QStringLiteral("\"%1\" \"%2\"").arg(exe, QString::fromWCharArray(reportPath));
        line.toWCharArray(command);
    }
    previousFilter = SetUnhandledExceptionFilter(reportException);
}
