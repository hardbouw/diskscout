import AppKit
import Combine
import Darwin
import Foundation
import UniformTypeIdentifiers

// MARK: - File operation types

/// The "If an item exists" setting: a fixed answer, or ask each time.
enum ConflictChoice: String, CaseIterable, Identifiable {
    case ask, skip, replace, keepBoth

    var id: String { rawValue }

    var label: String {
        switch self {
        case .ask: "Ask Each Time"
        case .skip: "Skip Existing"
        case .replace: "Replace Existing"
        case .keepBoth: "Keep Both"
        }
    }

    var policy: ConflictPolicy? {
        switch self {
        case .ask: nil
        case .skip: .skip
        case .replace: .replace
        case .keepBoth: .keepBoth
        }
    }
}

/// Items that already exist in the destination folder, waiting for the user's choice.
struct ConflictPrompt: Identifiable {
    let id = UUID()
    let sources: [String]
    let conflicting: [String]
    let folder: String
    let operation: TransferOperation

    var title: String {
        conflicting.count == 1
            ? "\u{201C}\(conflicting[0])\u{201D} already exists in \u{201C}\(displayName(folder))\u{201D}."
            : "\(conflicting.count) items already exist in \u{201C}\(displayName(folder))\u{201D}."
    }
}

/// A name or path the user is asked for: a rename, a new folder, or Go to Folder.
struct NameRequest: Identifiable {
    enum Kind { case rename(String), newFolder(String), goTo(PaneSide) }
    let id = UUID()
    let kind: Kind
    var text: String

    var title: String {
        switch kind {
        case .rename(let path): return "Rename \u{201C}\((path as NSString).lastPathComponent)\u{201D}"
        case .newFolder: return "New Folder"
        case .goTo: return "Go to Folder"
        }
    }
    var actionTitle: String {
        switch kind {
        case .rename: return "Rename"
        case .newFolder: return "Create"
        case .goTo: return "Go"
        }
    }
}

struct ErrorReport: Identifiable {
    let id = UUID()
    let title: String
    let message: String
}

/// What Disk Scout needs to remember about a queued job to keep folder sizes right afterwards.
private struct JobContext {
    let sources: [String]
    let folder: String
    /// Top-level destinations that already existed (merged into, or kept both).
    let existed: Set<String>
    /// Remembered sizes of the sources, for folders moved in one rename.
    let knownBytes: [String: Int64]
}

private func itemExists(_ path: String) -> Bool { fileInfo(at: path) != nil }

private func isFolder(_ path: String) -> Bool { fileInfo(at: path)?.type == S_IFDIR }

/// The space an item uses, when it's known: a file's blocks, or a folder's remembered size.
private func itemBytes(_ path: String, cache: SizeCache) -> Int64? {
    var info = stat()
    guard lstat(path, &info) == 0 else { return nil }
    if info.st_mode & S_IFMT == S_IFDIR { return cache.get(path)?.bytes }
    return diskBytes(info)
}

private func describe(_ error: Error) -> String {
    let ns = error as NSError
    if let underlying = ns.userInfo[NSUnderlyingErrorKey] as? NSError,
       underlying.domain == NSPOSIXErrorDomain {
        return ns.localizedDescription + " (" + errnoMessage(Int32(underlying.code)) + ")"
    }
    return ns.localizedDescription
}

// MARK: - Workspace

/// The window's state: one or two panes, which one is active, and file operations between them.
@MainActor
final class Workspace: ObservableObject {
    let settings = ScoutSettings()
    let left: PaneModel
    @Published private(set) var right: PaneModel?
    @Published var dualPane: Bool {
        didSet {
            UserDefaults.standard.set(dualPane, forKey: "dualPane")
            if dualPane { makeRightPane() } else { activeSide = .left }
        }
    }
    @Published var activeSide: PaneSide = .left
    @Published private(set) var volumes: [Location] = []
    @Published var conflict: ConflictPrompt?
    @Published var showQueue: Bool {
        didSet { UserDefaults.standard.set(showQueue, forKey: "showQueue") }
    }
    @Published var conflictChoice: ConflictChoice {
        didSet { UserDefaults.standard.set(conflictChoice.rawValue, forKey: "conflictChoice") }
    }
    let queue = CopyQueue()
    @Published var nameRequest: NameRequest?
    @Published var errorReport: ErrorReport?

