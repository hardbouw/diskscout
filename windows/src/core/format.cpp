#include "core/format.h"

#include <windows.h>
#include <shlwapi.h>

#include <cmath>

#include "core/paths.h"

namespace ds {

std::wstring formatBytes(int64_t bytes) {
    wchar_t buffer[64] = {};
    if (!StrFormatByteSizeW(bytes < 0 ? 0 : bytes, buffer, 64)) return groupDigits(static_cast<uint64_t>(bytes)) + L" bytes";
    return buffer;
}

std::wstring formatAge(double seconds, double now) {
    double elapsed = now - seconds;
    if (elapsed < 0) elapsed = 0;
    if (elapsed < 60) return L"just now";
    long long minutes = std::llround(elapsed / 60.0);
    if (minutes < 60) return std::to_wstring(minutes) + L" min ago";
    long long hours = std::llround(static_cast<double>(minutes) / 60.0);
    if (hours < 24) return std::to_wstring(hours) + L" h ago";
    long long days = std::llround(static_cast<double>(hours) / 24.0);
    return std::to_wstring(days) + (days == 1 ? L" day ago" : L" days ago");
}

std::wstring groupDigits(uint64_t value) {
    std::wstring digits = std::to_wstring(value);
    std::wstring out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) out.push_back(L',');
        out.push_back(digits[i]);
    }
    return out;
}

std::wstring plural(uint64_t count, const wchar_t* word) {
    return groupDigits(count) + L" " + word + (count == 1 ? L"" : L"s");
}

std::wstring formatModified(double seconds) {
    long long ticks = static_cast<long long>(seconds * 10000000.0) + 116444736000000000LL;
    FILETIME utc{static_cast<DWORD>(ticks & 0xFFFFFFFF), static_cast<DWORD>(ticks >> 32)};
    FILETIME local;
    SYSTEMTIME time;
    if (!FileTimeToLocalFileTime(&utc, &local) || !FileTimeToSystemTime(&local, &time)) return L"";
    wchar_t date[128] = {}, clock[128] = {};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &time, nullptr, date, 128, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &time, nullptr, clock, 128);
    return std::wstring(date) + L" " + clock;
}

bool FolderState::hasMissingSizes() const {
    if (!entries) return false;
    for (const auto& entry : *entries) {
        if (entry.kind == EntryKind::Folder && !entry.hasBytes) return true;
    }
    return false;
}

bool FolderState::jobCoversHere() const { return job && job->isActive() && job->covers(path); }

std::wstring FolderState::sizeLabel(const Entry& entry) const {
    if (entry.kind == EntryKind::Folder && !entry.hasBytes) {
        if (jobCoversHere()) return job->current == entry.path ? L"Scanning…" : L"Waiting…";
        return L"Not calculated";
    }
    if (entry.kind == EntryKind::Link) return L"—";
    return formatBytes(entry.bytes);
}

std::wstring FolderState::statusText() const {
    if (job && job->isActive()) {
        std::wstring checked = plural(job->scanned, L"item") + L" checked";
        if (job->covers(path)) {
            if (job->status == ScanStatus::Queued) return L"Starting folder size calculation…";
            std::wstring current = job->current.empty() ? L"" : L" · " + displayName(job->current);
            return L"Calculating folder sizes" + current + L" · " + checked + L"…";
        }
        return L"Calculating sizes in " + displayName(job->path) + L" in the background · " + checked + L"…";
    }
    if (job && job->path == path && job->status == ScanStatus::Failed) return job->error;

    bool hasFolders = false;
    bool hasOldest = false;
    double oldest = 0;
    if (entries) {
        for (const auto& entry : *entries) {
            if (entry.kind != EntryKind::Folder) continue;
            hasFolders = true;
            if (entry.hasSizedAt && (!hasOldest || entry.sizedAt < oldest)) {
                oldest = entry.sizedAt;
                hasOldest = true;
            }
        }
    }
    if (!hasOldest) return hasFolders && !autoCalculate ? L"Folder sizes aren't calculated yet." : L"";
    std::wstring age = formatAge(oldest, now);
    std::wstring text = hasMissingSizes() ? L"Some folder sizes are missing. Others calculated " + age + L"."
                                          : L"Folder sizes calculated " + age + L".";
    if (job && job->path == path && job->status == ScanStatus::Done && job->errors > 0) {
        // As the Mac app says it ("… items macOS couldn't read.").
        text += L" " + plural(job->errors, L"item") + L" Windows couldn't read.";
    }
    return text;
}

bool FolderState::showsAccessHint(bool loadError) const {
    return loadError || (job && (job->path == path || job->covers(path)) && job->errors > 0);
}

}  // namespace ds
