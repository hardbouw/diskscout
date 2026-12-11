import AppKit
import SwiftUI

extension Color {
    /// The Disk Scout green, darkened in Light Mode so it stays readable.
    static let scout = Color(nsColor: NSColor(name: nil) { appearance in
        appearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
            ? NSColor(red: 0.773, green: 0.953, blue: 0.427, alpha: 1)
            : NSColor(red: 0.30, green: 0.50, blue: 0.07, alpha: 1)
    })
}

struct ContentView: View {
    @EnvironmentObject private var workspace: Workspace
    @FocusState private var focusedSide: PaneSide?

    var body: some View {
        NavigationSplitView {
            Sidebar()
                .navigationSplitViewColumnWidth(min: 160, ideal: 190, max: 260)
        } detail: {
            VStack(spacing: 0) {
                if workspace.showQueue {
                    VSplitView {
                        panes
                            .frame(minHeight: 240, idealHeight: 470, maxHeight: .infinity)
                        QueueView(queue: workspace.queue)
                            .frame(minHeight: 160, idealHeight: 240, maxHeight: .infinity)
                    }
                } else {
                    panes
                    if let job = workspace.queue.runningJob {
                        Divider()
                        QueueBar(job: job)
                    }
                }
            }
            .navigationTitle(displayName(workspace.active.path))
            .navigationSubtitle(workspace.active.total.map { formatBytes($0.bytes) } ?? "")
            .toolbar { MainToolbar() }
        }
        .tint(.scout)
        .onChange(of: focusedSide) { _, side in
            if let side { workspace.activate(side) }
        }
        .onChange(of: workspace.activeSide) { _, side in
            if focusedSide != nil && focusedSide != side { focusedSide = side }
        }
        .modifier(OperationDialogs())
    }

    @ViewBuilder
    private var panes: some View {
        if workspace.dualPane, let right = workspace.right {
            HSplitView {
                PaneView(focus: $focusedSide).environmentObject(workspace.left)
                    .frame(minWidth: 340, maxWidth: .infinity)
                PaneView(focus: $focusedSide).environmentObject(right)
                    .frame(minWidth: 340, maxWidth: .infinity)
            }
        } else {
            PaneView(focus: $focusedSide).environmentObject(workspace.left)
        }
    }
}

/// One folder: header, listing and status bar.
struct PaneView: View {
    @EnvironmentObject private var workspace: Workspace
    @EnvironmentObject private var pane: PaneModel
    var focus: FocusState<PaneSide?>.Binding

    var body: some View {
        let isActive = workspace.activeSide == pane.side
        VStack(spacing: 0) {
            FolderHeader()
                .background(workspace.dualPane && isActive ? Color.scout.opacity(0.08) : Color.clear)
                .overlay(alignment: .top) {
                    if workspace.dualPane && isActive {
                        Rectangle().fill(Color.scout).frame(height: 2)
                    }
                }
                .contentShape(Rectangle())
                .onTapGesture {
                    workspace.activate(pane.side)
                    focus.wrappedValue = pane.side
                }
            Divider()
            if let error = pane.loadError {
                ErrorView(message: error)
            } else {
                EntryTable(focus: focus)
            }
            Divider()
            StatusBar()
        }
        .onChange(of: pane.selection) { _, selection in
            if pane.selectionChangedByApp {
                pane.selectionChangedByApp = false
            } else if !selection.isEmpty {
                workspace.activate(pane.side)
            }
        }
    }
}

// MARK: - Sidebar

struct Sidebar: View {
    @EnvironmentObject private var workspace: Workspace

    var body: some View {
        let active = workspace.active
        let selection = Binding<String?>(
            get: { (workspace.locations + workspace.volumes).first { $0.path == active.path }?.path },
            set: { if let path = $0, path != active.path { active.open(path) } })
        List(selection: selection) {
            Section("Locations") {
                ForEach(workspace.locations) { location in
                    Label(location.name, systemImage: location.symbol).tag(Optional(location.path))
                }
            }
            if !workspace.volumes.isEmpty {
                Section("Volumes") {
                    ForEach(workspace.volumes) { location in
                        Label(location.name, systemImage: location.symbol).tag(Optional(location.path))
                    }
                }
            }
        }
        .listStyle(.sidebar)
    }
}

// MARK: - Header

struct FolderHeader: View {
    @EnvironmentObject private var model: PaneModel

