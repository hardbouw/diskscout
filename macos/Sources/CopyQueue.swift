// The copy queue, brought over from FileCopier (retired 2026-12-06).
import Foundation
import Observation

/// One file or folder in a job, as shown in the status table.
@Observable
@MainActor
final class FileTask: Identifiable {
    let id: Int
    let item: CopyItem
    var state: TaskState = .pending
    var bytesCopied: Int64 = 0

    init(id: Int, item: CopyItem) {
        self.id = id
        self.item = item
    }

    var fraction: Double {
        item.size > 0 ? min(1, Double(bytesCopied) / Double(item.size)) : 0
    }
}

/// One user copy action: a set of sources copied into one destination folder.
@Observable
@MainActor
final class CopyJob: Identifiable {
    enum Phase: Equatable {
        case scanning, waiting, running, finished, cancelled
        case error(String)
    }

    let id = UUID()
    let sources: [URL]
    let destination: URL
    let policy: ConflictPolicy
    let operation: TransferOperation
    var phase: Phase = .scanning
    var startedAt: Date?
    var finishedAt: Date?
    var bytesPerSecond: Double = 0

    private(set) var tasks: [FileTask] = []
    private(set) var totalBytes: Int64 = 0
    /// Bytes of files that reached any final state (copied, skipped, failed, cancelled).
    private(set) var processedBytes: Int64 = 0
    /// Bytes of files that were actually copied.
    private(set) var copiedBytes: Int64 = 0
    private(set) var currentIndex: Int?
    private(set) var currentBytes: Int64 = 0
    private(set) var doneCount = 0
    private(set) var skippedCount = 0
    private(set) var failedCount = 0
    private(set) var cancelledCount = 0

    init(sources: [URL], destination: URL, policy: ConflictPolicy, operation: TransferOperation) {
        self.sources = sources
        self.destination = destination
        self.policy = policy
        self.operation = operation
    }

    // MARK: Derived

    var title: String {
        sources.count == 1 ? sources[0].lastPathComponent : "\(sources.count) items"
    }

    var finishedCount: Int { doneCount + skippedCount + failedCount + cancelledCount }

    var problemCount: Int { skippedCount + failedCount + cancelledCount }

    var currentTask: FileTask? { currentIndex.map { tasks[$0] } }

    var isFinished: Bool {
        switch phase {
        case .finished, .cancelled, .error: true
        case .scanning, .waiting, .running: false
        }
    }

    var canCancel: Bool { !isFinished }

    var canRetry: Bool {
        switch phase {
        case .error: true
        case .finished, .cancelled: tasks.isEmpty || failedCount + cancelledCount > 0
        case .scanning, .waiting, .running: false
        }
    }

    var fraction: Double {
        if totalBytes > 0 {
            return min(1, Double(processedBytes + currentBytes) / Double(totalBytes))
        }
        return tasks.isEmpty ? 0 : Double(finishedCount) / Double(tasks.count)
    }

    var remainingSeconds: Double? {
        guard phase == .running, bytesPerSecond > 1 else { return nil }
        let remaining = totalBytes - processedBytes - currentBytes
        return remaining > 0 ? Double(remaining) / bytesPerSecond : nil
    }

    // MARK: Updates

    func load(_ scan: ScanResult) {
        tasks = scan.items.enumerated().map { FileTask(id: $0.offset, item: $0.element) }
        totalBytes = scan.totalBytes
        processedBytes = 0
        copiedBytes = 0
        doneCount = 0
        skippedCount = 0
        failedCount = 0
        cancelledCount = 0
        currentIndex = nil
        currentBytes = 0
    }

    func apply(_ snapshot: CopyChannel.Snapshot) {
        for update in snapshot.updates {
            setState(tasks[update.index], update.state, bytes: update.bytes)
        }
        if let current = snapshot.current, tasks[current.index].state == .copying {
            tasks[current.index].bytesCopied = current.bytes
            currentIndex = current.index
            currentBytes = current.bytes
        }
    }

    func finish(cancelled: Bool) {
        for task in tasks where !task.state.isFinished {
            setState(task, .cancelled, bytes: 0)
        }
        phase = cancelled ? .cancelled : .finished
        finishedAt = .now
        currentIndex = nil
        currentBytes = 0
        bytesPerSecond = 0
    }

