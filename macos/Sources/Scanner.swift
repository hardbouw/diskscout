import Darwin
import Foundation

/// macOS shows the Data volume through firmlinks such as /Users and /Applications.
/// Walking it as well would count the same bytes twice.
let firmlinkedDataVolume = "/System/Volumes/Data"
/// Automatic scans reuse subfolder totals newer than this.
let reuseSeconds: Double = 15 * 60
/// Remembered sizes older than this are forgotten.
let cacheMaxAge: Double = 30 * 24 * 3600

func joinPath(_ parent: String, _ name: String) -> String {
    parent == "/" ? "/" + name : parent + "/" + name
}

func splitPath(_ path: String) -> (parent: String, name: String) {
    if path == "/" { return ("", "/") }
    let ns = path as NSString
    return (ns.deletingLastPathComponent, ns.lastPathComponent)
}

func parentPath(_ path: String) -> String? {
    path == "/" ? nil : (path as NSString).deletingLastPathComponent
}

/// How many levels `path` sits below `base`, or nil when it is outside it.
func relativeDepth(_ path: String, below base: String) -> Int? {
    if path == base { return 0 }
    let prefix = base.hasSuffix("/") ? base : base + "/"
    guard path.hasPrefix(prefix) else { return nil }
    return path.dropFirst(prefix.count).split(separator: "/").count
}

/// Allocated bytes on disk, which is what actually uses space.
@inline(__always) func diskBytes(_ info: stat) -> Int64 {
    max(0, Int64(info.st_blocks) * 512)
}

func errnoMessage(_ code: Int32 = errno) -> String {
    String(cString: strerror(code))
}

/// Calls `body` with each name in a directory and its lstat information.
/// Returns false when the directory itself can't be read.
@discardableResult
func forEachItem(in path: String, _ body: (String, stat?) -> Void) -> Bool {
    guard let dir = opendir(path) else { return false }
    defer { closedir(dir) }
    let fd = dirfd(dir)
    while let entry = readdir(dir) {
        let name = withUnsafeMutablePointer(to: &entry.pointee.d_name) { pointer in
            pointer.withMemoryRebound(to: CChar.self, capacity: Int(MAXPATHLEN)) { String(cString: $0) }
        }
        if name == "." || name == ".." { continue }
        var info = stat()
        body(name, fstatat(fd, name, &info, AT_SYMLINK_NOFOLLOW) == 0 ? info : nil)
    }
    return true
}

// MARK: - Remembered sizes

/// Calculated folder totals, keyed by parent folder then name, saved between launches.
/// Uses the same file and format as the earlier web version of Disk Scout.
final class SizeCache: @unchecked Sendable {
    static let shared = SizeCache()

    private let lock = NSLock()
    private var data: [String: [String: (bytes: Int64, at: Double)]] = [:]
    let fileURL = FileManager.default.homeDirectoryForCurrentUser
        .appendingPathComponent("Library/Caches/DiskScout/sizes.json")

    func get(_ path: String) -> (bytes: Int64, at: Double)? {
        let (parent, name) = splitPath(path)
        lock.lock(); defer { lock.unlock() }
        return data[parent]?[name]
    }

    func children(of parent: String) -> [String: (bytes: Int64, at: Double)] {
        lock.lock(); defer { lock.unlock() }
        return data[parent] ?? [:]
    }

    func put(_ path: String, bytes: Int64, at time: Double = Date().timeIntervalSince1970) {
        let (parent, name) = splitPath(path)
        lock.lock(); defer { lock.unlock() }
        data[parent, default: [:]][name] = (bytes, time)
    }

    /// Keep remembered parent totals roughly right after a subfolder is rescanned.
    func adjustAncestors(of path: String, by delta: Int64) {
        guard delta != 0 else { return }
        lock.lock(); defer { lock.unlock() }
        var current = path
        while let parent = parentPath(current) {
            current = parent
            let (grandparent, name) = splitPath(current)
            if let value = data[grandparent]?[name] {
                data[grandparent]?[name] = (max(0, value.bytes + delta), value.at)
            }
        }
    }

    /// Forgets a folder's size and everything remembered inside it.
    func remove(_ path: String) {
        let (parent, name) = splitPath(path)
        let prefix = path == "/" ? "/" : path + "/"
        lock.lock(); defer { lock.unlock() }
        data[parent]?[name] = nil
        for key in Array(data.keys) where key == path || key.hasPrefix(prefix) {
            data[key] = nil
        }
    }

    /// Remembers what is known about `source` (and inside it) under `destination` too,
    /// after a copy, or instead of it, after a move or rename.
    func transfer(_ source: String, to destination: String, keepSource: Bool) {
        guard source != "/", source != destination else { return }
        let (sourceParent, sourceName) = splitPath(source)
        let (destinationParent, destinationName) = splitPath(destination)
        let prefix = source + "/"
        lock.lock(); defer { lock.unlock() }
        if let value = data[sourceParent]?[sourceName] {
            data[destinationParent, default: [:]][destinationName] = value
            if !keepSource { data[sourceParent]?[sourceName] = nil }
        }
        for key in Array(data.keys) where key == source || key.hasPrefix(prefix) {
            data[destination + key.dropFirst(source.count)] = data[key]
            if !keepSource { data[key] = nil }
        }
    }

    func load() {
        guard let raw = try? Data(contentsOf: fileURL),
              let json = try? JSONSerialization.jsonObject(with: raw) as? [String: Any],
              json["version"] as? Int == 1,
              let entries = json["entries"] as? [String: [String: [NSNumber]]]
        else { return }
        let cutoff = Date().timeIntervalSince1970 - cacheMaxAge
        var clean: [String: [String: (bytes: Int64, at: Double)]] = [:]
        for (parent, children) in entries {
            for (name, value) in children where value.count == 2 && value[1].doubleValue >= cutoff {
                clean[parent, default: [:]][name] = (value[0].int64Value, value[1].doubleValue)
            }
        }
        lock.lock(); data = clean; lock.unlock()
    }

