// SPDX-License-Identifier: GPL-2.0-or-later
// Opt-in diagnostics for x64 Windows builds. Keep Qt, the CRT heap, and
// symbol resolution out of the exception filter. Do not dump process memory.
#include "crash.h"

#include <windows.h>

namespace {
wchar_t                     reportPath[MAX_PATH];
LPTOP_LEVEL_EXCEPTION_FILTER previousFilter;
LONG                        reporting;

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
    }
    return previousFilter ? previousFilter(exception) : EXCEPTION_CONTINUE_SEARCH;
}
} // namespace

void Crash::registerSigsegvHandler(QString)
{
    if (qgetenv("PSI_CRASH_TRACE") != "1")
        return;
    DWORD length = GetTempPathW(MAX_PATH, reportPath);
    if (!length || length > MAX_PATH - 48)
        return;
    const auto name = QStringLiteral("psi-crash-%1-%2.txt").arg(GetCurrentProcessId()).arg(GetTickCount());
    name.toWCharArray(reportPath + length);
    reportPath[length + name.size()] = 0;
    previousFilter = SetUnhandledExceptionFilter(reportException);
}
