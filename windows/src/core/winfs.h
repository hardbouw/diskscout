// Reading folders the way winfs.py does: one GetFileInformationByHandleEx
// (FileIdBothDirectoryInfo) pass per folder gives every entry's allocated size, attributes,
// reparse tag and file ID, without opening each file.
#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ds {

enum class EntryKind { Folder, File, Link };

// One entry as the listing reports it. `name` points into the listing's buffer and is
// valid only during the callback.
struct RawEntry {
    const wchar_t* name;
    size_t nameLength;
    DWORD attributes;
    int64_t allocated;      // bytes on disk (Explorer's "Size on disk")
    long long lastWrite;    // FILETIME ticks
    uint64_t fileId;        // 0 when the filesystem has none
    DWORD reparseTag;       // 0 unless it's a reparse point
};

// Symbolic links, junctions and volume mount points: reparse points whose tag is a "name
// surrogate". They're never followed. OneDrive's cloud-file folders are reparse points
// too, but not name surrogates, so they're walked like normal folders.
bool isLink(DWORD attributes, DWORD reparseTag);
EntryKind entryKind(DWORD attributes, DWORD reparseTag);

// Calls `visit` for each entry in `path` except "." and "..". Returns false with `error`
// set when the folder can't be read. Falls back to FindFirstFileExW (logical sizes, no
// file IDs) on filesystems that can't list with IDs, such as some network shares.
bool forEachEntry(const std::wstring& path, const std::function<void(const RawEntry&)>& visit, DWORD& error);

// The FindFirstFileExW path on its own, for tests.
bool forEachEntryFallback(const std::wstring& path, const std::function<void(const RawEntry&)>& visit, DWORD& error);

// True on NTFS and ReFS, where a file ID identifies a file (and its hard links) on the volume.
bool hasUniqueFileIds(const std::wstring& path);

// Attributes and reparse tag of one item without following it. False with `error` set
// when it can't be read.
bool itemInfo(const std::wstring& path, DWORD& attributes, DWORD& reparseTag, DWORD& error);

struct Drive {
    std::wstring name;  // "Local Disk (C:)", as Explorer names it
    std::wstring path;  // "C:\"
    UINT type;          // DRIVE_FIXED, DRIVE_REMOVABLE, ...
};

// Drive letters that are ready (winfs.drives). Network drives aren't asked for their label,
// which can hang when the share is gone.
std::vector<Drive> drives();

// The root of the volume holding `path`, e.g. "C:\".
std::wstring volumeRoot(const std::wstring& path);

// Total and free bytes on the volume holding `path` (shutil.disk_usage).
bool volumeUsage(const std::wstring& path, uint64_t& total, uint64_t& free);

// On 64-bit Windows, a 32-bit program sees SysWOW64 when it opens System32. The x86 build
// calls this on its scanning and listing threads, never on the UI thread, where the shell
// needs redirection. Does nothing in the x64 build. Returns a token for restore.
void* disableFileSystemRedirection();
void restoreFileSystemRedirection(void* token);
// True when this is the x86 build running on 64-bit Windows.
bool isWow64();

}  // namespace ds
