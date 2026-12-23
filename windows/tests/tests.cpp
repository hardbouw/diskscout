// Unit tests for the scanner, cache, JSON, paths, settings and wording. A console program
// with no test framework: build.ps1 runs it after each build and stops on a failure.
//
// The file-system tests build a temporary folder tree with hard links, a junction, a
// symbolic link (when Windows allows one without administrator rights), a path longer
// than 260 characters, a compressed file, a sparse file and a folder that can't be read.

#include <windows.h>
#include <winioctl.h>

#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

#include "core/cache.h"
#include "core/fileio.h"
#include "core/format.h"
#include "core/json.h"
#include "core/listing.h"
#include "core/paths.h"
#include "core/scan.h"
#include "core/settings.h"
#include "core/winfs.h"

using namespace ds;

namespace {

int failures = 0;
int checks = 0;

void report(bool ok, const char* expression, const char* file, int line, const std::wstring& detail = L"") {
    ++checks;
    if (ok) return;
    ++failures;
    std::printf("FAILED %s:%d: %s", file, line, expression);
    if (!detail.empty()) std::printf("  [%s]", toUtf8(detail).c_str());
    std::printf("\n");
}

#define CHECK(condition) report((condition), #condition, __FILE__, __LINE__)
#define CHECK_EQ(actual, expected) \
    report((actual) == (expected), #actual " == " #expected, __FILE__, __LINE__, describe(actual) + L" vs " + describe(expected))

template <typename T>
std::wstring describe(const T& value) { return std::to_wstring(value); }
std::wstring describe(const std::wstring& value) { return L"\"" + value + L"\""; }
std::wstring describe(const wchar_t* value) { return L"\"" + std::wstring(value) + L"\""; }
std::wstring describe(const std::string& value) { return fromUtf8(value); }
std::wstring describe(bool value) { return value ? L"true" : L"false"; }

// --- Paths --------------------------------------------------------------------------------

void testPaths() {
    // Generated from Python's ntpath (the rules app.py uses for cache keys).
    struct Case { const wchar_t* path; bool root; const wchar_t* parent; const wchar_t* name; };
    const Case cases[] = {
        {L"C:\\", true, L"", L"C:\\"},
        {L"C:\\Users", false, L"C:\\", L"Users"},
        {L"C:\\Users\\me\\Documents", false, L"C:\\Users\\me", L"Documents"},
        {L"D:\\a b\\c.d", false, L"D:\\a b", L"c.d"},
        {L"C:\\Users\\me\\", false, L"C:\\Users\\me", L""},
        {L"\\\\server\\share\\", true, L"", L"\\\\server\\share\\"},
        {L"\\\\server\\share\\x", false, L"\\\\server\\share\\", L"x"},
        {L"\\\\server\\share\\x\\y", false, L"\\\\server\\share\\x", L"y"},
    };
    for (const auto& c : cases) {
        CHECK_EQ(isRoot(c.path), c.root);
        SplitPath split = splitPath(c.path);
        CHECK_EQ(split.parent, std::wstring(c.parent));
        CHECK_EQ(split.name, std::wstring(c.name));
    }
    struct Depth { const wchar_t* path; const wchar_t* base; int expected; };
    const Depth depths[] = {
        {L"C:\\Users\\me", L"C:\\Users", 1},
        {L"C:\\Users\\me\\a\\b", L"C:\\Users", 3},
        {L"C:\\Users", L"C:\\Users", 0},
        {L"C:\\Usersx", L"C:\\Users", -1},
        {L"C:\\Users\\me", L"C:\\", 2},
        {L"D:\\x", L"C:\\", -1},
    };
    for (const auto& d : depths) CHECK_EQ(relativeDepth(d.path, d.base), d.expected);

    CHECK_EQ(joinPath(L"C:\\", L"Users"), std::wstring(L"C:\\Users"));
    CHECK_EQ(joinPath(L"C:\\Users", L"me"), std::wstring(L"C:\\Users\\me"));
    CHECK_EQ(displayName(L"C:\\"), std::wstring(L"C:"));
    CHECK_EQ(displayName(L"C:\\Users\\me"), std::wstring(L"me"));
    auto chain = crumbs(L"C:\\Users\\me");
    CHECK_EQ(chain.size(), size_t{3});
    if (chain.size() == 3) {
        CHECK_EQ(chain[0].name, std::wstring(L"C:"));
        CHECK_EQ(chain[0].path, std::wstring(L"C:\\"));
        CHECK_EQ(chain[2].path, std::wstring(L"C:\\Users\\me"));
    }
    std::wstring normalized;
    CHECK(normalizePath(L"c:\\Users\\.\\me\\..\\me\\", normalized));
    CHECK_EQ(normalized, std::wstring(L"C:\\Users\\me"));
    CHECK(normalizePath(L"\"C:/Windows\"", normalized));
    CHECK_EQ(normalized, std::wstring(L"C:\\Windows"));
    CHECK(normalizePath(L"d:\\", normalized));
    CHECK_EQ(normalized, std::wstring(L"D:\\"));
    CHECK(!normalizePath(L"relative\\path", normalized));
    CHECK_EQ(extendedPath(L"C:\\x"), std::wstring(L"\\\\?\\C:\\x"));
    CHECK_EQ(extendedPath(L"\\\\server\\share\\x"), std::wstring(L"\\\\?\\UNC\\server\\share\\x"));
}

// --- JSON ---------------------------------------------------------------------------------

// What app.py writes (json.dumps with ensure_ascii, compact separators).
const char kPythonCache[] =
    R"({"version":1,"entries":{"C:\\Users\\me":{"Documents":[123456789,1731850000.5],"Bilder \u00e9\ud83d\ude00":[42,1731850001.25]}}})";

void testJson() {
    JsonValue root;
    CHECK(parseJson(kPythonCache, root));
    const JsonValue* entries = root.get(L"entries");
    CHECK(entries && entries->type == JsonValue::Type::Object);
    const JsonValue* me = entries ? entries->get(L"C:\\Users\\me") : nullptr;
    CHECK(me != nullptr);
    if (me) {
        const JsonValue* pictures = me->get(L"Bilder \u00e9\U0001F600");
        CHECK(pictures && pictures->array.size() == 2 && pictures->array[0].asInt64() == 42);
        const JsonValue* documents = me->get(L"Documents");
        CHECK(documents && documents->array[0].integral && documents->array[0].integer == 123456789);
        CHECK(documents && documents->array[1].number == 1731850000.5);
    }
    // Writing escapes everything outside ASCII, as Python does, and keeps lone surrogates.
    std::string out;
    appendJsonString(out, std::wstring(L"a\"b\\c\u00e9") + L'\xD800' + L"\n");
    CHECK_EQ(out, std::string("\"a\\\"b\\\\c\\u00e9\\ud800\\n\""));
    JsonValue back;
    CHECK(parseJson(out, back));
    CHECK_EQ(back.string, std::wstring(L"a\"b\\c\u00e9") + L'\xD800' + L"\n");
    // Raw UTF-8 (a hand-edited file) also reads.
    CHECK(parseJson("\"\xC3\xA9\xF0\x9F\x98\x80\"", back));
    CHECK_EQ(back.string, std::wstring(L"\u00e9\U0001F600"));
    std::string number;
    appendJsonNumber(number, 1731850000.5);
    CHECK_EQ(number, std::string("1731850000.5"));
    number.clear();
    appendJsonNumber(number, 1731850000.0);
    CHECK_EQ(number, std::string("1731850000.0"));
    for (const char* bad : {"", "{", "{\"a\":}", "[1,]", "\"\\x\"", "tru", "{\"a\":1} x"}) {
        CHECK(!parseJson(bad, back));
    }
    CHECK(parseJson(" { \"a\" : [ 1 , -2.5e3 , true , null ] } ", back));
    const JsonValue* a = back.get(L"a");
    CHECK(a && a->array.size() == 4 && a->array[1].number == -2500.0 && a->array[2].boolean);
}

// --- Cache --------------------------------------------------------------------------------

void testCache(const std::wstring& folder) {
    SizeCache cache(joinPath(folder, L"sizes.json"));
    double now = 1731850100.0;
    cache.loadFromText(kPythonCache, now);
    Remembered value;
    CHECK(cache.get(L"C:\\Users\\me\\Documents", value));
    CHECK_EQ(value.bytes, int64_t{123456789});
    CHECK_EQ(cache.children(L"C:\\Users\\me").size(), size_t{2});
    // Thirty days later both entries are forgotten.
    cache.loadFromText(kPythonCache, now + kCacheMaxAge + 10);
    CHECK_EQ(cache.entryCount(), size_t{0});
    // Garbage leaves the cache empty rather than failing.
    cache.loadFromText("{\"version\":2,\"entries\":{}}", now);
    CHECK_EQ(cache.entryCount(), size_t{0});

    cache.put(L"C:\\", 1000, now);
    cache.put(L"C:\\Users", 600, now);
    cache.put(L"C:\\Users\\me", 400, now);
    cache.adjustAncestors(L"C:\\Users\\me", -50);
    CHECK(cache.get(L"C:\\Users", value) && value.bytes == 550);
    CHECK(cache.get(L"C:\\", value) && value.bytes == 950);
    CHECK(cache.get(L"C:\\Users\\me", value) && value.bytes == 400);  // only ancestors change
    cache.adjustAncestors(L"C:\\Users\\me", -10000);
    CHECK(cache.get(L"C:\\", value) && value.bytes == 0);              // never below zero

    // Round trip through the file, including a name with a lone surrogate.
    std::wstring odd = std::wstring(L"C:\\Users\\odd") + L'\xDC00';
    cache.put(odd, 77, unixNow());
    cache.put(L"C:\\Users\\me", 401, unixNow());
    CHECK(cache.save());
    SizeCache reloaded(cache.file());
    reloaded.load();
    CHECK(reloaded.get(odd, value) && value.bytes == 77);
    CHECK(reloaded.get(L"C:\\Users\\me", value) && value.bytes == 401);
    std::string text;
    CHECK(readFile(cache.file(), text));
    bool ascii = true;
    for (char c : text) ascii = ascii && static_cast<unsigned char>(c) < 0x80;
    CHECK(ascii);
    cache.clear();
    reloaded.load();
    CHECK_EQ(reloaded.entryCount(), size_t{0});
}

// --- Scanning -----------------------------------------------------------------------------

struct Tree {
    std::wstring root;
    std::wstring outside;
    std::wstring locked;
    int64_t cluster = 4096;
    int64_t expected = 0;       // what a full scan of root should total
    int64_t d1Expected = 0;
    int64_t d2Expected = 0;
    bool symlinkMade = false;
};

int64_t allocationFor(const Tree& tree, int64_t size) { return (size + tree.cluster - 1) / tree.cluster * tree.cluster; }

bool writeFile(const std::wstring& path, int64_t size, char fill = 'x') {
    HANDLE file = CreateFileW(extendedPath(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    std::string block(65536, fill);
    int64_t left = size;
    bool ok = true;
    while (ok && left > 0) {
        DWORD chunk = static_cast<DWORD>(left < 65536 ? left : 65536);
        DWORD written = 0;
        ok = WriteFile(file, block.data(), chunk, &written, nullptr) && written == chunk;
        left -= chunk;
    }
    CloseHandle(file);
    return ok;
}

int run(const std::wstring& command) {
    std::fflush(stdout);
    return _wsystem((L"\"" + command + L" >nul 2>nul\"").c_str());
}

int64_t listedAllocation(const std::wstring& folder, const std::wstring& name) {
    int64_t found = -1;
    DWORD error = 0;
    forEachEntry(folder, [&](const RawEntry& e) {
        if (std::wstring(e.name, e.nameLength) == name) found = e.allocated;
    }, error);
    return found;
}

bool buildTree(Tree& tree, const std::wstring& base) {
    tree.root = joinPath(base, L"tree");
    tree.outside = joinPath(base, L"outside");
    DWORD sectorsPerCluster = 0, bytesPerSector = 0, freeClusters = 0, totalClusters = 0;
    if (GetDiskFreeSpaceW(volumeRoot(base).c_str(), &sectorsPerCluster, &bytesPerSector, &freeClusters, &totalClusters)) {
        tree.cluster = static_cast<int64_t>(sectorsPerCluster) * bytesPerSector;
    }
    auto dir = [](const std::wstring& path) { return CreateDirectoryW(extendedPath(path).c_str(), nullptr) != 0; };
    bool ok = dir(tree.root) && dir(tree.outside);
    std::wstring d1 = joinPath(tree.root, L"d1"), d2 = joinPath(d1, L"d2"), d3 = joinPath(d2, L"d3");
    ok = ok && dir(d1) && dir(d2) && dir(d3);
    ok = ok && writeFile(joinPath(tree.root, L"a.bin"), 10000);
    // Hard link: the same file twice, counted once.
    ok = ok && CreateHardLinkW(joinPath(tree.root, L"b.bin").c_str(), joinPath(tree.root, L"a.bin").c_str(), nullptr);
    ok = ok && writeFile(joinPath(d1, L"c.bin"), 50000);
    ok = ok && writeFile(joinPath(d2, L"e.bin"), 10000);
    ok = ok && writeFile(joinPath(d3, L"f.bin"), 10000);
    // Outside the tree, reached only through the junction and the symbolic link.
    ok = ok && writeFile(joinPath(tree.outside, L"big.bin"), 1000000);
    if (!ok) return false;
    if (run(L"mklink /J \"" + joinPath(tree.root, L"junction") + L"\" \"" + tree.outside + L"\"") != 0) return false;
    tree.symlinkMade = CreateSymbolicLinkW(joinPath(tree.root, L"symlink").c_str(), tree.outside.c_str(),
                                           SYMBOLIC_LINK_FLAG_DIRECTORY | 0x2 /* ALLOW_UNPRIVILEGED_CREATE */) != 0;

    // A path longer than MAX_PATH.
    std::wstring deep = joinPath(tree.root, L"long");
    ok = dir(deep);
    while (ok && deep.size() < 320) {
        deep = joinPath(deep, L"a-rather-long-folder-name-to-pass-260-characters");
        ok = dir(deep);
    }
    ok = ok && writeFile(joinPath(deep, L"g.bin"), 10000);
    if (!ok) return false;

    // Sparse: 100 MB long, almost nothing allocated.
    std::wstring sparse = joinPath(tree.root, L"sparse.bin");
    HANDLE file = CreateFileW(extendedPath(sparse).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD returned = 0;
    DeviceIoControl(file, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &returned, nullptr);
    LARGE_INTEGER length;
    length.QuadPart = 100LL * 1024 * 1024;
    SetFilePointerEx(file, length, nullptr, FILE_BEGIN);
    SetEndOfFile(file);
    CloseHandle(file);

    // Compressed: 1 MB of one letter shrinks a lot.
    std::wstring compressed = joinPath(tree.root, L"compressed.bin");
    if (!writeFile(compressed, 1024 * 1024)) return false;
    run(L"compact /c \"" + compressed + L"\"");

    // A folder that can't be listed: deny "list folder" to Everyone.
    tree.locked = joinPath(tree.root, L"locked");
    if (!dir(tree.locked) || !writeFile(joinPath(tree.locked, L"h.bin"), 10000)) return false;
    if (run(L"icacls \"" + tree.locked + L"\" /deny *S-1-1-0:(RD)") != 0) return false;

    int64_t sparseAllocated = listedAllocation(tree.root, L"sparse.bin");
    int64_t compressedAllocated = listedAllocation(tree.root, L"compressed.bin");
    CHECK(sparseAllocated >= 0 && sparseAllocated < 1024 * 1024);
    CHECK(compressedAllocated >= 0 && compressedAllocated < 1024 * 1024);

    int64_t ten = allocationFor(tree, 10000);
    tree.d2Expected = ten + ten;  // e.bin + d3/f.bin
    tree.d1Expected = allocationFor(tree, 50000) + tree.d2Expected;
    tree.expected = ten /* a.bin and its hard link b.bin */ + tree.d1Expected + ten /* long/.../g.bin */ +
                    sparseAllocated + compressedAllocated;
    return true;
}

void removeTree(const Tree& tree, const std::wstring& base) {
    if (!tree.locked.empty()) run(L"icacls \"" + tree.locked + L"\" /remove:d *S-1-1-0");
    // rd doesn't follow junctions or symbolic links; it removes them.
    run(L"rd /s /q \"" + extendedPath(base) + L"\"");
}

void testListing(const Tree& tree) {
    SizeCache cache(L"");
    std::vector<Entry> entries;
    DWORD error = 0;
    CHECK(listDirectory(tree.root, cache, entries, error));
    std::set<std::wstring> names;
    for (const auto& e : entries) {
        names.insert(e.name);
        if (e.name == L"junction" || e.name == L"symlink") CHECK(e.kind == EntryKind::Link);
        if (e.name == L"d1") CHECK(e.kind == EntryKind::Folder && !e.hasBytes);
        if (e.name == L"a.bin") CHECK(e.kind == EntryKind::File && e.bytes == allocationFor(tree, 10000));
        if (e.name == L"a.bin") CHECK(e.modified > 1700000000.0 && e.modified < unixNow() + 60);
    }
    CHECK(names.count(L"junction") == 1 && names.count(L"b.bin") == 1 && names.count(L"locked") == 1);
    // The fallback listing finds the same names.
    std::set<std::wstring> fallbackNames;
    CHECK(forEachEntryFallback(tree.root, [&](const RawEntry& e) {
        fallbackNames.insert(std::wstring(e.name, e.nameLength));
        if (std::wstring(e.name, e.nameLength) == L"junction") CHECK(isLink(e.attributes, e.reparseTag));
    }, error));
    CHECK(fallbackNames == names);
    // A folder that can't be read reports why.
    CHECK(!listDirectory(tree.locked, cache, entries, error));
    CHECK_EQ(error, static_cast<unsigned long>(ERROR_ACCESS_DENIED));
    DWORD attributes = 0, tag = 0;
    CHECK(itemInfo(joinPath(tree.root, L"junction"), attributes, tag, error) && isLink(attributes, tag));
    CHECK(itemInfo(tree.root, attributes, tag, error) && !isLink(attributes, tag));
}

ScanSnapshot scan(SizeCache& cache, const std::wstring& path, int depth, bool force) {
    ScanJob job(path, depth, force);
    job.run(cache);
    return job.snapshot();
}

void testScan(const Tree& tree, const std::wstring& base) {
    CHECK(hasUniqueFileIds(tree.root));
    SizeCache cache(joinPath(base, L"scan-sizes.json"));
    ScanSnapshot result = scan(cache, tree.root, 2, true);
    CHECK(result.status == ScanStatus::Done);
    CHECK_EQ(result.errors, uint64_t{1});  // the locked folder
    CHECK(result.current.empty());
    Remembered value;
    CHECK(cache.get(tree.root, value));
    CHECK_EQ(value.bytes, tree.expected);
    CHECK(cache.get(joinPath(tree.root, L"d1"), value) && value.bytes == tree.d1Expected);
    std::wstring d2 = joinPath(joinPath(tree.root, L"d1"), L"d2");
    CHECK(cache.get(d2, value) && value.bytes == tree.d2Expected);
    CHECK(!cache.get(joinPath(d2, L"d3"), value));  // below the depth: not remembered
    CHECK(!cache.get(joinPath(tree.root, L"junction"), value));
    // The scan saved the cache.
    SizeCache saved(cache.file());
    saved.load();
    CHECK(saved.get(tree.root, value) && value.bytes == tree.expected);

    // Automatic scans reuse recent subfolder totals; forced ones don't.
    cache.put(joinPath(tree.root, L"d1"), 999, unixNow());
    result = scan(cache, tree.root, 2, false);
    CHECK(cache.get(tree.root, value) && value.bytes == tree.expected - tree.d1Expected + 999);
    cache.put(joinPath(tree.root, L"d1"), 999, unixNow() - kReuseSeconds - 5);
    scan(cache, tree.root, 2, false);
    CHECK(cache.get(tree.root, value) && value.bytes == tree.expected);

    // Rescanning a subfolder adjusts the remembered totals above it.
    cache.put(joinPath(tree.root, L"d1"), 5, unixNow());
    cache.put(tree.root, 100, unixNow());
    scan(cache, joinPath(tree.root, L"d1"), 2, true);
    CHECK(cache.get(tree.root, value) && value.bytes == 100 + tree.d1Expected - 5);

    // Cancelled before it starts.
    ScanJob cancelled(tree.root, 2, true);
    cancelled.cancel();
    cancelled.run(cache);
    CHECK(cancelled.snapshot().status == ScanStatus::Cancelled);

    // A folder that doesn't exist fails with Windows' message.
    result = scan(cache, joinPath(tree.root, L"missing"), 2, true);
    CHECK(result.status == ScanStatus::Failed && !result.error.empty());

    // On a thread, as the app runs it.
    auto shared = std::make_shared<SizeCache>(joinPath(base, L"thread-sizes.json"));
    auto job = std::make_shared<ScanJob>(tree.root, 3, true);
    CHECK(ScanJob::start(job, shared));
    CHECK(job->wait(60000));
    CHECK(job->snapshot().status == ScanStatus::Done);
    CHECK(shared->get(tree.root, value) && value.bytes == tree.expected);

    ScanSnapshot snapshot;
    snapshot.path = L"C:\\Users";
    snapshot.depth = 3;
    CHECK(snapshot.covers(L"C:\\Users"));
    CHECK(snapshot.covers(L"C:\\Users\\me\\a"));
    CHECK(!snapshot.covers(L"C:\\Users\\me\\a\\b"));
    CHECK(!snapshot.covers(L"C:\\Windows"));
}

// --- Wording and settings -----------------------------------------------------------------

Entry folder(const std::wstring& name, bool sized, int64_t bytes, double at) {
    Entry e;
    e.name = name;
    e.path = joinPath(L"C:\\Users\\me", name);
    e.kind = EntryKind::Folder;
    e.hasBytes = e.hasSizedAt = sized;
    e.bytes = bytes;
    e.sizedAt = at;
    return e;
}

void testWording() {
    CHECK_EQ(formatAge(1000.0, 1030.0), std::wstring(L"just now"));
    CHECK_EQ(formatAge(0.0, 5.0 * 60.0), std::wstring(L"5 min ago"));
    CHECK_EQ(formatAge(0.0, 3.0 * 3600.0), std::wstring(L"3 h ago"));
    CHECK_EQ(formatAge(0.0, 24.0 * 3600.0), std::wstring(L"1 day ago"));
    CHECK_EQ(formatAge(0.0, 72.0 * 3600.0), std::wstring(L"3 days ago"));
    CHECK_EQ(groupDigits(1234567), std::wstring(L"1,234,567"));
    CHECK_EQ(groupDigits(999), std::wstring(L"999"));
    CHECK_EQ(plural(1, L"item"), std::wstring(L"1 item"));
    CHECK(formatBytes(1536).find(L"KB") != std::wstring::npos);
    CHECK(formatBytes(12345678901LL).find(L"GB") != std::wstring::npos);
    CHECK(!formatModified(1731850000.0).empty());

    std::vector<Entry> entries{folder(L"a", false, 0, 0), folder(L"b", true, 10, 0.0)};
    ScanSnapshot job;
    job.path = L"C:\\Users\\me";
    job.depth = 3;
    job.status = ScanStatus::Scanning;
    job.scanned = 12345;
    job.errors = 2;
    job.current = L"C:\\Users\\me\\a";
    FolderState state{L"C:\\Users\\me", &entries, &job, true, 600.0};
    CHECK_EQ(state.statusText(), std::wstring(L"Calculating folder sizes · a · 12,345 items checked…"));
    CHECK_EQ(state.sizeLabel(entries[0]), std::wstring(L"Scanning…"));

    ScanSnapshot elsewhere = job;
    elsewhere.path = L"C:\\Windows";
    elsewhere.current.clear();
    state.job = &elsewhere;
    CHECK_EQ(state.statusText(), std::wstring(L"Calculating sizes in Windows in the background · 12,345 items checked…"));
    CHECK_EQ(state.sizeLabel(entries[0]), std::wstring(L"Not calculated"));

    ScanSnapshot done = job;
    done.status = ScanStatus::Done;
    done.current.clear();
    state.job = &done;
    CHECK_EQ(state.statusText(),
             std::wstring(L"Some folder sizes are missing. Others calculated 10 min ago. 2 items Windows couldn't read."));
    CHECK(state.showsAccessHint(false));

    std::vector<Entry> unsized{folder(L"a", false, 0, 0)};
    FolderState idle{L"C:\\Users\\me", &unsized, nullptr, false, 600.0};
    CHECK_EQ(idle.statusText(), std::wstring(L"Folder sizes aren't calculated yet."));
    idle.autoCalculate = true;
    CHECK_EQ(idle.statusText(), std::wstring(L""));

    std::vector<Entry> sized{folder(L"b", true, 10, 0.0)};
    FolderState complete{L"C:\\Users\\me", &sized, nullptr, true, 600.0};
    CHECK_EQ(complete.statusText(), std::wstring(L"Folder sizes calculated 10 min ago."));

    ScanSnapshot failed = job;
    failed.status = ScanStatus::Failed;
    failed.error = L"Access is denied.";
    complete.job = &failed;
    CHECK_EQ(complete.statusText(), std::wstring(L"Access is denied."));
}

void testSettings(const std::wstring& base) {
    std::wstring file = joinPath(base, L"settings.json");
    CHECK(Settings::loadFrom(file) == Settings{});
    Settings saved;
    saved.autoCalculate = false;
    saved.depth = 5;
    saved.lastPath = L"C:\\Users\\me\\Bilder \u00e9";
    saved.sortColumn = SortColumn::Name;
    saved.sortAscending = true;
    saved.sidebarWidth = 300;
    saved.hasWindow = true;
    saved.windowLeft = -1200;
    saved.windowTop = 40;
    saved.windowWidth = 1000;
    saved.windowHeight = 650;
    saved.maximized = true;
    CHECK(saved.saveTo(file));
    CHECK(Settings::loadFrom(file) == saved);
    Settings bad = Settings::fromText(R"({"depth": 40, "autoCalculate": "yes", "sortColumn": 9})");
    CHECK(bad == Settings{});
}

}  // namespace

int wmain() {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    wchar_t temp[MAX_PATH + 1];
    GetTempPathW(MAX_PATH + 1, temp);
    wchar_t longTemp[32768];
    if (!GetLongPathNameW(temp, longTemp, 32768)) wcscpy_s(longTemp, temp);
    std::wstring base;
    normalizePath(longTemp, base);
    base = joinPath(base, L"DiskScoutTests-" + std::to_wstring(GetCurrentProcessId()));
    CreateDirectoryW(base.c_str(), nullptr);

    testPaths();
    testJson();
    testCache(base);
    testWording();
    testSettings(base);

    Tree tree;
    if (buildTree(tree, base)) {
        testListing(tree);
        testScan(tree, base);
        if (!tree.symlinkMade) std::printf("note: symbolic link not created (needs Developer Mode); junction tested instead\n");
    } else {
        report(false, "building the test folder tree", __FILE__, __LINE__, errorMessage(GetLastError()));
    }
    removeTree(tree, base);

    std::printf("%s%s: %d checks, %d failed\n", isWow64() ? "(32-bit on 64-bit Windows) " : "",
                failures ? "TESTS FAILED" : "Tests passed", checks, failures);
    return failures ? 1 : 0;
}
