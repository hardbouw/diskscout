// Remembered folder totals, keyed by parent folder then name, saved between launches.
// Same file and format as the web version on Windows (app.py SizeCache):
// %LOCALAPPDATA%\DiskScout\sizes.json, {"version":1,"entries":{parent:{name:[bytes,at]}}}.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <unordered_map>

namespace ds {

constexpr double kCacheMaxAge = 30 * 24 * 3600.0;  // forget sizes older than 30 days
constexpr double kReuseSeconds = 15 * 60.0;        // automatic scans reuse totals newer than this

struct Remembered {
    int64_t bytes = 0;
    double at = 0;  // seconds since 1970
};

class SizeCache {
public:
    explicit SizeCache(std::wstring file);
    SizeCache(const SizeCache&) = delete;
    SizeCache& operator=(const SizeCache&) = delete;

    static std::wstring defaultFile();

    bool get(const std::wstring& path, Remembered& value) const;
    std::unordered_map<std::wstring, Remembered> children(const std::wstring& parent) const;
    void put(const std::wstring& path, int64_t bytes, double at);
    // Keeps remembered parent totals roughly right after a subfolder is rescanned.
    void adjustAncestors(const std::wstring& path, int64_t delta);
    // Forget everything (Forget Remembered Sizes), in memory and on disk.
    void clear();
    size_t entryCount() const;

    // Loads the file, dropping entries older than 30 days. A missing or broken file
    // leaves the cache empty.
    void load();
    bool save() const;
    // The same, from and to text, for tests.
    void loadFromText(const std::string& text, double now);
    std::string toText() const;

    const std::wstring& file() const { return file_; }

private:
    std::wstring file_;
    mutable SRWLOCK lock_ = SRWLOCK_INIT;
    mutable SRWLOCK saveLock_ = SRWLOCK_INIT;
    std::unordered_map<std::wstring, std::unordered_map<std::wstring, Remembered>> data_;
};

}  // namespace ds
