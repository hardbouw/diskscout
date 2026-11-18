#include "core/win7.h"

#include <string>

namespace ds {

HMODULE loadSystemLibrary(const wchar_t* dll) {
    wchar_t folder[MAX_PATH];
    UINT length = GetSystemDirectoryW(folder, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return nullptr;
    std::wstring path(folder, length);
    path += L'\\';
    path += dll;
    return LoadLibraryExW(path.c_str(), nullptr, 0);
}

void hardenDllSearch() {
    // Takes the current folder out of the search everywhere.
    SetDllDirectoryW(L"");
    // Windows 8 and later, and Windows 7 with update KB2533623: only System32 from now on.
    using SetDefaultDllDirectoriesFn = BOOL(WINAPI*)(DWORD);
    const auto setDefault = optionalFunction<SetDefaultDllDirectoriesFn>(L"kernel32.dll", "SetDefaultDllDirectories");
    if (setDefault) setDefault(0x00000800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */);
}

}  // namespace ds
