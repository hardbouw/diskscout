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
    @EnvironmentObject private var model: AppModel

    var body: some View {
        NavigationSplitView {
            Sidebar()
                .navigationSplitViewColumnWidth(min: 160, ideal: 190, max: 260)
        } detail: {
            VStack(spacing: 0) {
                FolderHeader()
                Divider()
                if let error = model.loadError {
                    ErrorView(message: error)
                } else {
                    EntryTable()
                }
                Divider()
                StatusBar()
            }
            .navigationTitle(displayName(model.path))
            .navigationSubtitle(model.total.map { formatBytes($0.bytes) } ?? "")
            .toolbar { MainToolbar() }
        }
        .tint(.scout)
    }
}

// MARK: - Sidebar

struct Sidebar: View {
    @EnvironmentObject private var model: AppModel

    var body: some View {
        let selection = Binding<String?>(
            get: { (model.locations + model.volumes).first { $0.path == model.path }?.path },
            set: { if let path = $0, path != model.path { model.open(path) } })
        List(selection: selection) {
            Section("Locations") {
                ForEach(model.locations) { location in
                    Label(location.name, systemImage: location.symbol).tag(Optional(location.path))
                }
            }
            if !model.volumes.isEmpty {
                Section("Volumes") {
                    ForEach(model.volumes) { location in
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
    @EnvironmentObject private var model: AppModel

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
    @EnvironmentObject private var model: AppModel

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
    @EnvironmentObject private var model: AppModel
    @State private var selection = Set<Entry.ID>()
    @State private var sortOrder = [KeyPathComparator(\Entry.sortBytes, order: .reverse)]

    var body: some View {
        let rows = model.entries.sorted(using: sortOrder)
        let known = model.entries.compactMap(\.bytes)
        let maxBytes = known.max() ?? 0
        let shareBase = model.total?.bytes ?? known.reduce(0, +)

        Table(rows, selection: $selection, sortOrder: $sortOrder) {
            TableColumn("Name", value: \.sortName) { entry in
                HStack(spacing: 7) {
                    Image(nsImage: model.icon(for: entry))
                    Text(entry.name)
                        .lineLimit(1)
                        .truncationMode(.middle)
                        .help(entry.error.map { "\(entry.name): \($0)" } ?? entry.name)
                }
            }
            .width(min: 180, ideal: 360)

            TableColumn("Size", value: \.sortBytes) { entry in
                SizeCell(entry: entry, label: model.sizeLabel(for: entry), maxBytes: maxBytes,
                         scanning: model.jobCoversHere && model.job?.current == entry.path)
            }
            .width(min: 120, ideal: 170)

            TableColumn("% of Folder", value: \.sortBytes) { entry in
                if let bytes = entry.bytes, shareBase > 0 {
                    Text(String(format: "%.1f%%", Double(bytes) / Double(shareBase) * 100))
                        .monospacedDigit()
                        .foregroundStyle(.secondary)
                        .frame(maxWidth: .infinity, alignment: .trailing)
                }
            }
            .width(min: 70, ideal: 85)

            TableColumn("Modified", value: \.sortModified) { entry in
                if let modified = entry.modified {
                    Text(modified.formatted(date: .abbreviated, time: .shortened))
                        .foregroundStyle(.secondary)
                }
            }
            .width(min: 110, ideal: 150)
        }
        .contextMenu(forSelectionType: Entry.ID.self) { ids in
            contextMenu(for: ids)
        } primaryAction: { ids in
            if ids.count == 1, let entry = model.entries.first(where: { $0.id == ids.first }) {
                model.openEntry(entry)
            }
        }
        .overlay {
            if model.loading && model.entries.isEmpty {
                ProgressView()
            } else if !model.loading && model.entries.isEmpty {
                Text("This folder is empty.").foregroundStyle(.secondary)
            }
        }
        .onChange(of: model.path) { selection.removeAll() }
    }

    @ViewBuilder
    private func contextMenu(for ids: Set<Entry.ID>) -> some View {
        let chosen = model.entries.filter { ids.contains($0.id) }
        if chosen.count == 1, let entry = chosen.first {
            Button(entry.kind == .folder ? "Open" : "Open with Default App") { model.openEntry(entry) }
            if entry.kind == .folder {
                Button("Calculate Size of \"\(entry.name)\"") { model.startScan(force: true, at: entry.path) }
            }
            Divider()
        }
        if !chosen.isEmpty {
            Button("Show in Finder") { model.revealInFinder(chosen.map(\.path)) }
            Button(chosen.count == 1 ? "Copy Path" : "Copy Paths") { model.copyPaths(chosen.map(\.path)) }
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
    @EnvironmentObject private var model: AppModel
    let message: String

    var body: some View {
        VStack(spacing: 12) {
            Image(systemName: "lock.fill").font(.largeTitle).foregroundStyle(.secondary)
            Text("Couldn't open this folder").font(.headline)
            Text(message)
                .foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
                .frame(maxWidth: 420)
            Button("Open Full Disk Access Settings…") { model.openFullDiskAccessSettings() }
        }
        .padding()
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

// MARK: - Status bar and toolbar

struct StatusBar: View {
    @EnvironmentObject private var model: AppModel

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
                Button("Allow Full Disk Access…") { model.openFullDiskAccessSettings() }
                    .buttonStyle(.link)
                    .help("Lets Disk Scout measure protected folders such as Mail and Safari data")
            }
            Text("\(model.entries.count) item\(model.entries.count == 1 ? "" : "s")")
                .foregroundStyle(.secondary)
        }
        .font(.callout)
        .padding(.horizontal, 12)
        .frame(height: 28)
    }

    private var statusIsError: Bool {
        if let job = model.job, job.path == model.path, case .failed = job.status { return true }
        return false
    }
}

struct MainToolbar: ToolbarContent {
    @EnvironmentObject private var model: AppModel

    var body: some ToolbarContent {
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
            Button { model.reload() } label: { Label("Refresh", systemImage: "arrow.clockwise") }
                .help("Refresh this folder")
            Toggle(isOn: $model.autoCalculate) {
                Label("Auto-calculate", systemImage: "bolt.fill")
            }
            .help("Calculate folder sizes automatically when you open a folder that hasn't been calculated yet")
            Picker(selection: $model.depth) {
                ForEach(1...AppModel.maxDepth, id: \.self) { level in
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