    var body: some View {
        HStack(alignment: .bottom, spacing: 16) {
            VStack(alignment: .leading, spacing: 6) {
                HStack(alignment: .firstTextBaseline, spacing: 10) {
                    Text(displayName(model.path))
                        .font(.title2.weight(.semibold))
                        .lineLimit(1)
                        .truncationMode(.middle)
                    if let total = model.total {
                        Text(formatBytes(total.bytes))
                            .font(.title3.monospacedDigit())
                            .foregroundStyle(Color.scout)
                            .help("Total size, calculated \(formatAge(total.at))")
                    }
                }
                PathBar()
            }
            Spacer(minLength: 12)
            if let volume = model.volume {
                VolumeGauge(volume: volume)
            }
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 12)
    }
}

struct PathBar: View {
    @EnvironmentObject private var model: PaneModel

    var body: some View {
        let parts = model.path.split(separator: "/").map(String.init)
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 3) {
                crumb("Computer", path: "/", isLast: parts.isEmpty)
                ForEach(Array(parts.enumerated()), id: \.offset) { index, part in
                    Image(systemName: "chevron.compact.right")
                        .font(.caption2)
                        .foregroundStyle(.tertiary)
                    crumb(part, path: "/" + parts[0...index].joined(separator: "/"), isLast: index == parts.count - 1)
                }
            }
        }
        .font(.caption)
    }

    private func crumb(_ title: String, path: String, isLast: Bool) -> some View {
        Button(title) { model.open(path) }
            .buttonStyle(.plain)
            .foregroundStyle(isLast ? Color.primary : Color.secondary)
            .disabled(isLast)
    }
}

struct VolumeGauge: View {
    let volume: VolumeInfo

    var body: some View {
        let used = Double(volume.total - volume.available) / Double(volume.total)
        VStack(alignment: .trailing, spacing: 5) {
            Text("\(formatBytes(volume.available)) available of \(formatBytes(volume.total))")
                .font(.caption.monospacedDigit())
                .foregroundStyle(.secondary)
            Gauge(value: min(1, max(0, used))) { EmptyView() }
                .gaugeStyle(.accessoryLinearCapacity)
                .tint(used > 0.9 ? .orange : .scout)
                .frame(width: 180)
        }
        .help("Available includes space macOS can free up automatically, as in Finder.")
    }
}

// MARK: - Table

struct EntryTable: View {
    @EnvironmentObject private var workspace: Workspace
    @EnvironmentObject private var model: PaneModel
    var focus: FocusState<PaneSide?>.Binding
    @State private var sortOrder = [KeyPathComparator(\Entry.sortBytes, order: .reverse)]
    @State private var dropTargeted = false

    var body: some View {
        let rows = model.entries.sorted(using: sortOrder)
        let known = model.entries.compactMap(\.bytes)
        let maxBytes = known.max() ?? 0
        let shareBase = model.total?.bytes ?? known.reduce(0, +)

        Table(of: Entry.self, selection: $model.selection, sortOrder: $sortOrder) {
            TableColumn("Name", value: \.sortName) { entry in
                HStack(spacing: 7) {
                    Image(nsImage: IconCache.icon(for: entry.path))
                    Text(entry.name)
                        .lineLimit(1)
                        .truncationMode(.middle)
                        .help(entry.error.map { "\(entry.name): \($0)" } ?? entry.name)
                }
            }
            .width(min: 140, ideal: 220)

            TableColumn("Size", value: \.sortBytes) { entry in
                SizeCell(entry: entry, label: model.sizeLabel(for: entry), maxBytes: maxBytes,
                         scanning: model.jobCoversHere && model.job?.current == entry.path)
            }
            .width(min: 100, ideal: 130)

            TableColumn("% of Folder", value: \.sortBytes) { entry in
                if let bytes = entry.bytes, shareBase > 0 {
                    Text(String(format: "%.1f%%", Double(bytes) / Double(shareBase) * 100))
                        .monospacedDigit()
                        .foregroundStyle(.secondary)
                        .frame(maxWidth: .infinity, alignment: .trailing)
                }
            }
            .width(min: 55, ideal: 65)

            TableColumn("Modified", value: \.sortModified) { entry in
                if let modified = entry.modified {
                    Text(modified.formatted(date: .abbreviated, time: .shortened))
                        .foregroundStyle(.secondary)
                }
            }
            .width(min: 90, ideal: 130)
        } rows: {
            ForEach(rows) { entry in
                TableRow(entry)
                    .itemProvider { NSItemProvider(contentsOf: URL(fileURLWithPath: entry.path)) }
            }
        }
        .focused(focus, equals: model.side)
        .onKeyPress(.tab) {
            guard workspace.dualPane else { return .ignored }
            workspace.switchPane()
            focus.wrappedValue = workspace.activeSide
            return .handled
        }
        .onKeyPress(.return) {
            let chosen = model.entries.filter { model.selection.contains($0.id) }
            if chosen.count == 1, let entry = chosen.first {
                workspace.openEntry(entry, in: model)
            } else {
                chosen.forEach { workspace.openEntry($0, in: model) }
            }
            return chosen.isEmpty ? .ignored : .handled
        }
        .onKeyPress(.delete) {
            guard model.path != "/" else { return .ignored }
            model.goUp()
            return .handled
        }
        .contextMenu(forSelectionType: Entry.ID.self) { ids in
            contextMenu(for: ids)
        } primaryAction: { ids in
            if ids.count == 1, let entry = model.entries.first(where: { $0.id == ids.first }) {
                workspace.openEntry(entry, in: model)
            }
        }
        .onCopyCommand {
            model.selectedPaths.compactMap { NSItemProvider(contentsOf: URL(fileURLWithPath: $0)) }
        }
        .onPasteCommand(of: [.fileURL]) { _ in
            workspace.pasteFiles(into: model)
        }
        .onDrop(of: [.fileURL], isTargeted: $dropTargeted) { providers in
            guard model.loadError == nil, !model.path.isEmpty else { return false }
            return workspace.acceptDrop(providers, into: model.path)
        }
        .overlay {
            if model.loading && model.entries.isEmpty {
                ProgressView()
            } else if !model.loading && model.entries.isEmpty {
                Text("This folder is empty.").foregroundStyle(.secondary)
            }
        }
        .overlay {
            if dropTargeted {
                RoundedRectangle(cornerRadius: 4)
                    .strokeBorder(Color.scout, lineWidth: 3)
                    .allowsHitTesting(false)
            }
        }
    }

