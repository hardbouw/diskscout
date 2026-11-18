// Size, age and status wording, the same as the Mac and Linux apps (linux/src/status.rs),
// with sizes as Explorer shows them.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/listing.h"
#include "core/scan.h"

namespace ds {

// As Explorer shows sizes: "0 bytes", "1.50 KB", "12.3 GB" (StrFormatByteSizeW).
std::wstring formatBytes(int64_t bytes);
// "just now", "5 min ago", "3 h ago", "1 day ago".
std::wstring formatAge(double seconds, double now);
// 1234567 -> "1,234,567".
std::wstring groupDigits(uint64_t value);
// "1 item", "2,000 items".
std::wstring plural(uint64_t count, const wchar_t* word);
// A modification time in the user's short date and time format.
std::wstring formatModified(double seconds);

// What the folder being shown needs to describe itself.
struct FolderState {
    std::wstring path;
    const std::vector<Entry>* entries = nullptr;
    const ScanSnapshot* job = nullptr;  // the latest calculation, if any
    bool autoCalculate = true;
    double now = 0;

    bool hasMissingSizes() const;
    bool jobCoversHere() const;
    std::wstring sizeLabel(const Entry& entry) const;
    std::wstring statusText() const;
    // True when the "can't be read without administrator rights" note should show.
    bool showsAccessHint(bool loadError) const;
};

}  // namespace ds
