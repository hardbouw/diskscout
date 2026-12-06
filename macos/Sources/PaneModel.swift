import AppKit
import Darwin
import Foundation

enum EntryKind: Int {
    case folder, file, link, other, unknown
}

struct Entry: Identifiable, Equatable {
    var id: String { path }
    let name: String
    let path: String
    let kind: EntryKind
    var bytes: Int64?
    var sizedAt: Double?
    let modified: Date?
    let error: String?

    var sortBytes: Int64 { bytes ?? -1 }
    var sortModified: Double { modified?.timeIntervalSince1970 ?? 0 }
    var sortName: String { name.lowercased() }
}

struct Location: Identifiable, Hashable {
    var id: String { path }
    let name: String
    let path: String
    let symbol: String
}

struct VolumeInfo: Equatable {
    let total: Int64
    let available: Int64
}

func formatBytes(_ bytes: Int64?) -> String {
    guard let bytes else { return "—" }
    return ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file)
}

func formatAge(_ seconds: Double) -> String {
    let elapsed = max(0, Date().timeIntervalSince1970 - seconds)
    if elapsed < 60 { return "just now" }
    let minutes = Int((elapsed / 60).rounded())
    if minutes < 60 { return "\(minutes) min ago" }
    let hours = Int((Double(minutes) / 60).rounded())
    if hours < 24 { return "\(hours) h ago" }
    let days = Int((Double(hours) / 24).rounded())
    return "\(days) day\(days == 1 ? "" : "s") ago"
}

func displayName(_ path: String) -> String {
    path == "/" ? "Computer" : (path as NSString).lastPathComponent
}

/// Lists a folder without following symbolic links, filling in remembered folder sizes.
func listDirectory(_ path: String, cache: SizeCache) throws -> [Entry] {
    let remembered = cache.children(of: path)
    var entries: [Entry] = []
    let readable = forEachItem(in: path) { name, info in
        let child = joinPath(path, name)
        guard let info else {
            entries.append(Entry(name: name, path: child, kind: .unknown, bytes: nil, sizedAt: nil,
                                 modified: nil, error: errnoMessage()))
            return
        }
        let modified = Date(timeIntervalSince1970: Double(info.st_mtimespec.tv_sec))
        var kind = EntryKind.other
        var bytes: Int64? = diskBytes(info)
        var sizedAt: Double?
        switch info.st_mode & S_IFMT {
        case S_IFLNK: kind = .link
        case S_IFDIR:
            kind = .folder
            bytes = remembered[name]?.bytes
            sizedAt = remembered[name]?.at
        case S_IFREG: kind = .file
        default: kind = .other
        }
        entries.append(Entry(name: name, path: child, kind: kind, bytes: bytes, sizedAt: sizedAt,
                             modified: modified, error: nil))
    }
    if !readable {
        let code = errno
        if code == EACCES || code == EPERM {
            throw ScoutError.message("macOS didn't allow Disk Scout to open this folder. "
                + "You can allow it in System Settings › Privacy & Security › Full Disk Access.")
        }
        throw ScoutError.message(errnoMessage(code))
    }
    return entries
}

enum ScoutError: LocalizedError {
    case message(String)
    var errorDescription: String? {
        switch self { case .message(let text): return text }
    }
}

/// Settings shared by both panes.
@MainActor
final class ScoutSettings: ObservableObject {
    static let maxDepth = 6

    @Published var autoCalculate: Bool {
        didSet {
            UserDefaults.standard.set(autoCalculate, forKey: "autoCalculate")
            if autoCalculate { onAutoCalculateOn?() }
        }
    }
    @Published var depth: Int {
        didSet { UserDefaults.standard.set(depth, forKey: "depth") }
    }
    var onAutoCalculateOn: (() -> Void)?

    init() {
        let defaults = UserDefaults.standard
        autoCalculate = defaults.object(forKey: "autoCalculate") as? Bool ?? true
        let savedDepth = defaults.integer(forKey: "depth")
        depth = (1...Self.maxDepth).contains(savedDepth) ? savedDepth : 3
    }
}

