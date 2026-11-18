// Using Windows features newer than Windows 7 without breaking Windows 7.
//
// The build defines _WIN32_WINNT=0x0601, so the SDK headers hide newer functions. When a
// newer function is worth having where it exists, look it up at runtime with
// optionalFunction() and fall back when it returns nullptr. Never link to it directly:
// tools\check-imports.ps1 would reject the .exe.
#pragma once

#include <windows.h>

#ifndef USER_DEFAULT_SCREEN_DPI
#define USER_DEFAULT_SCREEN_DPI 96
#endif
#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

namespace ds {

// Loads a DLL from the System32 folder only, never from the app's own folder or the
// current folder, where a planted copy could be waiting (portable apps run from Downloads).
HMODULE loadSystemLibrary(const wchar_t* dll);

// Restricts where Windows looks for DLLs that are loaded later. Call first thing.
void hardenDllSearch();

template <typename Function>
Function optionalFunction(const wchar_t* dll, const char* name) {
    HMODULE module = GetModuleHandleW(dll);
    if (!module) module = loadSystemLibrary(dll);
    if (!module) return nullptr;
    return reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(module, name)));
}

}  // namespace ds
