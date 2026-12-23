#include "ui/dialogs.h"

#include <commctrl.h>
#include <shellapi.h>

#include <string>

#include "core/fileio.h"
#include "core/winfs.h"
#include "resource.h"

namespace ds {
namespace {

HRESULT CALLBACK openLinks(HWND, UINT notification, WPARAM, LPARAM lParam, LONG_PTR) {
    if (notification == TDN_HYPERLINK_CLICKED) {
        ShellExecuteW(nullptr, L"open", reinterpret_cast<const wchar_t*>(lParam), nullptr, nullptr, SW_SHOWNORMAL);
    }
    return S_OK;
}

bool openAboutPage(HWND owner) {
    HMODULE module = GetModuleHandleW(nullptr);
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(IDR_ABOUT_PAGE), RT_RCDATA);
    HGLOBAL loaded = resource ? LoadResource(module, resource) : nullptr;
    const void* bytes = loaded ? LockResource(loaded) : nullptr;
    if (!bytes || !ensureDataFolder()) return false;
    std::wstring path = dataFolder() + L"\\about.html";
    std::string page(static_cast<const char*>(bytes), SizeofResource(module, resource));
    if (!writeFileAtomically(path, page)) return false;
    HINSTANCE opened = ShellExecuteW(owner, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(opened) > 32;
}

void showAboutDialog(HWND owner) {
#if defined(_M_IX86)
    std::wstring build = isWow64() ? L"32-bit, running on 64-bit Windows" : L"32-bit";
#else
    std::wstring build = L"64-bit";
#endif
    std::wstring content =
        L"Finds what's taking up space on your drives.\n\n"
        L"Disk Scout is read-only: it never deletes, moves or uploads anything, and it never asks for "
        L"administrator rights. Folders it can't read are counted as unreadable.\n\n"
        L"Remembered sizes and settings are kept in <a href=\"" + dataFolder() + L"\">" + dataFolder() + L"</a>.";
    std::wstring footer = L"Version " DS_VERSION_STRING_W L" (" + build + L")";
    TASKDIALOGCONFIG config{};
    config.cbSize = sizeof(config);
    config.hwndParent = owner;
    config.hInstance = GetModuleHandleW(nullptr);
    config.dwFlags = TDF_ENABLE_HYPERLINKS | TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.dwCommonButtons = TDCBF_OK_BUTTON;
    config.pszWindowTitle = L"About Disk Scout";
    config.pszMainIcon = MAKEINTRESOURCEW(IDI_APP);
    config.pszMainInstruction = L"Disk Scout";
    config.pszContent = content.c_str();
    config.pszFooter = footer.c_str();
    config.pfCallback = openLinks;
    TaskDialogIndirect(&config, nullptr, nullptr, nullptr);
}

}  // namespace

void showAbout(HWND owner) {
    if (!openAboutPage(owner)) showAboutDialog(owner);
}

void showShortcutsDialog(HWND owner) {
    const wchar_t* content =
        L"Back\tAlt+Left, Backspace\n"
        L"Forward\tAlt+Right\n"
        L"Enclosing folder\tAlt+Up\n"
        L"Home\tAlt+Home\n"
        L"Type a path\tCtrl+L, Alt+D, F4\n"
        L"Refresh\tF5, Ctrl+R\n"
        L"Open\tEnter, double-click\n"
        L"\n"
        L"Calculate sizes / Stop\tCtrl+K\n"
        L"Recalculate everything here\tCtrl+Shift+K\n"
        L"\n"
        L"Show in Explorer\tCtrl+E\n"
        L"Copy path\tCtrl+Shift+C (Ctrl+C in the list)\n"
        L"Select all\tCtrl+A\n"
        L"Context menu\tShift+F10, Menu key\n"
        L"Next pane\tTab, Shift+Tab\n"
        L"Keyboard shortcuts\tF1\n"
        L"Quit\tAlt+F4";
    // The task dialog doesn't do tab stops, so pad the names into a column.
    std::wstring text;
    for (const wchar_t* line = content; *line;) {
        const wchar_t* end = wcschr(line, L'\n');
        std::wstring row = end ? std::wstring(line, end) : std::wstring(line);
        size_t tab = row.find(L'\t');
        if (tab != std::wstring::npos) {
            std::wstring name = row.substr(0, tab);
            std::wstring keys = row.substr(tab + 1);
            row = name + L":  " + keys;
        }
        text += row + L"\n";
        if (!end) break;
        line = end + 1;
    }
    TASKDIALOGCONFIG config{};
    config.cbSize = sizeof(config);
    config.hwndParent = owner;
    config.hInstance = GetModuleHandleW(nullptr);
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.dwCommonButtons = TDCBF_CLOSE_BUTTON;
    config.pszWindowTitle = L"Keyboard Shortcuts";
    config.pszMainInstruction = L"Keyboard shortcuts";
    config.pszContent = text.c_str();
    config.pszFooterIcon = TD_INFORMATION_ICON;
    config.pszFooter = L"Most are the same as in Explorer.";
    TaskDialogIndirect(&config, nullptr, nullptr, nullptr);
}

}  // namespace ds
