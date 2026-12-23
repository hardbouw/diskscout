// One folder-size calculation, the same walk as the Mac app's ScanJob and app.py's
// run_scan with read_directory_windows. Runs on its own thread; read progress with
// snapshot().
#pragma once

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>

#include "core/cache.h"

namespace ds {

constexpr int kDefaultDepth = 3;
constexpr int kMaxDepth = 6;

enum class ScanStatus { Queued, Scanning, Done, Cancelled, Failed };

struct ScanSnapshot {
    uint64_t id = 0;
    std::wstring path;
    int depth = kDefaultDepth;
    ScanStatus status = ScanStatus::Queued;
    uint64_t scanned = 0;
    uint64_t errors = 0;
    std::wstring current;  // the top-level subfolder being walked, "" when none
    std::wstring error;    // Windows' message when status is Failed
    double started = 0;
    double finished = 0;

    bool isActive() const { return status == ScanStatus::Queued || status == ScanStatus::Scanning; }
    // True when this scan will produce sizes for the subfolders of `other`.
    bool covers(const std::wstring& other) const;
};

class ScanJob {
public:
    ScanJob(std::wstring path, int depth, bool force);
    ScanJob(const ScanJob&) = delete;
    ScanJob& operator=(const ScanJob&) = delete;
    ~ScanJob();

    uint64_t id() const { return id_; }
    const std::wstring& path() const { return path_; }
    int depth() const { return depth_; }
    bool force() const { return force_; }

    ScanSnapshot snapshot() const;
    void cancel();
    bool isCancelled() const;

    // Walks the tree on the calling thread and saves the cache at the end.
    void run(SizeCache& cache);

    // Runs run() on a new thread. `job` and `cache` are kept alive until it finishes. When
    // `previous` is given (normally just cancelled), the new scan waits for it to finish
    // first, so only one scan walks and saves at a time, as with app.py's single worker.
    static bool start(const std::shared_ptr<ScanJob>& job, const std::shared_ptr<SizeCache>& cache,
                      const std::shared_ptr<ScanJob>& previous = nullptr);
    // Waits for a thread started with start(); true when it has finished.
    bool wait(DWORD milliseconds) const;

private:
    struct Walk;

    const uint64_t id_;
    const std::wstring path_;
    const int depth_;
    const bool force_;

    mutable SRWLOCK lock_ = SRWLOCK_INIT;
    ScanSnapshot published_;
    volatile LONG cancelled_ = 0;
    HANDLE thread_ = nullptr;
};

}  // namespace ds
