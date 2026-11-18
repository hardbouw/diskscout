#include "core/listing.h"

#include "core/fileio.h"
#include "core/paths.h"

namespace ds {

bool listDirectory(const std::wstring& path, const SizeCache& cache, std::vector<Entry>& entries, DWORD& error) {
    entries.clear();
    void* redirection = disableFileSystemRedirection();
    bool ok = forEachEntry(path, [&](const RawEntry& raw) {
        Entry entry;
        entry.name.assign(raw.name, raw.nameLength);
        entry.path = joinPath(path, entry.name);
        entry.kind = entryKind(raw.attributes, raw.reparseTag);
        entry.attributes = raw.attributes;
        entry.modified = fileTimeToUnix(raw.lastWrite);
        if (entry.kind != EntryKind::Folder) {
            entry.hasBytes = true;
            entry.bytes = raw.allocated;
        }
        entries.push_back(std::move(entry));
    }, error);
    restoreFileSystemRedirection(redirection);
    if (ok) refreshFolderSizes(path, cache, entries);
    return ok;
}

void refreshFolderSizes(const std::wstring& path, const SizeCache& cache, std::vector<Entry>& entries) {
    auto remembered = cache.children(path);
    for (auto& entry : entries) {
        if (entry.kind != EntryKind::Folder) continue;
        auto found = remembered.find(entry.name);
        entry.hasBytes = entry.hasSizedAt = found != remembered.end();
        entry.bytes = entry.hasBytes ? found->second.bytes : 0;
        entry.sizedAt = entry.hasSizedAt ? found->second.at : 0;
    }
}

}  // namespace ds