enum PaneSide: String {
    case left, right
    var other: PaneSide { self == .left ? .right : .left }
}

/// One folder listing: its navigation history, entries, selection and size calculation.
@MainActor
final class PaneModel: ObservableObject {
    @Published private(set) var path = ""
    @Published private(set) var entries: [Entry] = []
    @Published private(set) var total: (bytes: Int64, at: Double)?
    @Published private(set) var volume: VolumeInfo?
    @Published private(set) var loading = false
    @Published private(set) var loadError: String?
    @Published private(set) var job: ScanSnapshot?
    @Published private(set) var canGoBack = false
    @Published private(set) var canGoForward = false
    @Published var selection = Set<Entry.ID>()
    /// Shows names starting with "." (on by default: hidden folders often hold a lot of data).
    @Published var showHidden: Bool {
        didSet {
            UserDefaults.standard.set(showHidden, forKey: "showHidden.\(side.rawValue)")
            refresh()
        }
    }
    /// Set when Disk Scout selects items itself (new copies, a renamed item), so that
    /// doesn't make this pane the active one.
    var selectionChangedByApp = false

    let side: PaneSide
    let settings: ScoutSettings
    let cache = SizeCache.shared
    /// Called when this pane's size calculation ends, so the other pane can show the new sizes.
    var onJobFinished: (() -> Void)?

    private var backStack: [String] = []
    private var forwardStack: [String] = []
    private var currentJob: ScanJob?
    private var pollTimer: Timer?
    private var autoTriedFor: String?
    private var browseToken = 0
    private let scanQueue: DispatchQueue
    private var watcher: DispatchSourceFileSystemObject?
    private var watchedPath: String?
    private var refreshPending = false

    private var lastPathKey: String { side == .left ? "lastPath" : "lastPathRight" }

    init(side: PaneSide, settings: ScoutSettings, fallback: String) {
        self.side = side
        self.settings = settings
        scanQueue = DispatchQueue(label: "diskscout.scan.\(side.rawValue)", qos: .utility)
        showHidden = UserDefaults.standard.object(forKey: "showHidden.\(side.rawValue)") as? Bool ?? true
        let last = UserDefaults.standard.string(forKey: side == .left ? "lastPath" : "lastPathRight")
        var isDirectory: ObjCBool = false
        if let last, FileManager.default.fileExists(atPath: last, isDirectory: &isDirectory), isDirectory.boolValue {
            open(last, record: false)
        } else {
            open(fallback, record: false)
        }
    }

    // MARK: Derived state

    var folderEntries: [Entry] { entries.filter { $0.kind == .folder } }
    var hasMissingSizes: Bool { folderEntries.contains { $0.bytes == nil } }
    var jobIsActive: Bool { job?.isActive ?? false }
    var jobCoversHere: Bool { (job?.isActive ?? false) && (job?.covers(path) ?? false) }
    /// Selects items without making this pane active.
    func select(_ paths: Set<Entry.ID>) {
        guard paths != selection else { return }
        selectionChangedByApp = true
        selection = paths
    }

    /// Selected paths, in listing order.
    var selectedPaths: [String] { entries.filter { selection.contains($0.id) }.map(\.path) }

    func sizeLabel(for entry: Entry) -> String {
        if entry.kind == .folder && entry.bytes == nil {
            if jobCoversHere { return job?.current == entry.path ? "Scanning…" : "Waiting…" }
            return "Not calculated"
        }
        if entry.error != nil && entry.bytes == nil { return "Unavailable" }
        return formatBytes(entry.bytes)
    }