    /// Puts failed and cancelled items back in line. Returns false if there was nothing to retry.
    func resetForRetry() -> Bool {
        var any = false
        for task in tasks {
            switch task.state {
            case .failed, .cancelled:
                setState(task, .pending, bytes: 0)
                any = true
            default:
                break
            }
        }
        finishedAt = nil
        return any
    }

    private func setState(_ task: FileTask, _ newState: TaskState, bytes: Int64) {
        if task.state.isFinished { count(task.state, size: task.item.size, sign: -1) }
        task.state = newState
        task.bytesCopied = bytes
        if newState.isFinished { count(newState, size: task.item.size, sign: 1) }

        if newState == .copying {
            currentIndex = task.id
            currentBytes = 0
        } else if currentIndex == task.id {
            currentIndex = nil
            currentBytes = 0
        }
    }

    private func count(_ state: TaskState, size: Int64, sign: Int) {
        processedBytes += Int64(sign) * size
        switch state {
        case .done:
            doneCount += sign
            copiedBytes += Int64(sign) * size
        case .skipped: skippedCount += sign
        case .failed: failedCount += sign
        case .cancelled: cancelledCount += sign
        case .pending, .copying: break
        }
    }
}

extension CopyJob {
    func statusLine(paused: Bool) -> String {
        switch phase {
        case .scanning:
            return "Scanning…"
        case .waiting:
            return "Waiting · \(tasks.count) items, \(formatBytes(totalBytes))"
        case .running:
            var parts = [
                "\(finishedCount) of \(tasks.count) items",
                "\(formatBytes(processedBytes + currentBytes)) of \(formatBytes(totalBytes))",
            ]
            if paused { return "Paused · " + parts.joined(separator: " · ") }
            if bytesPerSecond > 1 { parts.append("\(formatBytes(Int64(bytesPerSecond)))/s") }
            if let eta = remainingSeconds { parts.append("\(formatDuration(eta)) left") }
            return parts.joined(separator: " · ")
        case .finished, .cancelled:
            var parts = ["\(doneCount) \(operation.pastTense.lowercased())"]
            if skippedCount > 0 { parts.append("\(skippedCount) skipped") }
            if failedCount > 0 { parts.append("\(failedCount) failed") }
            if cancelledCount > 0 { parts.append("\(cancelledCount) cancelled") }
            if let startedAt, let finishedAt {
                parts.append("in \(formatDuration(finishedAt.timeIntervalSince(startedAt)))")
            }
            return (phase == .cancelled ? "Cancelled · " : "Done · ") + parts.joined(separator: " · ")
        case .error(let message):
            return message
        }
    }
}

/// Runs copy jobs one at a time, in the order they were added.
///
/// Each job is scanned in the background as soon as it's added, then waits its turn.
/// The running job's worker reports through a `CopyChannel`, which this class drains
/// ten times a second to update the per-file status shown in the UI.
@Observable
@MainActor
final class CopyQueue {
    private(set) var jobs: [CopyJob] = []
    var selectedJobID: CopyJob.ID?
    private(set) var isPaused = false

    @ObservationIgnored private var activeJob: CopyJob?
    @ObservationIgnored private var activeChannel: CopyChannel?
    @ObservationIgnored private var pollTask: Task<Void, Never>?
    @ObservationIgnored private var lastSample: (date: Date, bytes: Int64)?

    var selectedJob: CopyJob? { jobs.first { $0.id == selectedJobID } }
    var hasUnfinishedWork: Bool { jobs.contains { !$0.isFinished } }
    var hasFinishedJobs: Bool { jobs.contains { $0.isFinished } }
    var runningJob: CopyJob? { jobs.first { $0.phase == .running } }

    // MARK: Actions

    /// Called when a job's worker stops (finished or cancelled while running), so the
    /// panes and remembered folder sizes can catch up.
    @ObservationIgnored var onJobFinished: ((CopyJob) -> Void)?

    @discardableResult
    func enqueue(sources: [URL], destination: URL, policy: ConflictPolicy, operation: TransferOperation) -> CopyJob? {
        guard !sources.isEmpty else { return nil }
        let job = CopyJob(sources: sources, destination: destination, policy: policy, operation: operation)
        jobs.append(job)
        // Follow the new job unless the user is watching one that's running.
        if selectedJob?.phase != .running { selectedJobID = job.id }
        scan(job)
        return job
    }

