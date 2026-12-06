// The copy engine, brought over from FileCopier (retired 2026-12-06).
import Darwin
import Foundation

/// What to do when an item with the same name already exists at the destination.
///
/// Folders are always merged into an existing folder of the same name, and the policy
/// applies to the files inside. The exception is "Keep Both" on a top-level folder,
/// which copies it under a new name ("Photos 2") instead of merging.
enum ConflictPolicy: String, CaseIterable, Identifiable, Sendable {
    case skip
    case replace
    case keepBoth

    var id: String { rawValue }

    var label: String {
        switch self {
        case .skip: "Skip Existing"
        case .replace: "Replace Existing"
        case .keepBoth: "Keep Both"
        }
    }
}

enum TransferOperation: String, Sendable {
    case copy
    case move

    var verb: String { self == .copy ? "Copy" : "Move" }
    var presentParticiple: String { self == .copy ? "Copying" : "Moving" }
    var pastTense: String { self == .copy ? "Copied" : "Moved" }
}

/// Status of one file or folder inside a copy job.
enum TaskState: Sendable, Equatable {
    case pending
    case copying
    case done
    case skipped(String)
    case failed(String)
    case cancelled

    var isFinished: Bool {
        switch self {
        case .pending, .copying: false
        case .done, .skipped, .failed, .cancelled: true
        }
    }
}

/// One thing to recreate at the destination, produced by `CopyScanner`.
struct CopyItem: Sendable {
    enum Kind: Sendable {
        case file, directory, symlink
        /// A folder moved in one step with rename() (same volume, nothing in the way).
        /// It has no child items: everything inside moves with it instantly.
        case wholeFolder
    }

    let source: URL
    let destination: URL
    /// Path relative to the folder the user copied from, e.g. "Photos/2024/IMG_0001.jpg".
    let displayPath: String
    let kind: Kind
    /// Size in bytes (0 for folders and symlinks).
    let size: Int64
    /// Set when the scanner couldn't read this item; the worker reports it as failed.
    let scanError: String?
}

struct ScanResult: Sendable {
    let items: [CopyItem]
    let totalBytes: Int64
}

// MARK: - Helpers

func formatDuration(_ seconds: Double) -> String {
    Duration.seconds(Int64(max(0, seconds.rounded())))
        .formatted(.units(allowed: [.hours, .minutes, .seconds], width: .abbreviated, maximumUnitCount: 2))
}

/// File type (`S_IFDIR`, `S_IFREG`, `S_IFLNK`, …), size and device, without following symlinks.
func fileInfo(at path: String) -> (type: mode_t, size: Int64, device: dev_t)? {
    var info = stat()
    guard lstat(path, &info) == 0 else { return nil }
    return (info.st_mode & S_IFMT, Int64(info.st_size), info.st_dev)
}

/// Device of the volume a folder lives on (follows symlinks, e.g. /tmp).
func deviceOf(_ path: String) -> dev_t? {
    var info = stat()
    guard stat(path, &info) == 0 else { return nil }
    return info.st_dev
}

/// "Report.pdf" → "Report 2.pdf", "Report 3.pdf", … whichever is free first.
func uniquePath(for path: String) -> String {
    let directory = (path as NSString).deletingLastPathComponent
    let fileName = (path as NSString).lastPathComponent
    let ext = (fileName as NSString).pathExtension
    let base = (fileName as NSString).deletingPathExtension
    var number = 2
    while true {
        let candidate = ext.isEmpty ? "\(base) \(number)" : "\(base) \(number).\(ext)"
        let fullPath = (directory as NSString).appendingPathComponent(candidate)
        if fileInfo(at: fullPath) == nil { return fullPath }
        number += 1
    }
}

/// Thread-safe mailbox between the background copy worker and the UI.
///
/// The worker posts per-item state changes and byte progress for the file it is on;
/// the UI drains the mailbox about ten times a second. Batching like this keeps the
/// interface responsive even when a job contains tens of thousands of tiny files.
final class CopyChannel: @unchecked Sendable {
    struct Update: Sendable {
        let index: Int
        let state: TaskState
        let bytes: Int64
    }

    struct Progress: Sendable {
        let index: Int
        let bytes: Int64
    }

    struct Snapshot: Sendable {
        let updates: [Update]
        let current: Progress?
        let finished: Bool
    }

    private let lock = NSLock()
    private var updates: [Update] = []
    private var current: Progress?
    private var finished = false
    private var cancelled = false
    private var paused = false

    // MARK: Worker side

    func post(_ index: Int, _ state: TaskState, bytes: Int64 = 0) {
        lock.withLock {
            updates.append(Update(index: index, state: state, bytes: bytes))
            if state == .copying {
                current = Progress(index: index, bytes: 0)
            } else if current?.index == index {
                current = nil
            }
        }
    }