    @ViewBuilder
    private func contextMenu(for ids: Set<Entry.ID>) -> some View {
        let chosen = model.entries.filter { ids.contains($0.id) }
        let paths = chosen.map(\.path)
        let other = workspace.other(than: model)
        if chosen.count == 1, let entry = chosen.first {
            Button(entry.kind == .folder ? "Open" : "Open with Default App") { workspace.openEntry(entry, in: model) }
            if entry.kind == .folder {
                if let other {
                    Button("Open in Other Pane") { other.open(entry.path) }
                }
                Button("Calculate Size of \"\(entry.name)\"") { model.startScan(force: true, at: entry.path) }
            }
            Divider()
        }
        if !chosen.isEmpty {
            if let other {
                Button("Copy to \u{201C}\(displayName(other.path))\u{201D}") {
                    workspace.sendToOtherPane(paths, from: model, move: false)
                }
                Button("Move to \u{201C}\(displayName(other.path))\u{201D}") {
                    workspace.sendToOtherPane(paths, from: model, move: true)
                }
                Divider()
            }
            Button("Copy") { workspace.copyFiles(paths) }
            if chosen.count == 1 {
                Button("Rename…") { workspace.requestRename(paths[0]) }
            }
            Button("Move to Trash") { workspace.moveToTrash(paths, from: model) }
            Divider()
            Button("Show in Finder") { workspace.revealInFinder(paths) }
            Button(chosen.count == 1 ? "Copy Path" : "Copy Paths") { workspace.copyPaths(paths) }
        } else {
            Button("New Folder…") { workspace.requestNewFolder(in: model) }
            Button(model.showHidden ? "Hide Hidden Files" : "Show Hidden Files") { model.showHidden.toggle() }
            Button("Paste") { workspace.pasteFiles(into: model) }
                .disabled(!workspace.canPaste)
        }
    }
}

struct SizeCell: View {
    let entry: Entry
    let label: String
    let maxBytes: Int64
    let scanning: Bool

    var body: some View {
        HStack(spacing: 8) {
            if let bytes = entry.bytes, maxBytes > 0 {
                GeometryReader { geometry in
                    ZStack(alignment: .leading) {
                        Capsule().fill(Color.secondary.opacity(0.18))
                        Capsule().fill(Color.scout)
                            .frame(width: max(2, geometry.size.width * CGFloat(Double(bytes) / Double(maxBytes))))
                    }
                }
                .frame(height: 4)
                .help(entry.sizedAt.map { "Calculated \(formatAge($0))" } ?? "")
            } else {
                Spacer()
            }
            Text(label)
                .monospacedDigit()
                .foregroundStyle(entry.bytes == nil ? (scanning ? Color.scout : Color.secondary) : Color.primary)
                .frame(minWidth: 72, alignment: .trailing)
        }
    }
}