    var statusText: String {
        if let job, job.isActive {
            let checked = "\(job.scanned.formatted()) items checked"
            if job.covers(path) {
                if job.status == .queued { return "Starting folder size calculation…" }
                let current = job.current.map { " · \(displayName($0))" } ?? ""
                return "Calculating folder sizes\(current) · \(checked)…"
            }
            return "Calculating sizes in \(displayName(job.path)) in the background · \(checked)…"
        }
        if let job, job.path == path, case .failed(let message) = job.status { return message }
        let times = folderEntries.compactMap(\.sizedAt)
        guard let oldest = times.min() else {
            return !folderEntries.isEmpty && !settings.autoCalculate ? "Folder sizes aren't calculated yet." : ""
        }
        var text = hasMissingSizes
            ? "Some folder sizes are missing. Others calculated \(formatAge(oldest))."
            : "Folder sizes calculated \(formatAge(oldest))."
        if let job, job.path == path, job.status == .done, job.errors > 0 {
            text += " \(job.errors.formatted()) item\(job.errors == 1 ? "" : "s") macOS couldn't read."
        }
        return text
    }

    var showsAccessHint: Bool {
        loadError != nil || ((job?.path == path || job?.covers(path) == true) && (job?.errors ?? 0) > 0)
    }

    // MARK: Navigation

    func open(_ target: String, record: Bool = true) {
        if record && !path.isEmpty && target != path {
            backStack.append(path)
            forwardStack.removeAll()
        }
        updateHistoryFlags()
        if target != path {
            // Never show (or let the user copy) the previous folder's items under the new name.
            selection.removeAll()
            entries = []
            total = nil
        }
        path = target
        autoTriedFor = nil
        load()
    }

    /// Lists the folder again without touching history or the auto-calculate state,
    /// for example after a file operation or a change made in Finder.
    func refresh() { load() }

    private func load() {
        browseToken += 1
        let token = browseToken
        let target = path
        let cache = self.cache
        let includeHidden = showHidden
        loading = true
        loadError = nil
        Task.detached(priority: .userInitiated) {
            let result = Result {
                try listDirectory(target, cache: cache).filter { includeHidden || !$0.name.hasPrefix(".") }
            }
            let volume = Self.volumeInfo(for: target)
            let total = cache.get(target)
            await MainActor.run {
                guard token == self.browseToken else { return }
                self.loading = false
                self.volume = volume
                self.total = total
                switch result {
                case .success(let list):
                    self.entries = list
                    let present = Set(list.map(\.id))
                    if !self.selection.isSubset(of: present) { self.select(self.selection.intersection(present)) }
                    UserDefaults.standard.set(target, forKey: self.lastPathKey)
                    self.watch(target)
                case .failure(let error):
                    self.entries = []
                    self.selection.removeAll()
                    self.loadError = error.localizedDescription
                    self.stopWatching()
                }
                self.refreshJob()
                if self.jobIsActive { self.startPolling() } else { self.maybeAutoScan() }
            }
        }
    }

    func goBack() {
        guard let target = backStack.popLast() else { return }
        forwardStack.append(path)
        open(target, record: false)
    }

    func goForward() {
        guard let target = forwardStack.popLast() else { return }
        backStack.append(path)
        open(target, record: false)
    }

    func goUp() {
        if let parent = parentPath(path) { open(parent) }
    }

    func reload() { open(path, record: false) }

    private func updateHistoryFlags() {
        canGoBack = !backStack.isEmpty
        canGoForward = !forwardStack.isEmpty
    }

    nonisolated static func volumeInfo(for path: String) -> VolumeInfo? {
        let keys: Set<URLResourceKey> = [.volumeTotalCapacityKey, .volumeAvailableCapacityForImportantUsageKey]
        guard let values = try? URL(fileURLWithPath: path).resourceValues(forKeys: keys),
              let total = values.volumeTotalCapacity, total > 0
        else { return nil }
        let available = values.volumeAvailableCapacityForImportantUsage ?? 0
        return VolumeInfo(total: Int64(total), available: available)
    }

    // MARK: Watching for changes

