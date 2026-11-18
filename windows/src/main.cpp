// Disk Scout for Windows: a native Win32 app that runs on Windows 7 SP1 to 11 with
// nothing else installed. See WINDOWS_PLAN.md at the repository root.
//
//   DiskScout.exe [folder]
//
// Only one window runs at a time: starting Disk Scout again brings it to the front (and
// opens the folder, if one was given).

#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>

#include <string>

#include "core/win7.h"
#include "resource.h"
#include "ui/main_window.h"
#include "ui/theme.h"

namespace {

std::wstring folderFromCommandLine() {
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    std::wstring folder;
    if (arguments && count > 1) folder = arguments[1];
    if (arguments) LocalFree(arguments);
    return folder;
}

// True when another copy is already running; that copy has been brought forward.
bool handOverToRunningCopy(const std::wstring& folder) {
    HWND existing = FindWindowW(ds::MainWindow::kClassName, nullptr);
    if (!existing) return false;
    if (IsIconic(existing)) ShowWindow(existing, SW_RESTORE);
    SetForegroundWindow(existing);
    if (!folder.empty()) {
        COPYDATASTRUCT data{};
        data.dwData = ds::kOpenFolderCopyData;
        data.cbData = static_cast<DWORD>((folder.size() + 1) * sizeof(wchar_t));
        data.lpData = const_cast<wchar_t*>(folder.c_str());
        DWORD_PTR ignored = 0;
        SendMessageTimeoutW(existing, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data), SMTO_ABORTIFHUNG, 5000, &ignored);
    }
    return true;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    ds::hardenDllSearch();
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
    // Don't let an empty card reader or disc drive pop up "There is no disk in the drive".
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);

    std::wstring folder = folderFromCommandLine();
    HANDLE instanceMutex = CreateMutexW(nullptr, FALSE, L"Local\\za.co.hbit.DiskScout");
    if (instanceMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        // Wait briefly for the other window to exist, in case both started at once.
        for (int attempt = 0; attempt < 20; ++attempt) {
            if (handOverToRunningCopy(folder)) {
                CloseHandle(instanceMutex);
                return 0;
            }
            Sleep(100);
        }
    }

    INITCOMMONCONTROLSEX controls{};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES |
                     ICC_PROGRESS_CLASS | ICC_WIN95_CLASSES;
    InitCommonControlsEx(&controls);

    // The shell functions (icons, Show in Explorer, the folder picker) need COM.
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    // Dark context menus on Windows 10 1809 and later, when dark mode is on. Must come
    // before any window exists.
    ds::allowDarkMenus();
    ds::refreshDarkMode();

    int exitCode = 1;
    if (ds::MainWindow* window = ds::MainWindow::create(instance, folder)) {
        window->show(showCommand);
        HWND handle = window->handle();
        HACCEL accelerators = LoadAcceleratorsW(instance, MAKEINTRESOURCEW(IDR_ACCELERATORS));
        MSG message;
        BOOL status;
        while ((status = GetMessageW(&message, nullptr, 0, 0)) != 0) {
            if (status == -1) break;
            if (IsWindow(handle) && TranslateAcceleratorW(handle, accelerators, &message)) continue;
            // Tab and Shift+Tab move between the panes and controls.
            if (IsWindow(handle) && IsDialogMessageW(handle, &message)) continue;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        exitCode = status == -1 ? 1 : static_cast<int>(message.wParam);
    } else {
        MessageBoxW(nullptr, L"Disk Scout couldn't create its window.", L"Disk Scout", MB_OK | MB_ICONERROR);
    }

    if (SUCCEEDED(com)) CoUninitialize();
    if (instanceMutex) CloseHandle(instanceMutex);
    return exitCode;
}
