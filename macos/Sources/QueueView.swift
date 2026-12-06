// The copy queue panel, brought over from FileCopier (retired 2026-12-06).
import AppKit
import SwiftUI

/// Bottom panel: the list of copy jobs on the left, the selected job's files on the right.
struct QueueView: View {
    @Bindable var queue: CopyQueue
    @EnvironmentObject private var workspace: Workspace

    var body: some View {
        VStack(spacing: 0) {
            header
            Divider()
            if queue.jobs.isEmpty {
                ContentUnavailableView {
                    Label("Nothing in the Queue", systemImage: "tray")
                } description: {
                    Text("Select files and press F5 to copy or F6 to move to the other pane, or drag files onto a pane from Finder or the other pane.")
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            } else {
                HSplitView {
                    JobListView(queue: queue)
                        .frame(minWidth: 240, idealWidth: 330, maxWidth: 520, maxHeight: .infinity)
                    Group {
                        if let job = queue.selectedJob {
                            JobDetailView(job: job).id(job.id)
                        } else {
                            Text("Select a copy job to see its files")
                                .foregroundStyle(.secondary)
                        }
                    }
                    .frame(minWidth: 380, maxWidth: .infinity, maxHeight: .infinity)
                }
            }
        }
    }

    private var header: some View {
        HStack(spacing: 10) {
            Text("Copy Queue").font(.headline)
            if queue.isPaused {
                Text("Paused")
                    .font(.caption.bold())
                    .padding(.horizontal, 6)
                    .padding(.vertical, 2)
                    .background(Color.orange.opacity(0.25), in: Capsule())
            }
            Spacer()
            Button {
                queue.togglePause()
            } label: {
                Label(queue.isPaused ? "Resume" : "Pause", systemImage: queue.isPaused ? "play.fill" : "pause.fill")
            }
            Picker("If an item exists", selection: $workspace.conflictChoice) {
                ForEach(ConflictChoice.allCases) { Text($0.label).tag($0) }
            }
            .pickerStyle(.menu)
            .fixedSize()
            .help("What to do when an item with the same name is already in the destination. Folders are merged.")
            Button("Clear Finished") { queue.clearFinished() }
                .disabled(!queue.hasFinishedJobs)
            Button { workspace.showQueue = false } label: { Image(systemName: "chevron.down") }
                .buttonStyle(.borderless)
                .help("Hide the copy queue (⌥⌘J)")
        }
        .controlSize(.small)
        .padding(.horizontal, 10)
        .padding(.vertical, 6)
    }
}

// MARK: - Job list

private struct JobListView: View {
    @Bindable var queue: CopyQueue

    var body: some View {
        List(queue.jobs, selection: $queue.selectedJobID) { job in
            JobRow(job: job, queue: queue)
                .contextMenu {
                    if job.canCancel { Button("Cancel") { queue.cancel(job) } }
                    if job.canRetry { Button("Retry Failed Items") { queue.retry(job) } }
                    Button("Show Destination in Finder") {
                        NSWorkspace.shared.activateFileViewerSelecting([job.destination])
                    }
                    if job.isFinished {
                        Divider()
                        Button("Remove from List") { queue.remove(job) }
                    }
                }
        }
    }
}

private struct JobRow: View {
    let job: CopyJob
    let queue: CopyQueue

    var body: some View {
        VStack(alignment: .leading, spacing: 3) {
            HStack(spacing: 6) {
                PhaseIcon(job: job)
                Text(job.title)
                    .fontWeight(.medium)
                    .lineLimit(1)
                    .truncationMode(.middle)
                Spacer(minLength: 4)
                if job.canCancel {
                    Button { queue.cancel(job) } label: { Image(systemName: "xmark.circle.fill") }
                        .help("Cancel")
                }
                if job.canRetry {
                    Button { queue.retry(job) } label: { Image(systemName: "arrow.clockwise.circle.fill") }
                        .help("Retry failed items")
                }
                if job.isFinished {
                    Button { queue.remove(job) } label: { Image(systemName: "minus.circle") }
                        .help("Remove from list")
                }
            }
            .buttonStyle(.borderless)

            Text("\(job.operation.verb) to \(job.destination.path)")
                .font(.caption)
                .foregroundStyle(.secondary)
                .lineLimit(1)
                .truncationMode(.middle)

            switch job.phase {
            case .scanning:
                ProgressView().progressViewStyle(.linear)
            case .error:
                EmptyView()
            default:
                ProgressView(value: job.fraction)
            }

            Text(job.statusLine(paused: queue.isPaused))
                .font(.caption)
                .foregroundStyle(statusColor)
                .lineLimit(2)
        }
        .padding(.vertical, 4)
    }

    private var statusColor: Color {
        if case .error = job.phase { return .red }
        return job.failedCount > 0 ? .red : .secondary
    }
}

private struct PhaseIcon: View {
    let job: CopyJob

