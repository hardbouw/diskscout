#include "core/winfs.h"

#include <cwctype>

#include "core/paths.h"
#include "core/win7.h"

namespace ds {
namespace {

constexpr DWORD kNameSurrogateBit = 0x20000000;
constexpr DWORD kBufferSize = 64 * 1024;

bool isDotOrDotDot(const wchar_t* name, size_t length) {
    return (length == 1 && name[0] == L'.') || (length == 2 && name[0] == L'.' && name[1] == L'.');
}

bool isUnsupported(DWORD code) {
    // Filesystems that can't list with file IDs answer with one of these (winfs.UNSUPPORTED).
    return code == ERROR_INVALID_FUNCTION || code == ERROR_NOT_SUPPORTED || code == ERROR_INVALID_PARAMETER ||
           code == ERROR_INVALID_LEVEL;
}

bool volumeInformation(const std::wstring& root, std::wstring& label, std::wstring& filesystem) {
    wchar_t labelBuffer[MAX_PATH + 1] = {};
    wchar_t fsBuffer[MAX_PATH + 1] = {};
    if (!GetVolumeInformationW(root.c_str(), labelBuffer, MAX_PATH + 1, nullptr, nullptr, nullptr, fsBuffer,
                               MAX_PATH + 1)) {
        return false;
    }
    label = labelBuffer;
    filesystem = fsBuffer;
    return true;
}

}  // namespace

bool isLink(DWORD attributes, DWORD reparseTag) {
    return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) && (reparseTag & kNameSurrogateBit);
}

EntryKind entryKind(DWORD attributes, DWORD reparseTag) {
    if (isLink(attributes, reparseTag)) return EntryKind::Link;
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) return EntryKind::Folder;
    return EntryKind::File;
}

bool forEachEntry(const std::wstring& path, const std::function<void(const RawEntry&)>& visit, DWORD& error) {
    HANDLE handle = CreateFileW(extendedPath(path).c_str(), FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        return false;
    }
    // 8-byte aligned, as FILE_ID_BOTH_DIR_INFO requires.
    std::vector<unsigned long long> buffer(kBufferSize / sizeof(unsigned long long));
    FILE_INFO_BY_HANDLE_CLASS infoClass = FileIdBothDirectoryRestartInfo;
    bool ok = true;
    while (true) {
        if (!GetFileInformationByHandleEx(handle, infoClass, buffer.data(), kBufferSize)) {
            DWORD code = GetLastError();
            if (code == ERROR_NO_MORE_FILES) break;
            if (infoClass == FileIdBothDirectoryRestartInfo) {
                if (code == ERROR_FILE_NOT_FOUND) break;  // an empty drive root has no "." or ".." either
                if (isUnsupported(code)) {
                    CloseHandle(handle);
                    return forEachEntryFallback(path, visit, error);
                }
            }
            error = code;
            ok = false;
            break;
        }
        infoClass = FileIdBothDirectoryInfo;
        const auto* bytes = reinterpret_cast<const unsigned char*>(buffer.data());
        size_t offset = 0;
        while (true) {
            const auto* info = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(bytes + offset);
            size_t nameLength = info->FileNameLength / sizeof(wchar_t);
            if (!isDotOrDotDot(info->FileName, nameLength)) {
                RawEntry entry;
                entry.name = info->FileName;
                entry.nameLength = nameLength;
                entry.attributes = info->FileAttributes;
                entry.allocated = info->AllocationSize.QuadPart > 0 ? info->AllocationSize.QuadPart : 0;
                entry.lastWrite = info->LastWriteTime.QuadPart;
                entry.fileId = static_cast<uint64_t>(info->FileId.QuadPart);
                // For reparse points, EaSize holds the reparse tag.
                entry.reparseTag = (info->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ? info->EaSize : 0;
                visit(entry);
            }
            if (!info->NextEntryOffset) break;
            offset += info->NextEntryOffset;
        }
    }
    CloseHandle(handle);
    return ok;
}

bool forEachEntryFallback(const std::wstring& path, const std::function<void(const RawEntry&)>& visit, DWORD& error) {
    std::wstring pattern = extendedPath(joinPath(path, L"*"));
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                   FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE) {
        DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND) return true;
        error = code;
        return false;
    }
    do {
        size_t length = wcslen(data.cFileName);
        if (isDotOrDotDot(data.cFileName, length)) continue;
        RawEntry entry;
        entry.name = data.cFileName;
        entry.nameLength = length;
        entry.attributes = data.dwFileAttributes;
        entry.allocated = static_cast<int64_t>((static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow);
        entry.lastWrite = (static_cast<long long>(data.ftLastWriteTime.dwHighDateTime) << 32) |
                          data.ftLastWriteTime.dwLowDateTime;
        entry.fileId = 0;
        entry.reparseTag = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ? data.dwReserved0 : 0;
        visit(entry);
    } while (FindNextFileW(find, &data));
    DWORD code = GetLastError();
    FindClose(find);
    if (code != ERROR_NO_MORE_FILES) {
        error = code;
        return false;
    }
    return true;
}

