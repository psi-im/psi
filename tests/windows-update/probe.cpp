// Synthetic native program for the real launcher/switcher smoke test.
// No Qt or application resources are needed.
#include "../../src/update/win/WinShellIdentity.h"

using namespace PsiUpdate;

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    const auto install = versionedInstall();
    if (install.root.empty()) return 41;
    if (const auto redirect = redirectStaleVersion(install); redirect >= 0) return redirect;
    // Inspect actual window properties, not an unrelated pin-store shortcut.
    SetCurrentProcessExplicitAppUserModelID(AppUserModelId);
    const auto window = CreateWindowExW(0, L"STATIC", L"Psi test", WS_OVERLAPPEDWINDOW,
                                      0, 0, 200, 100, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) return 45;
    const auto launcher = join(install.root, L"PsiLauncher.exe");
    if (FAILED(setWindowShellIdentity(window, launcher))) return 46;
    ShellApartment apartment;
    IPropertyStore* raw = nullptr;
    if (FAILED(SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(&raw)))) return 47;
    const ComPtr<IPropertyStore> store(raw);
    const auto check = [&](const PROPERTYKEY& property, const std::wstring& expected) {
        PROPVARIANT value {};
        const HRESULT result = store->GetValue(property, &value);
        const bool ok = SUCCEEDED(result) && value.vt == VT_LPWSTR
                        && value.pwszVal && expected == value.pwszVal;
        PropVariantClear(&value);
        return ok;
    };
    if (!check(PKEY_AppUserModel_ID, AppUserModelId)
        || !check(PKEY_AppUserModel_RelaunchCommand, quote(launcher))
        || !check(PKEY_AppUserModel_RelaunchIconResource, launcher + L",0")) return 48;
    DestroyWindow(window);
    // The launcher-selected runtime identity is observed by the test.
    if (!atomicPointer(install.root, L"observed.version", install.identity)) return 42;
    if (regularFile(join(parent(modulePath()), L"broken.flag"))) return 43;
    wchar_t marker[32768] {};
    const DWORD length = GetEnvironmentVariableW(L"PSI_UPDATE_PROBE_FILE", marker, DWORD(std::size(marker)));
    if (length && length < std::size(marker)) {
        HANDLE file = CreateFileW(marker, GENERIC_WRITE, 0, nullptr,
                                   CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return 44;
        CloseHandle(file);
    }
    return 0;
}
