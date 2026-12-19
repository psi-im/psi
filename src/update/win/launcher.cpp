// Ported from MatterLeast Windows auto-update (with author permission).
#include "WinUpdateHelpers.h"
#include "LauncherVersion.h"
#include "WinShellIdentity.h"

using namespace PsiUpdate;

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    const std::wstring root = parent(modulePath());
    if (root.empty()) return 1;
    const auto args = arguments();
    if (!args.empty() && args.front() == L"--set-shortcut-app-id") {
        if (args.size() != 2) return 5;
        return SUCCEEDED(setShortcutShellIdentity(args[1], modulePath())) ? 0 : 6;
    }
    SetCurrentProcessExplicitAppUserModelID(AppUserModelId);

    SwitchLock lock(root);
    if (!lock.acquired()) {
        showError(L"Psi is installing an update. Please try again shortly.");
        return 7;
    }
    const auto pending = readPointer(root, L"pending.version");
    if (!pending.empty()) {
        const auto previous = readPointer(root, L"previous.version");
        if (completeVersion(root, previous)) {
            if (!atomicPointer(root, L"current.version", previous)) return 8;
            atomicPointer(root, L"failed.version", pending);
            DeleteFileW(join(join(root, L"staging"), L"prepared.json").c_str());
            DeleteFileW(join(root, L"pending.version").c_str());
        } else {
            showError(L"Cannot recover an interrupted Psi update.");
            return 8;
        }
    }

    // Repair a broken pointer before starting.  The previous known-good
    // version always wins over the original bundled version.
    std::wstring current = readPointer(root, L"current.version");
    if (!completeVersion(root, current)) {
        current = readPointer(root, L"previous.version");
        if (!completeVersion(root, current)) {
            current = PSI_INSTALL_VERSION_W;
            if (!completeVersion(root, current)) {
                showError(L"No complete installed version is available.");
                return 2;
            }
        }
        if (!atomicPointer(root, L"current.version", current)) {
            showError(L"Could not repair the active version pointer.");
            return 3;
        }
    }

    PROCESS_INFORMATION child {};
    if (!launch(appExe(root, current), args, &child)) {
        // The current version may be corrupted despite an existing binary.
        const std::wstring previous = readPointer(root, L"previous.version");
        if (previous != current && completeVersion(root, previous)
            && atomicPointer(root, L"current.version", previous)
            && launch(appExe(root, previous), args, &child)) {
            CloseHandle(child.hThread);
            CloseHandle(child.hProcess);
            return 0;
        }
        showError(L"Unable to launch Psi. Windows error "
                  + std::to_wstring(GetLastError()));
        return 4;
    }
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return 0;
}