    func progress(_ index: Int, bytes: Int64) {
        lock.withLock { current = Progress(index: index, bytes: bytes) }
    }

    func markFinished() {
        lock.withLock { finished = true }
    }

    // MARK: UI side

    func drain() -> Snapshot {
        lock.withLock {
            let snapshot = Snapshot(updates: updates, current: current, finished: finished)
            updates.removeAll(keepingCapacity: true)
            return snapshot
        }
    }

    func cancel() { lock.withLock { cancelled = true } }
    func setPaused(_ value: Bool) { lock.withLock { paused = value } }

    var isCancelled: Bool { lock.withLock { cancelled } }
    var isPaused: Bool { lock.withLock { paused } }
    var isFinished: Bool { lock.withLock { finished } }
}

enum CopyScanError: LocalizedError {
    case intoItself(String, TransferOperation)
    case unreadable(String, String)
    case notEnoughSpace(needed: Int64, available: Int64)

    var errorDescription: String? {
        switch self {
        case .intoItself(let name, let operation):
            "Can't \(operation.verb.lowercased()) “\(name)” into itself."
        case .unreadable(let name, let reason):
            "Can't read “\(name)”: \(reason)"
        case .notEnoughSpace(let needed, let available):
            "Not enough free space: needs \(formatBytes(needed)), only \(formatBytes(available)) available."
        }
    }
}

/// Walks the selected sources and produces a flat, ordered list of items to copy or move.
/// Every folder comes before its contents, so the worker can create it first.
enum CopyScanner {
    static func scan(
        sources: [URL],
        into destinationDir: URL,
        policy: ConflictPolicy,
        operation: TransferOperation = .copy
    ) throws -> ScanResult {
        let destinationRoot = destinationDir.standardizedFileURL.path
        let destinationDevice = deviceOf(destinationRoot)
        var items: [CopyItem] = []
        var totalBytes: Int64 = 0
        var neededBytes: Int64 = 0

        for source in sources {
            let sourcePath = source.standardizedFileURL.path
            let name = (sourcePath as NSString).lastPathComponent
            let sourcePrefix = sourcePath.hasSuffix("/") ? sourcePath : sourcePath + "/"
            if destinationRoot == sourcePath || destinationRoot.hasPrefix(sourcePrefix) {
                throw CopyScanError.intoItself(name, operation)
            }
            guard let top = fileInfo(at: sourcePath) else {
                throw CopyScanError.unreadable(name, errnoMessage())
            }

            var topDestination = (destinationRoot as NSString).appendingPathComponent(name)
            if policy == .keepBoth, top.type == S_IFDIR, fileInfo(at: topDestination) != nil {
                topDestination = uniquePath(for: topDestination)
            }

            // Moving a folder within one volume to a free name is a single rename():
            // instant, no matter how many files are inside.
            if operation == .move, top.type == S_IFDIR, top.device == destinationDevice,
               fileInfo(at: topDestination) == nil {
                items.append(CopyItem(
                    source: URL(fileURLWithPath: sourcePath, isDirectory: true),
                    destination: URL(fileURLWithPath: topDestination, isDirectory: true),
                    displayPath: name, kind: .wholeFolder, size: 0, scanError: nil
                ))
                continue
            }

            var stack: [(source: String, destination: String, display: String)] = [(sourcePath, topDestination, name)]
            while let entry = stack.popLast() {
                let info = fileInfo(at: entry.source)
                let isDirectory = info?.type == S_IFDIR
                // Passing isDirectory avoids a stat() per URL, which matters for large trees.
                let sourceURL = URL(fileURLWithPath: entry.source, isDirectory: isDirectory)
                let destinationURL = URL(fileURLWithPath: entry.destination, isDirectory: isDirectory)

                func add(_ kind: CopyItem.Kind, size: Int64 = 0, error: String? = nil) {
                    items.append(CopyItem(
                        source: sourceURL, destination: destinationURL, displayPath: entry.display,
                        kind: kind, size: size, scanError: error
                    ))
                }

                guard let info else {
                    add(.file, error: errnoMessage())
                    continue
                }

                switch info.type {
                case S_IFDIR:
                    do {
                        let children = try FileManager.default.contentsOfDirectory(atPath: entry.source)
                        add(.directory)
                        // Push in reverse so they pop off the stack in name order.
                        for child in children.sorted(by: { $0.localizedStandardCompare($1) == .orderedDescending }) {
                            stack.append((
                                (entry.source as NSString).appendingPathComponent(child),
                                (entry.destination as NSString).appendingPathComponent(child),
                                (entry.display as NSString).appendingPathComponent(child)
                            ))
                        }
                    } catch {
                        add(.directory, error: "Can't read folder contents")
                    }
                case S_IFREG:
                    add(.file, size: info.size)
                    totalBytes += info.size
                    let isRename = operation == .move && info.device == destinationDevice
                    if !isRename, policy != .skip || fileInfo(at: entry.destination) == nil {
                        neededBytes += info.size
                    }
                case S_IFLNK:
                    add(.symlink)
                default:
                    add(.file, error: "Unsupported item type (device, socket or pipe)")
                }
            }
        }

        try checkFreeSpace(sources: sources, destination: destinationDir, needed: neededBytes)
        return ScanResult(items: items, totalBytes: totalBytes)
    }

