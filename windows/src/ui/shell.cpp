#include "ui/shell.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <cstring>
#include <cwctype>
#include <map>

#include "core/paths.h"

namespace ds {
namespace {

std::wstring extensionOf(const std::wstring& name) {
    size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot == 0) return L"";
    std::wstring extension = name.substr(dot);
    for (auto& c : extension) c = static_cast<wchar_t>(towlower(c));
    return extension;
}

int iconByAttributes(const wchar_t* name, DWORD attributes) {
    SHFILEINFOW info{};
    if (!SHGetFileInfoW(name, attributes, &info, sizeof(info),
                        SHGFI_USEFILEATTRIBUTES | SHGFI_SYSICONINDEX | SHGFI_SMALLICON)) {
        return 0;
    }
    return info.iIcon;
}

}  // namespace

HIMAGELIST systemImageList() {
    static HIMAGELIST list = [] {
        SHFILEINFOW info{};
        return reinterpret_cast<HIMAGELIST>(
            SHGetFileInfoW(L"C:\\", 0, &info, sizeof(info), SHGFI_SYSICONINDEX | SHGFI_SMALLICON));
    }();
    return list;
}

int iconIndexFor(const Entry& entry) {
    // Only the UI thread asks, so a plain map is enough.
    static std::map<std::wstring, int> byExtension;
    static int folderIcon = -1;
    bool folderLike = (entry.attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (folderLike) {
        if (folderIcon < 0) folderIcon = iconByAttributes(L"folder", FILE_ATTRIBUTE_DIRECTORY);
        return folderIcon;
    }
    std::wstring extension = extensionOf(entry.name);
    auto found = byExtension.find(extension);
    if (found != byExtension.end()) return found->second;
    std::wstring probe = L"file" + extension;
    int index = iconByAttributes(probe.c_str(), FILE_ATTRIBUTE_NORMAL);
    byExtension[extension] = index;
    return index;
}

int iconIndexForPath(const std::wstring& path) {
    SHFILEINFOW info{};
    if (!SHGetFileInfoW(path.c_str(), 0, &info, sizeof(info), SHGFI_SYSICONINDEX | SHGFI_SMALLICON)) {
        return iconByAttributes(L"folder", FILE_ATTRIBUTE_DIRECTORY);
    }
    return info.iIcon;
}

int linkOverlayIndex() {
    static int overlay = [] {
        int index = SHGetIconOverlayIndexW(nullptr, IDO_SHGIOI_LINK);
        return index > 0 ? index : 0;
    }();
    return overlay;
}

void openWithDefaultApp(HWND owner, const std::wstring& path) {
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_LOG_USAGE;
    info.hwnd = owner;
    info.lpFile = path.c_str();
    info.nShow = SW_SHOWNORMAL;
    ShellExecuteExW(&info);  // Windows shows its own message when it fails
}

void showInExplorer(HWND owner, const std::wstring& folder, const std::vector<std::wstring>& paths) {
    PIDLIST_ABSOLUTE folderId = nullptr;
    if (FAILED(SHParseDisplayName(folder.c_str(), nullptr, &folderId, 0, nullptr)) || !folderId) {
        openWithDefaultApp(owner, folder);
        return;
    }
    std::vector<PIDLIST_ABSOLUTE> items;
    for (const auto& path : paths) {
        PIDLIST_ABSOLUTE item = nullptr;
        if (SUCCEEDED(SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr)) && item) items.push_back(item);
    }
    std::vector<PCUITEMID_CHILD> children;
    for (auto item : items) children.push_back(ILFindLastID(item));
    HRESULT result = SHOpenFolderAndSelectItems(folderId, static_cast<UINT>(children.size()),
                                                children.empty() ? nullptr : children.data(), 0);
    if (FAILED(result)) openWithDefaultApp(owner, folder);
    for (auto item : items) CoTaskMemFree(item);
    CoTaskMemFree(folderId);
}

bool copyToClipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (memory) {
        void* target = GlobalLock(memory);
        if (target) {
            memcpy(target, text.c_str(), bytes);
            GlobalUnlock(memory);
            ok = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
        }
        if (!ok) GlobalFree(memory);
    }
    CloseClipboard();
    return ok;
}

bool chooseFolder(HWND owner, const std::wstring& initial, std::wstring& chosen) {
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return false;
    }
    bool ok = false;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"Choose a Folder");
    IShellItem* start = nullptr;
    if (!initial.empty() && SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
        dialog->SetFolder(start);
        start->Release();
    }
    if (SUCCEEDED(dialog->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                chosen = path;
                CoTaskMemFree(path);
                ok = true;
            }
            item->Release();
        }
    }
    dialog->Release();
    return ok;
}

bool resolveLink(const std::wstring& path, std::wstring& target) {
    HANDLE handle = CreateFileW(extendedPath(path).c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    wchar_t buffer[32768];
    DWORD length = GetFinalPathNameByHandleW(handle, buffer, 32768, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    CloseHandle(handle);
    if (length == 0 || length >= 32768) return false;
    return normalizePath(std::wstring(buffer, length), target);
}

}  // namespace ds
