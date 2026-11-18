#include "core/scan.h"

#include <process.h>

#include <new>
#include <vector>

#include "core/fileio.h"
#include "core/paths.h"
#include "core/winfs.h"

namespace ds {
namespace {

volatile LONG64 nextJobId = 0;

// File IDs seen so far, so a hard-linked file is counted once. Open addressing with
// linear probing: about 16 bytes per file, 25 MB for the 1.4 million items on C:\.
class FileIdSet {
public:
    FileIdSet() : slots_(1 << 16, 0) {}

    // Returns false when `id` was already there. 0 isn't a valid file ID and is never stored.
    bool insert(uint64_t id) {
        if (id == 0) return true;
        if ((count_ + 1) * 2 > slots_.size()) grow();
        if (!place(slots_, id)) return false;
        ++count_;
        return true;
    }

private:
    static uint64_t mix(uint64_t x) {  // splitmix64
        x += 0x9E3779B97F4A7C15ULL;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
        return x ^ (x >> 31);
    }

    static bool place(std::vector<uint64_t>& slots, uint64_t id) {
        size_t mask = slots.size() - 1;
        for (size_t i = static_cast<size_t>(mix(id)) & mask;; i = (i + 1) & mask) {
            if (slots[i] == id) return false;
            if (slots[i] == 0) {
                slots[i] = id;
                return true;
            }
        }
    }

    void grow() {
        std::vector<uint64_t> bigger(slots_.size() * 2, 0);
        for (uint64_t id : slots_) {
            if (id) place(bigger, id);
        }
        slots_.swap(bigger);
    }