    private static func checkFreeSpace(sources: [URL], destination: URL, needed: Int64) throws {
        guard needed > 0, let first = sources.first else { return }
        let keys: Set<URLResourceKey> = [
            .volumeIdentifierKey, .volumeAvailableCapacityForImportantUsageKey, .volumeAvailableCapacityKey,
        ]
        guard let dest = try? destination.resourceValues(forKeys: keys) else { return }

        // Within one APFS volume files are cloned and take almost no extra space.
        if let src = try? first.resourceValues(forKeys: [.volumeIdentifierKey]),
           let a = src.volumeIdentifier as? NSObject,
           let b = dest.volumeIdentifier as? NSObject,
           a.isEqual(b) {
            return
        }

        let available = dest.volumeAvailableCapacityForImportantUsage ?? dest.volumeAvailableCapacity.map { Int64($0) }
        // Some network volumes report 0; don't block on a number we can't trust.
        if let available, available > 0, needed > available {
            throw CopyScanError.notEnoughSpace(needed: needed, available: available)
        }
    }
}

struct WorkItem: Sendable {
    let index: Int
    let item: CopyItem
}

/// Copies or moves items one after another on a background thread, reporting through a `CopyChannel`.
///
/// Copies are written to a hidden temporary name next to the destination and renamed into
/// place only when complete, so an interrupted copy never leaves a truncated file that
/// looks finished.
///
/// Moves use rename() when source and destination are on the same volume (instant). Across
/// volumes a file is copied as above and the original is deleted only after the copy is in
/// place, so a failed or cancelled move never loses data.
enum CopyWorker {
    static func run(_ work: [WorkItem], policy: ConflictPolicy, operation: TransferOperation = .copy, channel: CopyChannel) {
        let activity = ProcessInfo.processInfo.beginActivity(
            options: [.userInitiated, .idleSystemSleepDisabled],
            reason: operation == .copy ? "Copying files" : "Moving files"
        )
        var createdDirectories: [(source: String, destination: String)] = []
        var movedSourceDirectories: [String] = []
        defer {
            // Folder metadata (permissions, dates, tags) is applied last, deepest first:
            // copying files into a folder changes its modification date, and a read-only
            // source folder would otherwise block its own contents.
            for directory in createdDirectories.reversed() {
                _ = copyfile(directory.source, directory.destination, nil, copyfile_flags_t(COPYFILE_METADATA))
            }
            // A move empties its source folders; remove them deepest first. rmdir() only
            // removes empty folders, so anything skipped or failed keeps its folder.
            for directory in movedSourceDirectories.reversed() {
                rmdir(directory)
            }
            ProcessInfo.processInfo.endActivity(activity)
            channel.markFinished()
        }

        for entry in work {
            waitWhilePaused(channel)
            if channel.isCancelled { break }

            let item = entry.item
            if let error = item.scanError {
                channel.post(entry.index, .failed(error))
                continue
            }

            channel.post(entry.index, .copying)
            let result: TaskState
            switch item.kind {
            case .directory:
                result = makeDirectory(item, created: &createdDirectories)
                if operation == .move, result == .done {
                    movedSourceDirectories.append(item.source.path)
                }
            case .wholeFolder:
                result = moveWholeFolder(item)
            case .file, .symlink:
                switch operation {
                case .copy: result = copyFile(item, index: entry.index, policy: policy, channel: channel)
                case .move: result = moveFile(item, index: entry.index, policy: policy, channel: channel)
                }
            }
            channel.post(entry.index, result, bytes: result == .done ? item.size : 0)
        }
    }

    private static func waitWhilePaused(_ channel: CopyChannel) {
        while channel.isPaused && !channel.isCancelled { usleep(100_000) }
    }

    // MARK: Folders

    private static func makeDirectory(_ item: CopyItem, created: inout [(source: String, destination: String)]) -> TaskState {
        let path = item.destination.path
        if let existing = fileInfo(at: path) {
            // Existing folder: merge into it and keep its own metadata.
            return existing.type == S_IFDIR ? .done : .failed("A file with this name already exists")
        }
        guard mkdir(path, 0o755) == 0 else { return .failed(errnoMessage()) }
        created.append((item.source.path, path))
        return .done
    }

