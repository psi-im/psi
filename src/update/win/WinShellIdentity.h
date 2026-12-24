// Ported from MatterLeast Windows auto-update (with author permission).
#pragma once

#include "WinUpdateHelpers.h"
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <memory>
#include <iterator>

namespace PsiUpdate {

// One identity for the launcher, all installed versions within each channel.
// Keep the version/build ID and installation path out of this value.
#ifdef PSI_NIGHTLY_UPDATE
inline constexpr wchar_t AppUserModelId[] = L"org.psi-im.PsiPlus";
inline constexpr wchar_t ProductName[] = L"Psi+";
#else
inline constexpr wchar_t AppUserModelId[] = L"org.psi-im.Psi";
inline constexpr wchar_t ProductName[] = L"Psi";
#endif

struct ComRelease {
    template<class T> void operator()(T* value) const { if (value) value->Release(); }
};
template<class T> using ComPtr = std::unique_ptr<T, ComRelease>;

class ShellApartment {
public:
    ShellApartment() : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ShellApartment() { if (SUCCEEDED(result_)) CoUninitialize(); }
    bool usable() const { return SUCCEEDED(result_) || result_ == RPC_E_CHANGED_MODE; }
private:
    HRESULT result_;
};

inline HRESULT setShellString(IPropertyStore* store, const PROPERTYKEY& key,
                              const std::wstring& value)
{
    PROPVARIANT variant {};
    const auto initialized = InitPropVariantFromString(value.c_str(), &variant);
    if (FAILED(initialized)) return initialized;
    const auto result = store->SetValue(key, variant);
    PropVariantClear(&variant);
    return result;
}

inline HRESULT setWindowShellIdentity(HWND window, const std::wstring& launcher)
{
    ShellApartment apartment;
    if (!apartment.usable()) return E_FAIL;
    IPropertyStore* raw = nullptr;
    auto result = SHGetPropertyStoreForWindow(window, IID_PPV_ARGS(&raw));
    if (FAILED(result)) return result;
    const ComPtr<IPropertyStore> store(raw);
    // Set relaunch properties BEFORE the window-level ID, which makes them
    // visible to the Shell. The product name is an invariant brand string.
    result = setShellString(store.get(), PKEY_AppUserModel_RelaunchCommand, quote(launcher));
    if (SUCCEEDED(result))
        result = setShellString(store.get(), PKEY_AppUserModel_RelaunchDisplayNameResource, ProductName);
    if (SUCCEEDED(result))
        result = setShellString(store.get(), PKEY_AppUserModel_RelaunchIconResource, launcher + L",0");
    if (SUCCEEDED(result))
        result = setShellString(store.get(), PKEY_AppUserModel_ID, AppUserModelId);
    return result; // Window property stores do not require Commit().
}

// ShellLink may expand a DOS 8.3 path while the caller (or module path)
// still uses its short spelling. Compare expanded paths, not the spelling.
// Fail closed if either target cannot be resolved to an existing path.
inline bool sameShellTarget(const std::wstring& first, const std::wstring& second)
{
    const auto expand = [](const std::wstring& path) -> std::wstring {
        std::wstring result(32768, L'\0');
        const DWORD length = GetLongPathNameW(path.c_str(), result.data(), DWORD(result.size()));
        if (!length || length >= result.size()) return {};
        result.resize(length);
        return result;
    };
    const auto left = expand(first);
    const auto right = expand(second);
    return !left.empty() && !right.empty()
        && CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_EQUAL;
}

// Stamp only the explicitly supplied installer-created link, and only if it
// already targets this launcher. Never modify Explorer's pinned-link store.
inline HRESULT setShortcutShellIdentity(const std::wstring& shortcut,
                                        const std::wstring& launcher)
{
    ShellApartment apartment;
    if (!apartment.usable()) return E_FAIL;
    IShellLinkW* rawLink = nullptr;
    auto result = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&rawLink));
    if (FAILED(result)) return result;
    const ComPtr<IShellLinkW> link(rawLink);
    IPersistFile* rawFile = nullptr;
    result = link->QueryInterface(IID_PPV_ARGS(&rawFile));
    if (FAILED(result)) return result;
    const ComPtr<IPersistFile> file(rawFile);
    result = file->Load(shortcut.c_str(), STGM_READWRITE);
    if (FAILED(result)) return result;
    wchar_t target[32768] {};
    result = link->GetPath(target, int(std::size(target)), nullptr, 0);
    if (FAILED(result)) return result;
    if (!sameShellTarget(target, launcher)) return E_INVALIDARG;
    IPropertyStore* rawStore = nullptr;
    result = link->QueryInterface(IID_PPV_ARGS(&rawStore));
    if (FAILED(result)) return result;
    const ComPtr<IPropertyStore> store(rawStore);
    result = setShellString(store.get(), PKEY_AppUserModel_ID, AppUserModelId);
    if (SUCCEEDED(result)) result = store->Commit();
    if (SUCCEEDED(result)) result = file->Save(shortcut.c_str(), TRUE);
    return result;
}

} // namespace PsiUpdate
