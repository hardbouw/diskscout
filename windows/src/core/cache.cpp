#include "core/cache.h"

#include <algorithm>

#include "core/fileio.h"
#include "core/json.h"
#include "core/paths.h"

namespace ds {
namespace {

class ExclusiveLock {
public:
    explicit ExclusiveLock(SRWLOCK& lock) : lock_(lock) { AcquireSRWLockExclusive(&lock_); }
    ~ExclusiveLock() { ReleaseSRWLockExclusive(&lock_); }
    ExclusiveLock(const ExclusiveLock&) = delete;
    ExclusiveLock& operator=(const ExclusiveLock&) = delete;

private:
    SRWLOCK& lock_;
};

class SharedLock {
public:
    explicit SharedLock(SRWLOCK& lock) : lock_(lock) { AcquireSRWLockShared(&lock_); }
    ~SharedLock() { ReleaseSRWLockShared(&lock_); }
    SharedLock(const SharedLock&) = delete;
    SharedLock& operator=(const SharedLock&) = delete;

private:
    SRWLOCK& lock_;
};

}  // namespace

SizeCache::SizeCache(std::wstring file) : file_(std::move(file)) {}

std::wstring SizeCache::defaultFile() { return joinPath(dataFolder(), L"sizes.json"); }

bool SizeCache::get(const std::wstring& path, Remembered& value) const {
    SplitPath split = splitPath(path);
    SharedLock guard(lock_);
    auto parent = data_.find(split.parent);
    if (parent == data_.end()) return false;
    auto child = parent->second.find(split.name);
    if (child == parent->second.end()) return false;
    value = child->second;
    return true;
}

std::unordered_map<std::wstring, Remembered> SizeCache::children(const std::wstring& parent) const {
    SharedLock guard(lock_);
    auto found = data_.find(parent);
    return found == data_.end() ? std::unordered_map<std::wstring, Remembered>{} : found->second;
}

void SizeCache::put(const std::wstring& path, int64_t bytes, double at) {
    SplitPath split = splitPath(path);
    ExclusiveLock guard(lock_);
    data_[split.parent][split.name] = Remembered{bytes, at};
}

void SizeCache::adjustAncestors(const std::wstring& path, int64_t delta) {
    if (delta == 0) return;
    ExclusiveLock guard(lock_);
    std::wstring current = path;
    std::wstring parent;
    while (parentOf(current, parent)) {
        current = parent;
        SplitPath split = splitPath(current);
        auto folder = data_.find(split.parent);
        if (folder == data_.end()) continue;
        auto entry = folder->second.find(split.name);
        if (entry == folder->second.end()) continue;
        entry->second.bytes = std::max<int64_t>(0, entry->second.bytes + delta);
    }
}

void SizeCache::clear() {
    {
        ExclusiveLock guard(lock_);
        data_.clear();
    }
    save();
}

size_t SizeCache::entryCount() const {
    SharedLock guard(lock_);
    size_t count = 0;
    for (const auto& parent : data_) count += parent.second.size();
    return count;
}

void SizeCache::load() {
    std::string text;
    if (!readFile(file_, text)) return;
    loadFromText(text, unixNow());
}

void SizeCache::loadFromText(const std::string& text, double now) {
    JsonValue root;
    if (!parseJson(text, root)) return;
    const JsonValue* version = root.get(L"version");
    const JsonValue* entries = root.get(L"entries");
    if (!version || !version->isNumber() || version->number != 1 || !entries ||
        entries->type != JsonValue::Type::Object) {
        return;
    }
    double cutoff = now - kCacheMaxAge;
    std::unordered_map<std::wstring, std::unordered_map<std::wstring, Remembered>> clean;
    for (const auto& parent : entries->object) {
        if (parent.second.type != JsonValue::Type::Object) continue;
        std::unordered_map<std::wstring, Remembered> kept;
        for (const auto& child : parent.second.object) {
            const JsonValue& value = child.second;
            if (value.type != JsonValue::Type::Array || value.array.size() != 2) continue;
            const JsonValue& bytes = value.array[0];
            const JsonValue& at = value.array[1];
            if (!bytes.isNumber() || !at.isNumber() || !(at.number >= cutoff)) continue;
            kept[child.first] = Remembered{bytes.asInt64(), at.number};
        }
        if (!kept.empty()) clean[parent.first] = std::move(kept);
    }
    ExclusiveLock guard(lock_);
    data_ = std::move(clean);
}

std::string SizeCache::toText() const {
    std::string out = "{\"version\":1,\"entries\":{";
    SharedLock guard(lock_);
    bool firstParent = true;
    for (const auto& parent : data_) {
        if (parent.second.empty()) continue;
        if (!firstParent) out.push_back(',');
        firstParent = false;
        appendJsonString(out, parent.first);
        out += ":{";
        bool firstChild = true;
        for (const auto& child : parent.second) {
            if (!firstChild) out.push_back(',');
            firstChild = false;
            appendJsonString(out, child.first);
            out += ":[";
            appendJsonNumber(out, child.second.bytes);
            out.push_back(',');
            appendJsonNumber(out, child.second.at);
            out.push_back(']');
        }
        out.push_back('}');
    }
    out += "}}";
    return out;
}

bool SizeCache::save() const {
    // One save at a time (the scan thread and the window closing can both save), so the
    // temporary file isn't written twice at once.
    ExclusiveLock saving(saveLock_);
    std::string text = toText();
    // The folder: %LOCALAPPDATA%\DiskScout normally, any folder in tests.
    std::wstring folder = directoryName(file_);
    if (!folder.empty()) CreateDirectoryW(extendedPath(folder).c_str(), nullptr);
    return writeFileAtomically(file_, text);
}

}  // namespace ds