std::wstring volumeRoot(const std::wstring& path) {
    wchar_t buffer[MAX_PATH + 1] = {};
    if (!GetVolumePathNameW(path.c_str(), buffer, MAX_PATH + 1)) return L"";
    return buffer;
}

bool hasUniqueFileIds(const std::wstring& path) {
    std::wstring root = volumeRoot(path);
    std::wstring label, filesystem;
    if (root.empty() || !volumeInformation(root, label, filesystem)) return false;
    for (auto& c : filesystem) c = static_cast<wchar_t>(towupper(c));
    return filesystem == L"NTFS" || filesystem == L"REFS";
}

bool itemInfo(const std::wstring& path, DWORD& attributes, DWORD& reparseTag, DWORD& error) {
    WIN32_FILE_ATTRIBUTE_DATA data;
    if (!GetFileAttributesExW(extendedPath(path).c_str(), GetFileExInfoStandard, &data)) {
        error = GetLastError();
        return false;
    }
    attributes = data.dwFileAttributes;
    reparseTag = 0;
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        // The tag comes with FindFirstFile; a root has none and isn't a reparse point.
        WIN32_FIND_DATAW find;
        HANDLE handle = FindFirstFileExW(extendedPath(path).c_str(), FindExInfoBasic, &find, FindExSearchNameMatch,
                                         nullptr, 0);
        if (handle != INVALID_HANDLE_VALUE) {
            reparseTag = find.dwReserved0;
            FindClose(handle);
        }
    }
    return true;
}

std::vector<Drive> drives() {
    std::vector<Drive> found;
    DWORD mask = GetLogicalDrives();
    for (int index = 0; index < 26; ++index) {
        if (!(mask >> index & 1)) continue;
        wchar_t letter = static_cast<wchar_t>(L'A' + index);
        std::wstring root{letter, L':', L'\\'};
        UINT type = GetDriveTypeW(root.c_str());
        const wchar_t* kind = nullptr;
        switch (type) {
        case DRIVE_REMOVABLE: kind = L"USB Drive"; break;
        case DRIVE_FIXED: kind = L"Local Disk"; break;
        case DRIVE_REMOTE: kind = L"Network Drive"; break;
        case DRIVE_CDROM: kind = L"CD Drive"; break;
        case DRIVE_RAMDISK: kind = L"RAM Disk"; break;
        default: continue;
        }
        std::wstring label, filesystem;
        if (type != DRIVE_REMOTE && !volumeInformation(root, label, filesystem)) continue;  // no disc or card
        Drive drive;
        drive.name = (label.empty() ? std::wstring(kind) : label) + L" (" + letter + L":)";
        drive.path = root;
        drive.type = type;
        found.push_back(drive);
    }
    return found;
}

bool volumeUsage(const std::wstring& path, uint64_t& total, uint64_t& free) {
    ULARGE_INTEGER available{}, totalBytes{}, freeBytes{};
    if (!GetDiskFreeSpaceExW(path.c_str(), &available, &totalBytes, &freeBytes)) return false;
    if (totalBytes.QuadPart == 0) return false;
    total = totalBytes.QuadPart;
    free = freeBytes.QuadPart;
    return true;
}

bool isWow64() {
#if defined(_M_IX86)
    using IsWow64ProcessFn = BOOL(WINAPI*)(HANDLE, PBOOL);
    static const auto isWow64Process = optionalFunction<IsWow64ProcessFn>(L"kernel32.dll", "IsWow64Process");
    BOOL wow64 = FALSE;
    return isWow64Process && isWow64Process(GetCurrentProcess(), &wow64) && wow64;
#else
    return false;
#endif
}

void* disableFileSystemRedirection() {
#if defined(_M_IX86)
    if (!isWow64()) return nullptr;
    using DisableFn = BOOL(WINAPI*)(PVOID*);
    static const auto disable = optionalFunction<DisableFn>(L"kernel32.dll", "Wow64DisableWow64FsRedirection");
    void* token = nullptr;
    if (disable && disable(&token)) return token ? token : reinterpret_cast<void*>(1);
#endif
    return nullptr;
}

void restoreFileSystemRedirection(void* token) {
#if defined(_M_IX86)
    if (!token) return;
    using RevertFn = BOOL(WINAPI*)(PVOID);
    static const auto revert = optionalFunction<RevertFn>(L"kernel32.dll", "Wow64RevertWow64FsRedirection");
    if (revert) revert(token == reinterpret_cast<void*>(1) ? nullptr : token);
#else
    (void)token;
#endif
}

}  // namespace ds