    func save() {
        lock.lock()
        let entries = data.mapValues { children in
            children.mapValues { [NSNumber(value: $0.bytes), NSNumber(value: $0.at)] }
        }
        lock.unlock()
        do {
            let payload = try JSONSerialization.data(withJSONObject: ["version": 1, "entries": entries])
            try FileManager.default.createDirectory(
                at: fileURL.deletingLastPathComponent(), withIntermediateDirectories: true)
            try payload.write(to: fileURL, options: .atomic)
        } catch {
            NSLog("Disk Scout couldn't save remembered sizes: \(error)")
        }
    }
}

// MARK: - Scanning

enum ScanStatus: Equatable {
    case queued, scanning, done, cancelled
    case failed(String)
}

struct ScanSnapshot: Equatable {
    var id: UUID
    var path: String
    var depth: Int
    var status: ScanStatus
    var scanned: Int
    var errors: Int
    var current: String?

    var isActive: Bool { status == .queued || status == .scanning }

    /// True when this scan will produce sizes for the subfolders of `path`.
    func covers(_ other: String) -> Bool {
        guard let level = relativeDepth(other, below: path) else { return false }
        return level + 1 <= depth
    }
}

/// One folder-size calculation. Runs on a background queue; read progress with `snapshot`.
final class ScanJob: @unchecked Sendable {
    let id = UUID()
    let path: String
    let depth: Int
    let force: Bool

    private let lock = NSLock()
    private var published: ScanSnapshot
    private var cancelled = false

    // Only touched by the scanning thread.
    private var scanned = 0
    private var errors = 0
    private var current: String?
    private var seenHardLinks = Set<HardLink>()

    private struct HardLink: Hashable { let device: dev_t; let inode: ino_t }

    private struct Frame {
        let path: String
        let depth: Int
        let device: dev_t?
        var total: Int64
        var pending: [(path: String, info: stat)]
    }

    init(path: String, depth: Int, force: Bool) {
        self.path = path
        self.depth = depth
        self.force = force
        published = ScanSnapshot(
            id: id, path: path, depth: depth, status: .queued, scanned: 0, errors: 0, current: nil)
    }

    var snapshot: ScanSnapshot {
        lock.lock(); defer { lock.unlock() }
        return published
    }

    var isCancelled: Bool {
        lock.lock(); defer { lock.unlock() }
        return cancelled
    }

    func cancel() {
        lock.lock(); cancelled = true; lock.unlock()
    }

    private func publish(_ status: ScanStatus? = nil) {
        lock.lock()
        if let status { published.status = status }
        published.scanned = scanned
        published.errors = errors
        published.current = current
        lock.unlock()
    }

    /// Sums the files directly inside `path` and lists the subfolders to walk next.
    private func readDirectory(_ path: String, device: dev_t?) -> (Int64, [(path: String, info: stat)]) {
        var total: Int64 = 0
        var subfolders: [(path: String, info: stat)] = []
        let readable = forEachItem(in: path) { name, info in
            scanned += 1
            if scanned % 2000 == 0 { publish() }
            guard let info else { errors += 1; return }
            switch info.st_mode & S_IFMT {
            case S_IFLNK:
                return
            case S_IFDIR:
                // Don't wander onto other volumes mounted inside this one.
                if let device, info.st_dev != device { return }
                let child = joinPath(path, name)
                if device != nil && child == firmlinkedDataVolume { return }
                subfolders.append((child, info))
            default:
                if info.st_nlink > 1 {
                    let key = HardLink(device: info.st_dev, inode: info.st_ino)
                    if !seenHardLinks.insert(key).inserted { return }
                }
                total += diskBytes(info)
            }
        }
        if !readable { errors += 1 }
        return (total, subfolders)
    }

    /// Walks the tree depth-first, remembering each folder's total as it completes.
    func run(cache: SizeCache) {
        if isCancelled { publish(.cancelled); return }
        publish(.scanning)
        var rootInfo = stat()
        guard lstat(path, &rootInfo) == 0 else {
            publish(.failed(errnoMessage()))
            return
        }
        let previousRoot = cache.get(path)
        let (rootFiles, rootChildren) = readDirectory(path, device: nil)
        var stack = [Frame(path: path, depth: 0, device: nil,
                           total: diskBytes(rootInfo) + rootFiles, pending: rootChildren)]
        var finalStatus = ScanStatus.done
        let now = { Date().timeIntervalSince1970 }

        while !stack.isEmpty {
            if isCancelled { finalStatus = .cancelled; break }
            let top = stack.count - 1
            if let child = stack[top].pending.popLast() {
                let childDepth = stack[top].depth + 1
                if childDepth == 1 { current = child.path; publish() }
                if !force, let remembered = cache.get(child.path), now() - remembered.at < reuseSeconds {
                    stack[top].total += remembered.bytes
                    continue
                }
                let (files, grandchildren) = readDirectory(child.path, device: child.info.st_dev)
                stack.append(Frame(path: child.path, depth: childDepth, device: child.info.st_dev,
                                   total: diskBytes(child.info) + files, pending: grandchildren))
                continue
            }
            let finished = stack.removeLast()
            if finished.depth <= depth { cache.put(finished.path, bytes: finished.total) }
            if stack.isEmpty {
                if let previousRoot { cache.adjustAncestors(of: path, by: finished.total - previousRoot.bytes) }
            } else {
                stack[stack.count - 1].total += finished.total
            }
        }
        current = nil
        cache.save()
        publish(finalStatus)
    }
}