    let home = FileManager.default.homeDirectoryForCurrentUser.path
    let cache = SizeCache.shared

    private var forwarders: [AnyCancellable] = []
    private var contexts: [CopyJob.ID: JobContext] = [:]
    private var trashing = false

    init() {
        cache.load()
        left = PaneModel(side: .left, settings: settings, fallback: home)
        dualPane = UserDefaults.standard.bool(forKey: "dualPane")
        showQueue = UserDefaults.standard.bool(forKey: "showQueue")
        conflictChoice = UserDefaults.standard.string(forKey: "conflictChoice")
            .flatMap(ConflictChoice.init(rawValue:)) ?? .ask
        forward(left)
        forward(settings)
        if dualPane { makeRightPane() }
        settings.onAutoCalculateOn = { [weak self] in
            self?.left.autoCalculateTurnedOn()
            self?.right?.autoCalculateTurnedOn()
        }
        left.onJobFinished = { [weak self] in self?.right?.applyRememberedSizes() }
        queue.onJobFinished = { [weak self] job in self?.jobFinished(job) }

        refreshVolumes()
        let workspace = NSWorkspace.shared.notificationCenter
        for name in [NSWorkspace.didMountNotification, NSWorkspace.didUnmountNotification] {
            workspace.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.refreshVolumes() }
            }
        }
    }

    private func makeRightPane() {
        guard right == nil else { return }
        let pane = PaneModel(side: .right, settings: settings, fallback: left.path.isEmpty ? home : left.path)
        pane.onJobFinished = { [weak self] in self?.left.applyRememberedSizes() }
        forward(pane)
        right = pane
    }

    /// Menus and the toolbar follow the active pane, so they redraw when either pane changes.
    private func forward<Object: ObservableObject>(_ object: Object)
        where Object.ObjectWillChangePublisher == ObservableObjectPublisher {
        object.objectWillChange
            .sink { [weak self] _ in self?.objectWillChange.send() }
            .store(in: &forwarders)
    }

    // MARK: Panes

    func pane(_ side: PaneSide) -> PaneModel? { side == .left ? left : right }

    var active: PaneModel { pane(activeSide) ?? left }

    /// The pane opposite `pane`, when two are shown.
    func other(than pane: PaneModel) -> PaneModel? {
        dualPane ? self.pane(pane.side.other) : nil
    }

    var otherPane: PaneModel? { other(than: active) }

    func activate(_ side: PaneSide) {
        if activeSide != side && pane(side) != nil && (side == .left || dualPane) { activeSide = side }
    }

    func switchPane() {
        if dualPane { activeSide = activeSide.other }
    }

    func showSameFolderInOtherPane() {
        otherPane?.open(active.path)
    }

    /// Swaps the folders shown in the two panes, keeping each folder's selection.
    func swapPanes() {
        guard let right, left.path != right.path else { return }
        let (leftPath, rightPath) = (left.path, right.path)
        let (leftSelection, rightSelection) = (left.selection, right.selection)
        left.open(rightPath)
        right.open(leftPath)
        left.select(rightSelection)
        right.select(leftSelection)
    }

    var locations: [Location] {
        [Location(name: "Home", path: home, symbol: "house"),
         Location(name: "Desktop", path: joinPath(home, "Desktop"), symbol: "menubar.dock.rectangle"),
         Location(name: "Documents", path: joinPath(home, "Documents"), symbol: "doc"),
         Location(name: "Downloads", path: joinPath(home, "Downloads"), symbol: "arrow.down.circle"),
         Location(name: "Applications", path: "/Applications", symbol: "square.grid.2x2"),
         Location(name: "Computer", path: "/", symbol: "desktopcomputer")]
    }

    func refreshVolumes() {
        let urls = FileManager.default.mountedVolumeURLs(
            includingResourceValuesForKeys: [.volumeNameKey], options: [.skipHiddenVolumes]) ?? []
        volumes = urls.filter { $0.path != "/" }.map { url in
            let name = (try? url.resourceValues(forKeys: [.volumeNameKey]).volumeName) ?? url.lastPathComponent
            return Location(name: name, path: url.path, symbol: "externaldrive")
        }
    }

    // MARK: Simple actions

    func openEntry(_ entry: Entry, in pane: PaneModel) {
        if entry.kind == .folder {
            pane.open(entry.path)
        } else {
            NSWorkspace.shared.open(URL(fileURLWithPath: entry.path))
        }
    }

    func revealInFinder(_ paths: [String]) {
        NSWorkspace.shared.activateFileViewerSelecting(paths.map { URL(fileURLWithPath: $0) })
    }

    func copyPaths(_ paths: [String]) {
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(paths.joined(separator: "\n"), forType: .string)
    }

    /// Puts the files themselves on the clipboard, so Finder (or the other pane) can paste them.
    func copyFiles(_ paths: [String]) {
        guard !paths.isEmpty else { return }
        NSPasteboard.general.clearContents()
        NSPasteboard.general.writeObjects(paths.map { URL(fileURLWithPath: $0) as NSURL })
    }

    /// Pastes files copied in Finder or Disk Scout into `pane`'s folder.
    func pasteFiles(into pane: PaneModel) {
        let urls = NSPasteboard.general.readObjects(
            forClasses: [NSURL.self], options: [.urlReadingFileURLsOnly: true]) as? [URL] ?? []
        let paths = urls.compactMap { ($0 as NSURL).filePathURL?.path }
        guard !paths.isEmpty else { return }
        transfer(paths, into: pane.path, move: false, fromDrop: false)
    }

    var canPaste: Bool {
        NSPasteboard.general.canReadObject(forClasses: [NSURL.self], options: [.urlReadingFileURLsOnly: true])
    }

    func openFullDiskAccessSettings() {
        if let url = URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_AllFiles") {
            NSWorkspace.shared.open(url)
        }
    }

    // MARK: Copy and move

    /// Copies or moves `paths` (from `pane`, or the active pane's selection) to the other pane's folder.
    func sendToOtherPane(_ paths: [String]? = nil, from pane: PaneModel? = nil, move: Bool) {
        let source = pane ?? active
        guard let target = other(than: source) else { return }
        let paths = paths ?? source.selectedPaths
        guard !paths.isEmpty else { return }
        transfer(paths, into: target.path, move: move, fromDrop: false)
    }

    /// File URLs dropped from Finder or the other pane. Holding ⌘ moves instead of copying.
    func acceptDrop(_ providers: [NSItemProvider], into folder: String) -> Bool {
        let fileProviders = providers.filter { $0.hasItemConformingToTypeIdentifier(UTType.fileURL.identifier) }
        guard !fileProviders.isEmpty else { return false }
        let move = NSEvent.modifierFlags.contains(.command)
        let group = DispatchGroup()
        let collected = PathCollector(count: fileProviders.count)
        for (index, provider) in fileProviders.enumerated() {
            group.enter()
            provider.loadItem(forTypeIdentifier: UTType.fileURL.identifier, options: nil) { item, _ in
                var url: URL?
                if let data = item as? Data { url = URL(dataRepresentation: data, relativeTo: nil) }
                else if let direct = item as? URL { url = direct }
                if let url, let path = (url as NSURL).filePathURL?.path { collected.set(index, path) }
                group.leave()
            }
        }
        group.notify(queue: .main) {
            MainActor.assumeIsolated {
                self.transfer(collected.paths, into: folder, move: move, fromDrop: true)
            }
        }
        return true
    }

    /// Puts a copy or move in the queue, asking first about names that are taken
    /// when the "If an item exists" setting is Ask Each Time.
    func transfer(_ sources: [String], into folder: String, move: Bool, fromDrop: Bool) {
        let operation: TransferOperation = move ? .move : .copy
        var seen = Set<String>()
        var normal: [String] = []
        var duplicates: [String] = []
        var problems: [String] = []
        for source in sources where source != "/" && seen.insert(source).inserted {
            let name = (source as NSString).lastPathComponent
            if folder == source || folder.hasPrefix(source + "/") {
                problems.append("\u{201C}\(name)\u{201D} can't be \(move ? "moved" : "copied") into itself.")
            } else if parentPath(source) == folder {
                // Already here: a drop or move does nothing; a copy makes a duplicate, as Finder does.
                if !move && !fromDrop { duplicates.append(source) }
            } else {
                normal.append(source)
            }
        }
        if !problems.isEmpty {
            errorReport = ErrorReport(title: "Some items were left out", message: problems.joined(separator: "\n"))
        }
        if !duplicates.isEmpty { enqueue(duplicates, into: folder, policy: .keepBoth, operation: .copy) }
        guard !normal.isEmpty else { return }

        let conflicting = normal.map { ($0 as NSString).lastPathComponent }
            .filter { itemExists(joinPath(folder, $0)) }
        if let policy = conflictChoice.policy {
            enqueue(normal, into: folder, policy: policy, operation: operation)
        } else if conflicting.isEmpty {
            enqueue(normal, into: folder, policy: .skip, operation: operation)
        } else {
            conflict = ConflictPrompt(sources: normal, conflicting: conflicting, folder: folder, operation: operation)
        }
    }

    /// Continues a copy or move after the user chose what to do with names that are taken.
    func resolve(_ prompt: ConflictPrompt, with policy: ConflictPolicy?) {
        conflict = nil
        guard let policy else { return }
        enqueue(prompt.sources, into: prompt.folder, policy: policy, operation: prompt.operation)
    }

    private func enqueue(_ sources: [String], into folder: String, policy: ConflictPolicy, operation: TransferOperation) {
        let existed = Set(sources.map { joinPath(folder, ($0 as NSString).lastPathComponent) }.filter(itemExists))
        var known: [String: Int64] = [:]
        for source in sources { known[source] = itemBytes(source, cache: cache) }
        guard let job = queue.enqueue(
            sources: sources.map { URL(fileURLWithPath: $0) },
            destination: URL(fileURLWithPath: folder, isDirectory: true),
            policy: policy, operation: operation)
        else { return }
        contexts[job.id] = JobContext(sources: sources, folder: folder, existed: existed, knownBytes: known)
        showQueue = true
    }

    /// Keeps remembered folder sizes roughly right after a job, then shows the new items.
    private func jobFinished(_ job: CopyJob) {
        guard let context = contexts.removeValue(forKey: job.id) else { return }
        var bytesBySource: [String: Int64] = [:]
        var problemSources = Set<String>()
        for task in job.tasks {
            let path = task.item.source.path
            guard let top = context.sources.first(where: { path == $0 || path.hasPrefix($0 + "/") }) else { continue }
            switch task.state {
            case .done:
                let bytes = task.item.kind == .wholeFolder ? (context.knownBytes[top] ?? 0) : task.item.size
                bytesBySource[top, default: 0] += bytes
            case .failed, .cancelled, .skipped:
                problemSources.insert(top)
            case .pending, .copying:
                break
            }
        }
        var newPaths: [String] = []
        for source in context.sources {
            let destination = joinPath(context.folder, (source as NSString).lastPathComponent)
            let fresh = !context.existed.contains(destination)
            if fresh && !problemSources.contains(source) {
                cache.transfer(source, to: destination, keepSource: job.operation == .copy)
            }
            if let bytes = bytesBySource[source], bytes > 0 {
                if job.operation == .move { cache.adjustAncestors(of: source, by: -bytes) }
                // Merged into an existing folder: that folder grew too.
                let inside = !fresh && job.policy != .keepBoth && isFolder(destination)
                cache.adjustAncestors(of: inside ? joinPath(destination, "-") : destination, by: bytes)
            }
            IconCache.forget(destination)
            if fresh || job.policy != .keepBoth { newPaths.append(destination) }
        }
        for pane in [left, right].compactMap({ $0 }) where pane.path == context.folder {
            pane.select(Set(newPaths.filter(itemExists)))
        }
        refreshPanes()
    }

    // MARK: Trash, rename, new folder

    func moveToTrash(_ paths: [String]? = nil, from pane: PaneModel? = nil) {
        let paths = (paths ?? (pane ?? active).selectedPaths).filter { $0 != "/" }
        guard !paths.isEmpty, !trashing else { return }
        trashing = true
        let cache = self.cache
        DispatchQueue.global(qos: .userInitiated).async {
            var trashed: [(String, Int64?)] = []
            var errors: [String] = []
            for path in paths {
                let bytes = itemBytes(path, cache: cache)
                do {
                    try FileManager().trashItem(at: URL(fileURLWithPath: path), resultingItemURL: nil)
                    trashed.append((path, bytes))
                } catch {
                    errors.append("\u{201C}\((path as NSString).lastPathComponent)\u{201D}: \(describe(error))")
                }
            }
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    self.trashing = false
                    for (path, bytes) in trashed {
                        cache.remove(path)
                        if let bytes { cache.adjustAncestors(of: path, by: -bytes) }
                    }
                    self.refreshPanes()
                    if !errors.isEmpty {
                        self.errorReport = ErrorReport(title: "Some items couldn't be moved to the Trash",
                                                       message: errors.prefix(8).joined(separator: "\n"))
                    }
                }
            }
        }
    }

    func requestRename(_ path: String? = nil) {
        guard let path = path ?? (active.selectedPaths.count == 1 ? active.selectedPaths[0] : nil) else { return }
        nameRequest = NameRequest(kind: .rename(path), text: (path as NSString).lastPathComponent)
    }

    func requestNewFolder(in pane: PaneModel? = nil) {
        let folder = (pane ?? active).path
        nameRequest = NameRequest(kind: .newFolder(folder), text: "untitled folder")
    }

    func requestGoTo() {
        nameRequest = NameRequest(kind: .goTo(activeSide), text: active.path)
    }

    func completeNameRequest() {
        guard let request = nameRequest else { return }
        nameRequest = nil
        if case .goTo(let side) = request.kind {
            let path = ((request.text.trimmingCharacters(in: .whitespacesAndNewlines) as NSString)
                .expandingTildeInPath as NSString).standardizingPath
            if isFolder(path) || (fileInfo(at: path) != nil && isFolder((path as NSString).resolvingSymlinksInPath)) {
                pane(side)?.open(path)
            } else {
                errorReport = ErrorReport(title: "That folder can't be found", message: path)
            }
            return
        }
        let name = request.text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !name.isEmpty, name != ".", name != "..", !name.contains("/") else {
            errorReport = ErrorReport(title: "That name can't be used",
                                      message: "Names can't be empty, \u{201C}.\u{201D} or \u{201C}..\u{201D}, or contain \u{201C}/\u{201D}.")
            return
        }
        let manager = FileManager.default
        switch request.kind {
        case .rename(let path):
            let oldName = (path as NSString).lastPathComponent
            guard name != oldName, let folder = parentPath(path) else { return }
            let destination = joinPath(folder, name)
            // A change of case only is allowed: on most Mac volumes that's still the same item.
            if itemExists(destination) && name.lowercased() != oldName.lowercased() {
                errorReport = ErrorReport(title: "\u{201C}\(name)\u{201D} is already taken",
                                          message: "Choose a different name.")
                return
            }
            do {
                try manager.moveItem(atPath: path, toPath: destination)
                cache.transfer(path, to: destination, keepSource: false)
                IconCache.forget(path)
                for pane in [left, right].compactMap({ $0 }) where pane.path == folder {
                    pane.select([destination])
                }
            } catch {
                errorReport = ErrorReport(title: "\u{201C}\(oldName)\u{201D} couldn't be renamed", message: describe(error))
            }
        case .newFolder(let folder):
            let destination = joinPath(folder, name)
            do {
                try manager.createDirectory(atPath: destination, withIntermediateDirectories: false)
                cache.put(destination, bytes: 0)
                for pane in [left, right].compactMap({ $0 }) where pane.path == folder {
                    pane.select([destination])
                }
            } catch {
                errorReport = ErrorReport(title: "The folder couldn't be made", message: describe(error))
            }
        case .goTo:
            break
        }
        refreshPanes()
    }

    private func refreshPanes() {
        left.refresh()
        right?.refresh()
    }

    func shutdown() {
        left.shutdown()
        right?.shutdown()
        cache.save()
    }
}

/// Collects dropped paths from the item providers' callbacks, keeping their order.
private final class PathCollector: @unchecked Sendable {
    private let lock = NSLock()
    private var slots: [String?]

    init(count: Int) { slots = Array(repeating: nil, count: count) }

    func set(_ index: Int, _ path: String) {
        lock.lock(); slots[index] = path; lock.unlock()
    }

    var paths: [String] {
        lock.lock(); defer { lock.unlock() }
        return slots.compactMap { $0 }
    }
}