    std::vector<uint64_t> slots_;
    size_t count_ = 0;
};

struct Frame {
    std::wstring path;
    int depth;
    int64_t total;
    std::vector<std::wstring> pending;
};

}  // namespace

bool ScanSnapshot::covers(const std::wstring& other) const {
    int level = relativeDepth(other, path);
    return level >= 0 && level + 1 <= depth;
}

struct ScanJob::Walk {
    uint64_t scanned = 0;
    uint64_t errors = 0;
    std::wstring current;
    bool uniqueIds = false;
    FileIdSet seen;
};

ScanJob::ScanJob(std::wstring path, int depth, bool force)
    : id_(static_cast<uint64_t>(InterlockedIncrement64(&nextJobId))),
      path_(std::move(path)),
      depth_(depth),
      force_(force) {
    published_.id = id_;
    published_.path = path_;
    published_.depth = depth_;
    published_.started = unixNow();
}

ScanJob::~ScanJob() {
    if (thread_) CloseHandle(thread_);
}

ScanSnapshot ScanJob::snapshot() const {
    AcquireSRWLockShared(&lock_);
    ScanSnapshot copy = published_;
    ReleaseSRWLockShared(&lock_);
    return copy;
}

void ScanJob::cancel() { InterlockedExchange(&cancelled_, 1); }

bool ScanJob::isCancelled() const { return InterlockedCompareExchange(const_cast<volatile LONG*>(&cancelled_), 0, 0) != 0; }

void ScanJob::run(SizeCache& cache) {
    Walk walk;
    auto publishState = [&](ScanStatus status, const std::wstring& error = L"") {
        AcquireSRWLockExclusive(&lock_);
        published_.status = status;
        published_.scanned = walk.scanned;
        published_.errors = walk.errors;
        published_.current = walk.current;
        if (!error.empty()) published_.error = error;
        if (status != ScanStatus::Scanning && status != ScanStatus::Queued) published_.finished = unixNow();
        ReleaseSRWLockExclusive(&lock_);
    };

    if (isCancelled()) {
        publishState(ScanStatus::Cancelled);
        return;
    }
    publishState(ScanStatus::Scanning);

    void* redirection = disableFileSystemRedirection();
    struct Restore {
        void* token;
        ~Restore() { restoreFileSystemRedirection(token); }
    } restore{redirection};

    DWORD attributes = 0, tag = 0, error = 0;
    if (!itemInfo(path_, attributes, tag, error)) {
        publishState(ScanStatus::Failed, errorMessage(error));
        return;
    }
    walk.uniqueIds = hasUniqueFileIds(path_);

    // Sums the files directly inside `path` and lists the subfolders to walk next.
    // Links, junctions and mount points are never followed, so a scan stays on one
    // volume without comparing devices. Folders count no bytes of their own.
    auto readDirectory = [&](const std::wstring& path, int64_t& total, std::vector<std::wstring>& subfolders) {
        total = 0;
        std::wstring prefix = path;
        if (prefix.empty() || prefix.back() != L'\\') prefix.push_back(L'\\');
        DWORD readError = 0;
        bool readable = forEachEntry(path, [&](const RawEntry& entry) {
            ++walk.scanned;
            if (walk.scanned % 2000 == 0) publishState(ScanStatus::Scanning);
            if (isLink(entry.attributes, entry.reparseTag)) return;
            if (entry.attributes & FILE_ATTRIBUTE_DIRECTORY) {
                subfolders.emplace_back(prefix);
                subfolders.back().append(entry.name, entry.nameLength);
                return;
            }
            // Hard links share a file ID; count the file the first time it's met.
            if (walk.uniqueIds && !walk.seen.insert(entry.fileId)) return;
            total += entry.allocated;
        }, readError);
        if (!readable) ++walk.errors;
    };

    ScanStatus finalStatus = ScanStatus::Done;
    std::wstring failure;
    try {
        Remembered previousRoot;
        bool hadPreviousRoot = cache.get(path_, previousRoot);
        std::vector<Frame> stack;
        stack.push_back(Frame{path_, 0, 0, {}});
        readDirectory(path_, stack.back().total, stack.back().pending);

        while (!stack.empty()) {
            if (isCancelled()) {
                finalStatus = ScanStatus::Cancelled;
                break;
            }
            Frame& top = stack.back();
            if (!top.pending.empty()) {
                std::wstring child = std::move(top.pending.back());
                top.pending.pop_back();
                int childDepth = top.depth + 1;
                if (childDepth == 1) {
                    walk.current = child;
                    publishState(ScanStatus::Scanning);
                }
                if (!force_) {
                    Remembered remembered;
                    if (cache.get(child, remembered) && unixNow() - remembered.at < kReuseSeconds) {
                        top.total += remembered.bytes;
                        continue;
                    }
                }
                Frame next{child, childDepth, 0, {}};
                readDirectory(child, next.total, next.pending);
                stack.push_back(std::move(next));  // `top` is invalid from here on
                continue;
            }
            Frame finished = std::move(stack.back());
            stack.pop_back();
            if (finished.depth <= depth_) cache.put(finished.path, finished.total, unixNow());
            if (!stack.empty()) {
                stack.back().total += finished.total;
            } else if (hadPreviousRoot) {
                cache.adjustAncestors(path_, finished.total - previousRoot.bytes);
            }
        }
    } catch (const std::bad_alloc&) {
        finalStatus = ScanStatus::Failed;
        failure = L"Disk Scout ran out of memory while calculating sizes.";
    }
    walk.current.clear();
    cache.save();
    publishState(finalStatus, failure);
}

namespace {

struct ThreadStart {
    std::shared_ptr<ScanJob> job;
    std::shared_ptr<SizeCache> cache;
    std::shared_ptr<ScanJob> previous;
};

unsigned __stdcall scanThread(void* argument) {
    std::unique_ptr<ThreadStart> start(static_cast<ThreadStart*>(argument));
    if (start->previous) {
        start->previous->wait(INFINITE);
        start->previous.reset();
    }
    start->job->run(*start->cache);
    return 0;
}

}  // namespace

bool ScanJob::start(const std::shared_ptr<ScanJob>& job, const std::shared_ptr<SizeCache>& cache,
                    const std::shared_ptr<ScanJob>& previous) {
    auto* argument = new ThreadStart{job, cache, previous};
    uintptr_t handle = _beginthreadex(nullptr, 0, scanThread, argument, 0, nullptr);
    if (!handle) {
        delete argument;
        return false;
    }
    job->thread_ = reinterpret_cast<HANDLE>(handle);
    return true;
}

bool ScanJob::wait(DWORD milliseconds) const {
    if (!thread_) return true;
    return WaitForSingleObject(thread_, milliseconds) == WAIT_OBJECT_0;
}

}  // namespace ds