    func cancel(_ job: CopyJob) {
        switch job.phase {
        case .running:
            activeChannel?.cancel()  // the poll loop finishes the job once the worker stops
        case .scanning, .waiting:
            job.finish(cancelled: true)
        case .finished, .cancelled, .error:
            break
        }
    }

    func retry(_ job: CopyJob) {
        switch job.phase {
        case .error:
            scan(job)
        case .cancelled where job.tasks.isEmpty:
            scan(job)
        case .finished, .cancelled:
            guard job.resetForRetry() else { return }
            job.phase = .waiting
            startNextIfIdle()
        case .scanning, .waiting, .running:
            break
        }
    }

    func remove(_ job: CopyJob) {
        guard job.phase != .running else { return }
        if !job.isFinished { job.finish(cancelled: true) }
        jobs.removeAll { $0.id == job.id }
        if selectedJobID == job.id { selectedJobID = jobs.last?.id }
    }

    func clearFinished() {
        jobs.removeAll { $0.isFinished }
        if selectedJob == nil { selectedJobID = jobs.last?.id }
    }

    func togglePause() {
        isPaused.toggle()
        activeChannel?.setPaused(isPaused)
        if !isPaused { startNextIfIdle() }
    }

    /// Called on quit: stops everything and waits briefly so the partial file is cleaned up.
    func stopAllForQuit() {
        for job in jobs where job.phase == .scanning || job.phase == .waiting {
            job.finish(cancelled: true)
        }
        guard let channel = activeChannel else { return }
        channel.cancel()
        let deadline = Date().addingTimeInterval(3)
        while !channel.isFinished, Date() < deadline {
            Thread.sleep(forTimeInterval: 0.05)
        }
    }

    // MARK: Running

    private func scan(_ job: CopyJob) {
        job.phase = .scanning
        let sources = job.sources
        let destination = job.destination
        let policy = job.policy
        let operation = job.operation
        Task {
            let result = await Task.detached(priority: .userInitiated) {
                Result { try CopyScanner.scan(sources: sources, into: destination, policy: policy, operation: operation) }
            }.value
            guard job.phase == .scanning else { return }  // cancelled or removed meanwhile
            switch result {
            case .success(let scan):
                job.load(scan)
                job.phase = .waiting
                startNextIfIdle()
            case .failure(let error):
                job.phase = .error(error.localizedDescription)
            }
        }
    }

    private func startNextIfIdle() {
        guard activeJob == nil, !isPaused,
              let job = jobs.first(where: { $0.phase == .waiting })
        else { return }

        let work = job.tasks
            .filter { $0.state == .pending }
            .map { WorkItem(index: $0.id, item: $0.item) }
        let channel = CopyChannel()
        let policy = job.policy
        let operation = job.operation

        job.phase = .running
        job.startedAt = .now
        job.finishedAt = nil
        activeJob = job
        activeChannel = channel
        lastSample = nil

        // copyfile() blocks, so it gets a real thread rather than the async task pool.
        DispatchQueue.global(qos: .userInitiated).async {
            CopyWorker.run(work, policy: policy, operation: operation, channel: channel)
        }
        startPolling()
    }

    private func startPolling() {
        guard pollTask == nil else { return }
        pollTask = Task { [weak self] in
            while !Task.isCancelled {
                try? await Task.sleep(for: .milliseconds(100))
                guard let self, self.poll() else { break }
            }
        }
    }

    /// Applies the worker's latest updates. Returns false once there's nothing left to watch.
    private func poll() -> Bool {
        guard let job = activeJob, let channel = activeChannel else {
            pollTask = nil
            return false
        }
        let snapshot = channel.drain()
        job.apply(snapshot)
        updateSpeed(of: job)

        if snapshot.finished {
            job.finish(cancelled: channel.isCancelled)
            onJobFinished?(job)
            activeJob = nil
            activeChannel = nil
            startNextIfIdle()
            if activeJob == nil {
                pollTask = nil
                return false
            }
        }
        return true
    }

    private func updateSpeed(of job: CopyJob) {
        let now = Date()
        let bytes = job.copiedBytes + job.currentBytes
        if let last = lastSample {
            let elapsed = now.timeIntervalSince(last.date)
            if elapsed > 0 {
                let instant = Double(max(0, bytes - last.bytes)) / elapsed
                job.bytesPerSecond = job.bytesPerSecond == 0 ? instant : job.bytesPerSecond * 0.85 + instant * 0.15
            }
        }
        lastSample = (now, bytes)
    }
}
