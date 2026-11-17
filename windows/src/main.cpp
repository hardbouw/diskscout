// Disk Scout for Windows: a native Win32 app that runs on Windows 7 SP1 to 11 with
// nothing else installed. See WINDOWS_PLAN.md at the repository root.

#include <windows.h>
#include <commctrl.h>
#include <objbase.h>

#include "resource.h"
#include "ui/main_window.h"
#include "win7.h"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    ds::hardenDllSearch();
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
    // Don't let an empty card reader or disc drive pop up "There is no disk in the drive".
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);

    INITCOMMONCONTROLSEX controls{};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES | ICC_TREEVIEW_CLASSES |
                     ICC_PROGRESS_CLASS;
    InitCommonControlsEx(&controls);

    // The shell functions (icons, Show in Explorer, the folder picker) need COM.
    HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    int exitCode = 1;
    if (ds::MainWindow* window = ds::MainWindow::create(instance)) {
        window->show(showCommand);
        HWND handle = window->handle();
        HACCEL accelerators = LoadAcceleratorsW(instance, MAKEINTRESOURCEW(IDR_ACCELERATORS));
        MSG message;
        BOOL status;
        while ((status = GetMessageW(&message, nullptr, 0, 0)) != 0) {
            if (status == -1) break;
            if (!TranslateAcceleratorW(handle, accelerators, &message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        exitCode = status == -1 ? 1 : static_cast<int>(message.wParam);
    } else {
        MessageBoxW(nullptr, L"Disk Scout couldn't create its window.", L"Disk Scout", MB_OK | MB_ICONERROR);
    }

    if (SUCCEEDED(com)) CoUninitialize();
    return exitCode;
}