    /// Relists the folder shortly after anything in it is added, removed or renamed,
    /// whether by Disk Scout, Finder or another app.
    private func watch(_ target: String) {
        guard watchedPath != target else { return }
        stopWatching()
        let descriptor = Darwin.open(target, O_EVTONLY)
        guard descriptor >= 0 else { return }
        let source = DispatchSource.makeFileSystemObjectSource(
            fileDescriptor: descriptor, eventMask: [.write, .delete, .rename, .link], queue: .main)
        source.setEventHandler { [weak self] in
            MainActor.assumeIsolated {
                guard let self else { return }
                // The folder itself was moved or deleted: watch it afresh on the next listing.
                if source.data.contains(.delete) || source.data.contains(.rename) { self.stopWatching() }
                self.scheduleRefresh()
            }
        }
        source.setCancelHandler { close(descriptor) }
        source.resume()
        watcher = source
        watchedPath = target
    }

    private func stopWatching() {
        watcher?.cancel()
        watcher = nil
        watchedPath = nil
    }

    private func scheduleRefresh() {
        guard !refreshPending else { return }
        refreshPending = true
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.4) { [weak self] in
            MainActor.assumeIsolated {
                guard let self else { return }
                self.refreshPending = false
                self.refresh()
            }
        }
    }

    // MARK: Scanning

    func scanButtonAction() {
        if jobCoversHere { cancelScan() } else { startScan(force: !hasMissingSizes) }
    }

    func startScan(force: Bool, at target: String? = nil) {
        let target = target ?? path
        if let currentJob, currentJob.snapshot.isActive, !force, currentJob.snapshot.covers(target) {
            startPolling()
            return
        }
        currentJob?.cancel()
        let job = ScanJob(path: target, depth: settings.depth, force: force)
        currentJob = job
        let cache = self.cache
        scanQueue.async { job.run(cache: cache) }
        refreshJob()
        startPolling()
    }

    func cancelScan() {
        currentJob?.cancel()
        refreshJob()
    }

    func autoCalculateTurnedOn() {
        autoTriedFor = nil
        maybeAutoScan()
    }

    private func maybeAutoScan() {
        guard settings.autoCalculate, !loading, loadError == nil, !jobIsActive,
              autoTriedFor != path, hasMissingSizes else { return }
        autoTriedFor = path
        startScan(force: false)
    }

    private func startPolling() {
        guard pollTimer == nil else { return }
        pollTimer = Timer.scheduledTimer(withTimeInterval: 0.4, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.poll() }
        }
    }

    private func refreshJob() {
        job = currentJob?.snapshot
    }

    private func poll() {
        let wasCovering = jobCoversHere
        refreshJob()
        applyRememberedSizes()
        if !jobIsActive {
            pollTimer?.invalidate()
            pollTimer = nil
            onJobFinished?()
            // A scan of another folder just finished; now it's this folder's turn.
            if !wasCovering { maybeAutoScan() }
        }
    }

    /// Shows sizes that a calculation (in this pane or the other one) has just remembered.
    func applyRememberedSizes() {
        guard !loading else { return }
        let remembered = cache.children(of: path)
        var changed = false
        var updated = entries
        for index in updated.indices where updated[index].kind == .folder {
            if let known = remembered[updated[index].name],
               known.bytes != updated[index].bytes || known.at != updated[index].sizedAt {
                updated[index].bytes = known.bytes
                updated[index].sizedAt = known.at
                changed = true
            }
        }
        if changed { entries = updated }
        let newTotal = cache.get(path)
        if newTotal?.bytes != total?.bytes || newTotal?.at != total?.at { total = newTotal }
    }

    func shutdown() {
        currentJob?.cancel()
        stopWatching()
    }
}

/// Finder icons, shared by both panes.
@MainActor
enum IconCache {
    private static var icons: [String: NSImage] = [:]

    static func icon(for path: String) -> NSImage {
        if let cached = icons[path] { return cached }
        let image = NSWorkspace.shared.icon(forFile: path)
        image.size = NSSize(width: 16, height: 16)
        icons[path] = image
        return image
    }

    static func forget(_ path: String) {
        icons[path] = nil
    }
}
