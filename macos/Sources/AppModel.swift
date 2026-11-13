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

@MainActor
final class AppModel: ObservableObject {
    @Published private(set) var path = ""
    @Published private(set) var entries: [Entry] = []
    @Published private(set) var total: (bytes: Int64, at: Double)?
    @Published private(set) var volume: VolumeInfo?
    @Published private(set) var loading = false
    @Published private(set) var loadError: String?
    @Published private(set) var job: ScanSnapshot?
    @Published private(set) var canGoBack = false
    @Published private(set) var canGoForward = false
    @Published private(set) var volumes: [Location] = []
    @Published var autoCalculate: Bool {
        didSet {
            UserDefaults.standard.set(autoCalculate, forKey: "autoCalculate")
            if autoCalculate { autoTriedFor = nil; maybeAutoScan() }
        }
    }
    @Published var depth: Int {
        didSet { UserDefaults.standard.set(depth, forKey: "depth") }
    }

    static let maxDepth = 6
    let home = FileManager.default.homeDirectoryForCurrentUser.path
    let cache = SizeCache.shared

    private var backStack: [String] = []
    private var forwardStack: [String] = []
    private var currentJob: ScanJob?
    private var pollTimer: Timer?
    private var autoTriedFor: String?
    private var browseToken = 0
    private let scanQueue = DispatchQueue(label: "diskscout.scan", qos: .utility)
    private var iconCache: [String: NSImage] = [:]

    init() {
        let defaults = UserDefaults.standard
        autoCalculate = defaults.object(forKey: "autoCalculate") as? Bool ?? true
        let savedDepth = defaults.integer(forKey: "depth")
        depth = (1...Self.maxDepth).contains(savedDepth) ? savedDepth : 3
        cache.load()
        refreshVolumes()
        let workspace = NSWorkspace.shared.notificationCenter
        for name in [NSWorkspace.didMountNotification, NSWorkspace.didUnmountNotification] {
            workspace.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.refreshVolumes() }
            }
        }
        let last = defaults.string(forKey: "lastPath")
        var isDirectory: ObjCBool = false
        if let last, FileManager.default.fileExists(atPath: last, isDirectory: &isDirectory), isDirectory.boolValue {
            open(last, record: false)
        } else {
            open(home, record: false)
        }
    }

    var locations: [Location] {
        [Location(name: "Home", path: home, symbol: "house"),
         Location(name: "Computer", path: "/", symbol: "desktopcomputer")]
    }

    // MARK: Derived state

    var folderEntries: [Entry] { entries.filter { $0.kind == .folder } }
    var hasMissingSizes: Bool { folderEntries.contains { $0.bytes == nil } }
    var jobIsActive: Bool { job?.isActive ?? false }
    var jobCoversHere: Bool { (job?.isActive ?? false) && (job?.covers(path) ?? false) }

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
            return !folderEntries.isEmpty && !autoCalculate ? "Folder sizes aren't calculated yet." : ""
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
        browseToken += 1
        let token = browseToken
        let cache = self.cache
        loading = true
        loadError = nil
        path = target
        autoTriedFor = nil
        Task.detached(priority: .userInitiated) {
            let result = Result { try listDirectory(target, cache: cache) }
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
                    UserDefaults.standard.set(target, forKey: "lastPath")
                case .failure(let error):
                    self.entries = []
                    self.loadError = error.localizedDescription
                }
                self.refreshJob()
                if self.jobIsActive { self.startPolling() } else { self.maybeAutoScan() }
            }
        }
    }

    func openEntry(_ entry: Entry) {
        if entry.kind == .folder {
            open(entry.path)
        } else {
            NSWorkspace.shared.open(URL(fileURLWithPath: entry.path))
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

    func refreshVolumes() {
        let urls = FileManager.default.mountedVolumeURLs(
            includingResourceValuesForKeys: [.volumeNameKey], options: [.skipHiddenVolumes]) ?? []
        volumes = urls.filter { $0.path != "/" }.map { url in
            let name = (try? url.resourceValues(forKeys: [.volumeNameKey]).volumeName) ?? url.lastPathComponent
            return Location(name: name, path: url.path, symbol: "externaldrive")
        }
    }

    nonisolated static func volumeInfo(for path: String) -> VolumeInfo? {
        let keys: Set<URLResourceKey> = [.volumeTotalCapacityKey, .volumeAvailableCapacityForImportantUsageKey]
        guard let values = try? URL(fileURLWithPath: path).resourceValues(forKeys: keys),
              let total = values.volumeTotalCapacity, total > 0
        else { return nil }
        let available = values.volumeAvailableCapacityForImportantUsage ?? 0
        return VolumeInfo(total: Int64(total), available: available)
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
        let job = ScanJob(path: target, depth: depth, force: force)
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

    private func maybeAutoScan() {
        guard autoCalculate, !loading, loadError == nil, !jobIsActive,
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
            // A scan of another folder just finished; now it's this folder's turn.
            if !wasCovering { maybeAutoScan() }
        }
    }

    private func applyRememberedSizes() {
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

    // MARK: Helpers for views

    func icon(for entry: Entry) -> NSImage {
        if let cached = iconCache[entry.path] { return cached }
        let image = NSWorkspace.shared.icon(forFile: entry.path)
        image.size = NSSize(width: 16, height: 16)
        iconCache[entry.path] = image
        return image
    }

    func revealInFinder(_ paths: [String]) {
        NSWorkspace.shared.activateFileViewerSelecting(paths.map { URL(fileURLWithPath: $0) })
    }

    func copyPaths(_ paths: [String]) {
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(paths.joined(separator: "\n"), forType: .string)
    }

    func openFullDiskAccessSettings() {
        if let url = URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_AllFiles") {
            NSWorkspace.shared.open(url)
        }
    }

    func shutdown() {
        currentJob?.cancel()
        cache.save()
    }
}