struct ErrorView: View {
    @EnvironmentObject private var workspace: Workspace
    let message: String

    var body: some View {
        VStack(spacing: 12) {
            Image(systemName: "lock.fill").font(.largeTitle).foregroundStyle(.secondary)
            Text("Couldn't open this folder").font(.headline)
            Text(message)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
                .frame(maxWidth: 420)
            Button("Open Full Disk Access Settings…") { workspace.openFullDiskAccessSettings() }
        }
        .padding()
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

// MARK: - Status bar and toolbar

struct StatusBar: View {
    @EnvironmentObject private var workspace: Workspace
    @EnvironmentObject private var model: PaneModel

    var body: some View {
        HStack(spacing: 8) {
            if model.jobIsActive {
                ProgressView().controlSize(.small)
            }
            Text(model.statusText)
                .lineLimit(1)
                .truncationMode(.middle)
                .foregroundStyle(statusIsError ? Color.red : Color.secondary)
            Spacer()
            if model.showsAccessHint && model.loadError == nil {
                Button("Allow Full Disk Access…") { workspace.openFullDiskAccessSettings() }
                    .buttonStyle(.link)
                    .help("Lets Disk Scout measure protected folders such as Mail and Safari data")
            }
            Text(countText)
                .foregroundStyle(.secondary)
        }
        .font(.callout)
        .padding(.horizontal, 12)
        .frame(height: 28)
    }

    private var countText: String {
        let count = model.entries.count
        let items = "\(count.formatted()) item\(count == 1 ? "" : "s")"
        let selected = model.selection.count
        return selected > 0 ? "\(selected.formatted()) of \(items) selected" : items
    }

    private var statusIsError: Bool {
        if let job = model.job, job.path == model.path, case .failed = job.status { return true }
        return false
    }
}

/// The running copy or move, shown under the panes while the queue panel is hidden.
struct QueueBar: View {
    @EnvironmentObject private var workspace: Workspace
    let job: CopyJob

    var body: some View {
        HStack(spacing: 10) {
            Text("\(job.operation.presentParticiple) \(job.title)")
                .lineLimit(1)
                .truncationMode(.middle)
            ProgressView(value: job.fraction)
                .frame(maxWidth: 220)
            Text(job.statusLine(paused: workspace.queue.isPaused))
                .foregroundStyle(.secondary)
                .lineLimit(1)
                .monospacedDigit()
            Spacer()
            Button("Show Queue") { workspace.showQueue = true }
            Button("Stop") { workspace.queue.cancel(job) }
        }
        .font(.callout)
        .controlSize(.small)
        .padding(.horizontal, 12)
        .frame(height: 30)
    }
}

/// Asks about names that are taken, asks for new names, and reports errors.
struct OperationDialogs: ViewModifier {
    @EnvironmentObject private var workspace: Workspace

    func body(content: Content) -> some View {
        content
            .confirmationDialog(workspace.conflict?.title ?? "",
                                isPresented: present(\.conflict),
                                titleVisibility: .visible,
                                presenting: workspace.conflict) { prompt in
                Button("Keep Both") { workspace.resolve(prompt, with: .keepBoth) }
                Button("Replace") { workspace.resolve(prompt, with: .replace) }
                Button("Skip") { workspace.resolve(prompt, with: .skip) }
                Button("Cancel", role: .cancel) { workspace.resolve(prompt, with: nil) }
            } message: { prompt in
                Text("Folders with the same name are merged. Replace overwrites files that exist in both; "
                     + "Skip keeps the existing files and \(prompt.operation.verb.lowercased())s only the new ones; "
                     + "Keep Both adds a number to the new item's name. "
                     + "Set File › If an Item Exists to stop being asked.")
            }
            .alert(workspace.nameRequest?.title ?? "",
                   isPresented: present(\.nameRequest),
                   presenting: workspace.nameRequest) { request in
                TextField("Name", text: Binding(
                    get: { workspace.nameRequest?.text ?? "" },
                    set: { workspace.nameRequest?.text = $0 }))
                Button(request.actionTitle) { workspace.completeNameRequest() }
                    .keyboardShortcut(.defaultAction)
                Button("Cancel", role: .cancel) { workspace.nameRequest = nil }
            }
            .alert(workspace.errorReport?.title ?? "",
                   isPresented: present(\.errorReport),
                   presenting: workspace.errorReport) { _ in
                Button("OK") { workspace.errorReport = nil }
            } message: { report in
                Text(report.message)
            }
    }

    private func present<Value>(_ keyPath: ReferenceWritableKeyPath<Workspace, Value?>) -> Binding<Bool> {
        Binding(get: { workspace[keyPath: keyPath] != nil },
                set: { if !$0 { workspace[keyPath: keyPath] = nil } })
    }
}

struct MainToolbar: ToolbarContent {
    @EnvironmentObject private var workspace: Workspace
    @EnvironmentObject private var settings: ScoutSettings

    var body: some ToolbarContent {
        let model = workspace.active
        ToolbarItemGroup(placement: .navigation) {
            ControlGroup {
                Button { model.goBack() } label: { Label("Back", systemImage: "chevron.left") }
                    .disabled(!model.canGoBack)
                    .help("Back")
                Button { model.goForward() } label: { Label("Forward", systemImage: "chevron.right") }
                    .disabled(!model.canGoForward)
                    .help("Forward")
            }
            Button { model.goUp() } label: { Label("Enclosing Folder", systemImage: "arrow.up") }
                .disabled(model.path == "/")
                .help("Enclosing folder")
        }
        ToolbarItemGroup(placement: .primaryAction) {
            Toggle(isOn: $workspace.dualPane) {
                Label("Dual Pane", systemImage: "rectangle.split.2x1")
            }
            Toggle(isOn: $workspace.showQueue) {
                Label("Copy Queue", systemImage: "list.bullet.rectangle")
            }
            .help("Show the copy queue: progress, speed and the status of every file (⌥⌘J)")
            .help("Show two folders side by side, to copy or move files between them")
            if workspace.dualPane {
                Button { workspace.sendToOtherPane(move: false) } label: {
                    Label("Copy to Other Pane", systemImage: workspace.activeSide == .left
                          ? "arrow.right.square" : "arrow.left.square")
                }
                .disabled(model.selection.isEmpty)
                .help("Copy the selected items to the other pane's folder (F5)")
                Button { workspace.sendToOtherPane(move: true) } label: {
                    Label("Move to Other Pane", systemImage: workspace.activeSide == .left
                          ? "arrow.right.square.fill" : "arrow.left.square.fill")
                }
                .disabled(model.selection.isEmpty)
                .help("Move the selected items to the other pane's folder (F6)")
                Button { workspace.swapPanes() } label: {
                    Label("Swap Panes", systemImage: "arrow.left.arrow.right")
                }
                .help("Swap the folders in the two panes (⌘U)")
            }
            Button { workspace.requestNewFolder() } label: { Label("New Folder", systemImage: "folder.badge.plus") }
                .disabled(model.loadError != nil || model.path.isEmpty)
                .help("Make a new folder in the active pane's folder (⇧⌘N)")
            Button { model.reload() } label: { Label("Refresh", systemImage: "arrow.clockwise") }
                .help("Refresh this folder")
            Toggle(isOn: $settings.autoCalculate) {
                Label("Auto-calculate", systemImage: "bolt.fill")
            }
            .help("Calculate folder sizes automatically when you open a folder that hasn't been calculated yet")
            Picker(selection: $settings.depth) {
                ForEach(1...ScoutSettings.maxDepth, id: \.self) { level in
                    Text("\(level) level\(level == 1 ? "" : "s") deep").tag(level)
                }
            } label: {
                Label("Depth", systemImage: "square.3.layers.3d.down.right")
            }
            .pickerStyle(.menu)
            .help("Also remember the sizes of subfolders this many levels down, so opening them is instant")
            Button { model.scanButtonAction() } label: {
                if model.jobCoversHere {
                    Label("Stop", systemImage: "stop.fill")
                } else {
                    Label(model.hasMissingSizes ? "Calculate Sizes" : "Recalculate",
                          systemImage: model.hasMissingSizes ? "sum" : "arrow.triangle.2.circlepath")
                }
            }
            .labelStyle(.titleAndIcon)
            .disabled(model.folderEntries.isEmpty && !model.jobCoversHere)
            .help(model.jobCoversHere ? "Stop calculating" : "Calculate the size of every folder here")
        }
    }
}

/// "About Disk Scout" in the app menu: opens the shared About page in its own window.
struct AboutMenuButton: View {
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        Button("About Disk Scout") { openWindow(id: AboutWindow.id) }
    }
}

/// The About page shared by all of Hardus's apps (AboutKit), in Disk Scout's colours: the system's
/// light or dark window colours with the Disk Scout green.
struct AboutWindow: View {
    static let id = "about"

    var body: some View {
        AboutView(
            version: Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "",
            theme: AboutTheme(background: Color(nsColor: .windowBackgroundColor), text: Color(nsColor: .labelColor), accent: .scout)
        )
        .frame(minWidth: 380, minHeight: 480)
    }
}
