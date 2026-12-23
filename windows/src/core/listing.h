// Listing one folder for the table (app.py list_directory_windows).
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

#include "core/cache.h"
#include "core/winfs.h"

namespace ds {

struct Entry {
    std::wstring name;
    std::wstring path;
    EntryKind kind = EntryKind::File;
    bool hasBytes = false;   // folders: a remembered size exists
    int64_t bytes = 0;       // files and links: allocated bytes; folders: the remembered total
    bool hasSizedAt = false;
    double sizedAt = 0;      // when a folder's size was calculated
    double modified = 0;     // seconds since 1970
    DWORD attributes = 0;
};

// Reads `path` with remembered folder sizes filled in. False with `error` set when the
// folder can't be read.
bool listDirectory(const std::wstring& path, const SizeCache& cache, std::vector<Entry>& entries, DWORD& error);

// Fills in folder sizes from the cache again, after a calculation.
void refreshFolderSizes(const std::wstring& path, const SizeCache& cache, std::vector<Entry>& entries);

}  // namespace ds