    var body: some View {
        switch job.phase {
        case .scanning:
            Image(systemName: "magnifyingglass").foregroundStyle(.secondary)
        case .waiting:
            Image(systemName: "clock").foregroundStyle(.secondary)
        case .running:
            Image(systemName: "arrow.right.circle.fill").foregroundStyle(.blue)
        case .finished:
            if job.failedCount > 0 {
                Image(systemName: "exclamationmark.triangle.fill").foregroundStyle(.orange)
            } else {
                Image(systemName: "checkmark.circle.fill").foregroundStyle(.green)
            }
        case .cancelled:
            Image(systemName: "stop.circle").foregroundStyle(.secondary)
        case .error:
            Image(systemName: "exclamationmark.octagon.fill").foregroundStyle(.red)
        }
    }
}

// MARK: - Job detail (per-file status)

private enum TaskFilter: String, CaseIterable, Identifiable {
    case all, remaining, copied, issues

    var id: String { rawValue }

    @MainActor
    func title(for job: CopyJob) -> String {
        switch self {
        case .all: "All (\(job.tasks.count))"
        case .remaining: "Remaining (\(job.tasks.count - job.finishedCount))"
        case .copied: "\(job.operation.pastTense) (\(job.doneCount))"
        case .issues: "Issues (\(job.problemCount))"
        }
    }

    func includes(_ state: TaskState) -> Bool {
        switch (self, state) {
        case (.all, _): true
        case (.remaining, _): !state.isFinished
        case (.copied, .done): true
        case (.issues, .skipped), (.issues, .failed), (.issues, .cancelled): true
        default: false
        }
    }
}

private struct JobDetailView: View {
    let job: CopyJob
    @State private var filter: TaskFilter = .all

    private var visibleTasks: [FileTask] {
        filter == .all ? job.tasks : job.tasks.filter { filter.includes($0.state) }
    }

    var body: some View {
        VStack(spacing: 0) {
            HStack(spacing: 8) {
                if let current = job.currentTask {
                    Image(systemName: "doc.on.doc").foregroundStyle(.blue)
                    Text("\(job.operation.presentParticiple) \(current.item.displayPath)")
                        .lineLimit(1)
                        .truncationMode(.middle)
                } else {
                    Text(job.title).fontWeight(.medium)
                    Text("→ \(job.destination.path)")
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                        .truncationMode(.middle)
                }
                Spacer(minLength: 8)
                Picker("Show", selection: $filter) {
                    ForEach(TaskFilter.allCases) { filter in
                        Text(filter.title(for: job)).tag(filter)
                    }
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .fixedSize()
            }
            .controlSize(.small)
            .padding(.horizontal, 8)
            .padding(.vertical, 6)

            Divider()

            if job.phase == .scanning {
                ProgressView("Scanning…")
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
            } else if case .error(let message) = job.phase {
                ContentUnavailableView("Couldn't Start", systemImage: "exclamationmark.octagon", description: Text(message))
            } else {
                Table(visibleTasks) {
                    TableColumn("Status") { task in StatusCell(task: task, operation: job.operation) }
                        .width(min: 110, ideal: 140, max: 180)
                    TableColumn("Item") { task in ItemCell(item: task.item) }
                        .width(min: 160, ideal: 360)
                    TableColumn("Size") { task in
                        Text(task.item.kind == .file ? formatBytes(task.item.size) : "--")
                            .foregroundStyle(.secondary)
                            .monospacedDigit()
                    }
                    .width(min: 60, ideal: 80, max: 110)
                    TableColumn("Details") { task in DetailCell(task: task) }
                        .width(min: 100, ideal: 220)
                }
            }
        }
    }
}

private struct StatusCell: View {
    let task: FileTask
    let operation: TransferOperation

    var body: some View {
        switch task.state {
        case .pending:
            status("Queued", "clock", .secondary)
        case .copying:
            HStack(spacing: 6) {
                ProgressView(value: task.fraction)
                    .progressViewStyle(.linear)
                    .frame(width: 60)
                Text(task.fraction.formatted(.percent.precision(.fractionLength(0))))
                    .font(.caption)
                    .monospacedDigit()
            }
        case .done:
            status(task.item.kind == .directory ? "Created" : operation.pastTense, "checkmark.circle.fill", .green)
        case .skipped:
            status("Skipped", "arrow.uturn.right.circle.fill", .orange)
        case .failed:
            status("Failed", "xmark.octagon.fill", .red)
        case .cancelled:
            status("Cancelled", "minus.circle", .secondary)
        }
    }

    private func status(_ text: String, _ symbol: String, _ color: Color) -> some View {
        HStack(spacing: 5) {
            Image(systemName: symbol).foregroundStyle(color)
            Text(text)
        }
    }
}

private struct ItemCell: View {
    let item: CopyItem

    var body: some View {
        HStack(spacing: 6) {
            Image(systemName: symbol).foregroundStyle(.secondary)
            Text(item.displayPath)
                .lineLimit(1)
                .truncationMode(.middle)
        }
        .help(item.source.path)
    }

    private var symbol: String {
        switch item.kind {
        case .directory, .wholeFolder: "folder"
        case .symlink: "arrow.turn.up.right"
        case .file: "doc"
        }
    }
}

private struct DetailCell: View {
    let task: FileTask

    var body: some View {
        switch task.state {
        case .skipped(let reason), .failed(let reason):
            Text(reason)
                .foregroundStyle(.secondary)
                .lineLimit(1)
                .help(reason)
        case .copying where task.item.size > 0:
            Text("\(formatBytes(task.bytesCopied)) of \(formatBytes(task.item.size))")
                .foregroundStyle(.secondary)
                .monospacedDigit()
        default:
            Text("")
        }
    }
}