    private static func moveWholeFolder(_ item: CopyItem) -> TaskState {
        let target = item.destination.path
        // The scanner checked the name was free; something may have appeared since.
        if fileInfo(at: target) != nil { return .failed("Something with this name appeared in the destination") }
        guard rename(item.source.path, target) == 0 else { return .failed(errnoMessage()) }
        return .done
    }

    // MARK: Files

    /// Applies the conflict policy. Returns the path to write to, or the final state if
    /// there's nothing to do (skipped, or blocked by a folder).
    private static func resolveTarget(for item: CopyItem, policy: ConflictPolicy) -> (path: String?, state: TaskState?) {
        let target = item.destination.path
        guard let existing = fileInfo(at: target) else { return (target, nil) }
        switch policy {
        case .skip:
            return (nil, .skipped("Already exists"))
        case .replace:
            if existing.type == S_IFDIR { return (nil, .failed("A folder with this name already exists")) }
            return (target, nil)
        case .keepBoth:
            return (uniquePath(for: target), nil)
        }
    }

    private static func copyFile(_ item: CopyItem, index: Int, policy: ConflictPolicy, channel: CopyChannel) -> TaskState {
        let resolved = resolveTarget(for: item, policy: policy)
        guard let target = resolved.path else { return resolved.state ?? .failed("Unknown error") }
        return copyData(from: item.source.path, to: target, index: index, channel: channel)
    }

    private static func moveFile(_ item: CopyItem, index: Int, policy: ConflictPolicy, channel: CopyChannel) -> TaskState {
        let resolved = resolveTarget(for: item, policy: policy)
        guard let target = resolved.path else { return resolved.state ?? .failed("Unknown error") }

        // Same volume: rename() is instant and atomic (and replaces the target for "Replace").
        if rename(item.source.path, target) == 0 { return .done }
        let code = errno
        guard code == EXDEV else { return .failed(errnoMessage(code)) }

        // Different volume: copy, then delete the original only once the copy is in place.
        let copied = copyData(from: item.source.path, to: target, index: index, channel: channel)
        guard copied == .done else { return copied }
        if unlink(item.source.path) != 0 {
            return .failed("Copied, but couldn't remove the original: \(errnoMessage())")
        }
        return .done
    }

    private final class ProgressContext {
        let channel: CopyChannel
        let index: Int

        init(channel: CopyChannel, index: Int) {
            self.channel = channel
            self.index = index
        }
    }

    /// Copies one file or symlink to `target` via a hidden temporary file, reporting byte progress.
    private static func copyData(from source: String, to target: String, index: Int, channel: CopyChannel) -> TaskState {
        let directory = (target as NSString).deletingLastPathComponent
        let name = (target as NSString).lastPathComponent
        let tempPath = (directory as NSString)
            .appendingPathComponent(".\(name).fccopy-\(UUID().uuidString.prefix(8))")

        guard let state = copyfile_state_alloc() else { return .failed("Couldn't start the copy") }
        defer { copyfile_state_free(state) }

        let context = Unmanaged.passRetained(ProgressContext(channel: channel, index: index))
        defer { context.release() }

        // Called by copyfile on this thread after each chunk it writes.
        let callback: copyfile_callback_t = { what, stage, state, _, _, ctx in
            guard let ctx else { return COPYFILE_CONTINUE }
            let context = Unmanaged<ProgressContext>.fromOpaque(ctx).takeUnretainedValue()
            // Pausing mid-file: hold this thread until resumed or cancelled.
            while context.channel.isPaused && !context.channel.isCancelled { usleep(100_000) }
            if context.channel.isCancelled { return COPYFILE_QUIT }
            if what == COPYFILE_COPY_DATA && stage == COPYFILE_PROGRESS {
                var copied: off_t = 0
                if copyfile_state_get(state, UInt32(COPYFILE_STATE_COPIED), &copied) == 0 {
                    context.channel.progress(context.index, bytes: Int64(copied))
                }
            }
            return COPYFILE_CONTINUE
        }
        copyfile_state_set(state, UInt32(COPYFILE_STATE_STATUS_CB), unsafeBitCast(callback, to: UnsafeRawPointer.self))
        copyfile_state_set(state, UInt32(COPYFILE_STATE_STATUS_CTX), context.toOpaque())

        // COPYFILE_CLONE: an instant APFS clone when source and destination share a volume,
        // otherwise a full copy of data and metadata (permissions, dates, extended attributes,
        // ACLs). Symlinks are copied as links, not followed.
        if copyfile(source, tempPath, state, copyfile_flags_t(COPYFILE_CLONE)) != 0 {
            let code = errno
            unlink(tempPath)
            if code == ECANCELED || channel.isCancelled { return .cancelled }
            return .failed(errnoMessage(code))
        }
        if rename(tempPath, target) != 0 {
            let code = errno
            unlink(tempPath)
            return .failed(errnoMessage(code))
        }
        return .done
    }
}
