// scan_check: calculates one folder's size from the command line, with the app's scanner,
// like linux/src/bin/scan-check.rs. Used to compare totals with the web version
// (tools/compare_with_web.py) and to time big scans.
//
//   scan_check <folder> [--depth N] [--cache FILE] [--json]
//   scan_check --read-cache FILE      prints the cache as the app loads it (JSON)
//
// Without --cache it uses a temporary cache file, so the app's remembered sizes are untouched.

#include <windows.h>

#include <cstdio>
#include <string>

#include "core/cache.h"
#include "core/fileio.h"
#include "core/json.h"
#include "core/paths.h"
#include "core/scan.h"

using namespace ds;

namespace {

void write(const std::string& text) {
    std::fwrite(text.data(), 1, text.size(), stdout);
}

int usage() {
    write("usage: scan_check <folder> [--depth N] [--cache FILE] [--json]\n"
          "       scan_check --read-cache FILE\n");
    return 2;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    std::wstring folder, cacheFile, readCache;
    int depth = kDefaultDepth;
    bool json = false;
    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"--depth" && i + 1 < argc) depth = _wtoi(argv[++i]);
        else if (arg == L"--cache" && i + 1 < argc) cacheFile = argv[++i];
        else if (arg == L"--read-cache" && i + 1 < argc) readCache = argv[++i];
        else if (arg == L"--json") json = true;
        else if (!arg.empty() && arg[0] != L'-' && folder.empty()) folder = arg;
        else return usage();
    }

    if (!readCache.empty()) {
        SizeCache cache(readCache);
        cache.load();
        write(cache.toText());
        write("\n");
        return 0;
    }
    if (folder.empty() || depth < 1 || depth > kMaxDepth) return usage();
    std::wstring path;
    if (!normalizePath(folder, path)) {
        write("The folder must be an absolute path.\n");
        return 2;
    }

    bool temporaryCache = cacheFile.empty();
    if (temporaryCache) {
        wchar_t temp[MAX_PATH + 1];
        GetTempPathW(MAX_PATH + 1, temp);
        cacheFile = joinPath(temp, L"scan_check-" + std::to_wstring(GetCurrentProcessId()) + L".json");
    }
    SizeCache cache(cacheFile);
    LARGE_INTEGER frequency, start, end;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&start);
    ScanJob job(path, depth, true);
    job.run(cache);
    QueryPerformanceCounter(&end);
    double seconds = static_cast<double>(end.QuadPart - start.QuadPart) / static_cast<double>(frequency.QuadPart);
    ScanSnapshot result = job.snapshot();

    Remembered total;
    bool hasTotal = cache.get(path, total);
    auto children = cache.children(path);
    if (json) {
        std::string out = "{\"path\":";
        appendJsonString(out, path);
        out += ",\"status\":";
        out += result.status == ScanStatus::Done ? "\"done\"" : result.status == ScanStatus::Failed ? "\"failed\"" : "\"other\"";
        out += ",\"total\":";
        appendJsonNumber(out, hasTotal ? total.bytes : int64_t{-1});
        out += ",\"scanned\":";
        appendJsonNumber(out, static_cast<int64_t>(result.scanned));
        out += ",\"errors\":";
        appendJsonNumber(out, static_cast<int64_t>(result.errors));
        out += ",\"seconds\":";
        appendJsonNumber(out, seconds);
        out += ",\"cache\":";
        appendJsonString(out, cacheFile);
        out += ",\"children\":{";
        bool first = true;
        for (const auto& child : children) {
            if (!first) out.push_back(',');
            first = false;
            appendJsonString(out, child.first);
            out.push_back(':');
            appendJsonNumber(out, child.second.bytes);
        }
        out += "}}\n";
        write(out);
    } else {
        if (result.status == ScanStatus::Failed) {
            write(toUtf8(path + L": " + result.error) + "\n");
        } else {
            char line[512];
            std::snprintf(line, sizeof(line), "%lld bytes in %llu items, %llu unreadable, %.2f s, %zu subfolders\n",
                          hasTotal ? static_cast<long long>(total.bytes) : -1LL,
                          static_cast<unsigned long long>(result.scanned),
                          static_cast<unsigned long long>(result.errors), seconds, children.size());
            write(toUtf8(path) + ": " + line);
        }
    }
    if (temporaryCache) DeleteFileW(cacheFile.c_str());
    return result.status == ScanStatus::Done ? 0 : 1;
}
