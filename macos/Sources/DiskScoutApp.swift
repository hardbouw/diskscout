import AppKit
import SwiftUI

final class AppDelegate: NSObject, NSApplicationDelegate {
    var onQuit: (() -> Void)?
    var queue: CopyQueue?

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }

    /// Asks first if copies are still running.
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard let queue, MainActor.assumeIsolated({ queue.hasUnfinishedWork }) else { return .terminateNow }
        let alert = NSAlert()
        alert.messageText = "Copies or moves are still in progress"
        alert.informativeText = "Quitting stops the current transfer and drops the rest of the queue. "
            + "Finished files are kept; the partly copied file is removed and its original left in place."
        alert.addButton(withTitle: "Keep Going")
        alert.addButton(withTitle: "Quit Anyway")
        guard alert.runModal() == .alertSecondButtonReturn else { return .terminateCancel }
        MainActor.assumeIsolated { queue.stopAllForQuit() }
        return .terminateNow
    }

    func applicationWillTerminate(_ notification: Notification) { onQuit?() }
}

/// A function key as a menu shortcut (F2, F5, F6).
private func functionKey(_ code: Int) -> KeyEquivalent {
    KeyEquivalent(Character(UnicodeScalar(UInt16(code))!))
}

@main
struct DiskScoutApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate
    @StateObject private var workspace = Workspace()

    var body: some Scene {
        Window("Disk Scout", id: "main") {
            ContentView()
                .environmentObject(workspace)
                .environmentObject(workspace.settings)
                .frame(minWidth: 780, minHeight: 460)
                .onAppear {
                    delegate.onQuit = { [workspace] in MainActor.assumeIsolated { workspace.shutdown() } }
                    delegate.queue = workspace.queue
                }
        }
        .defaultSize(width: 1280, height: 720)
        .commands {
            CommandGroup(replacing: .appInfo) { AboutMenuButton() }
            let model = workspace.active
            let selected = model.selection
            CommandGroup(replacing: .newItem) {
                Button("New Folder…") { workspace.requestNewFolder() }
                    .keyboardShortcut("n", modifiers: [.command, .shift])
                    .disabled(model.loadError != nil)
            }
            CommandGroup(after: .newItem) {
                Divider()
                Button("Copy to Other Pane") { workspace.sendToOtherPane(move: false) }
                    .keyboardShortcut(functionKey(NSF5FunctionKey), modifiers: [])
                    .disabled(!workspace.dualPane || selected.isEmpty)
                Button("Move to Other Pane") { workspace.sendToOtherPane(move: true) }
                    .keyboardShortcut(functionKey(NSF6FunctionKey), modifiers: [])
                    .disabled(!workspace.dualPane || selected.isEmpty)
                Button("Swap Panes") { workspace.swapPanes() }
                    .keyboardShortcut("u", modifiers: .command)
                    .disabled(!workspace.dualPane)
                Picker("If an Item Exists", selection: $workspace.conflictChoice) {
                    ForEach(ConflictChoice.allCases) { Text($0.label).tag($0) }
                }
                Divider()
                Button("Rename…") { workspace.requestRename() }
                    .keyboardShortcut(functionKey(NSF2FunctionKey), modifiers: [])
                    .disabled(selected.count != 1)
                Button("Move to Trash") { workspace.moveToTrash() }
                    .keyboardShortcut(.delete, modifiers: .command)
                    .disabled(selected.isEmpty)
                Divider()
                Button("Show in Finder") { workspace.revealInFinder(model.selectedPaths) }
                    .keyboardShortcut("r", modifiers: [.command, .option])
                    .disabled(selected.isEmpty)
            }
            CommandGroup(before: .sidebar) {
                Toggle("Dual Pane", isOn: $workspace.dualPane)
                    .keyboardShortcut("2", modifiers: [.command, .shift])
                Button("Switch to Other Pane") { workspace.switchPane() }
                    .keyboardShortcut(.tab, modifiers: .control)
                    .disabled(!workspace.dualPane)
                Button("Show Same Folder in Other Pane") { workspace.showSameFolderInOtherPane() }
                    .keyboardShortcut("=", modifiers: [.command, .option])
                    .disabled(!workspace.dualPane)
                Toggle("Copy Queue", isOn: $workspace.showQueue)
                    .keyboardShortcut("j", modifiers: [.command, .option])
                Button(workspace.queue.isPaused ? "Resume Copying" : "Pause Copying") { workspace.queue.togglePause() }
                Toggle("Hidden Files", isOn: Binding(get: { model.showHidden }, set: { model.showHidden = $0 }))
                    .keyboardShortcut(".", modifiers: [.command, .shift])
                Divider()
            }
            CommandMenu("Go") {
                Button("Back") { model.goBack() }
                    .keyboardShortcut("[", modifiers: .command)
                    .disabled(!model.canGoBack)
                Button("Forward") { model.goForward() }
                    .keyboardShortcut("]", modifiers: .command)
                    .disabled(!model.canGoForward)
                Button("Enclosing Folder") { model.goUp() }
                    .keyboardShortcut(.upArrow, modifiers: .command)
                    .disabled(model.path == "/")
                Divider()
                Button("Home") { model.open(workspace.home) }
                    .keyboardShortcut("h", modifiers: [.command, .shift])
                Button("Desktop") { model.open(joinPath(workspace.home, "Desktop")) }
                    .keyboardShortcut("d", modifiers: [.command, .shift])
                Button("Documents") { model.open(joinPath(workspace.home, "Documents")) }
                    .keyboardShortcut("o", modifiers: [.command, .shift])
                Button("Downloads") { model.open(joinPath(workspace.home, "Downloads")) }
                    .keyboardShortcut("l", modifiers: [.command, .option])
                Button("Applications") { model.open("/Applications") }
                    .keyboardShortcut("a", modifiers: [.command, .shift])
                Button("Computer") { model.open("/") }
                    .keyboardShortcut("c", modifiers: [.command, .shift])
                Divider()
                Button("Go to Folder…") { workspace.requestGoTo() }
                    .keyboardShortcut("g", modifiers: [.command, .shift])
                Divider()
                Button("Refresh") { model.reload() }
                    .keyboardShortcut("r", modifiers: .command)
            }
            CommandMenu("Sizes") {
                Button(model.jobCoversHere ? "Stop Calculating" : "Calculate Folder Sizes") {
                    model.scanButtonAction()
                }
                .keyboardShortcut("k", modifiers: .command)
                Button("Recalculate Everything Here") { model.startScan(force: true) }
                    .keyboardShortcut("k", modifiers: [.command, .shift])
                Divider()
                Toggle("Auto-calculate", isOn: Binding(
                    get: { workspace.settings.autoCalculate },
                    set: { workspace.settings.autoCalculate = $0 }))
                Picker("Depth", selection: Binding(
                    get: { workspace.settings.depth },
                    set: { workspace.settings.depth = $0 })) {
                    ForEach(1...ScoutSettings.maxDepth, id: \.self) { level in
                        Text("\(level) level\(level == 1 ? "" : "s") deep").tag(level)
                    }
                }
                Divider()
                Button("Open Full Disk Access Settings…") { workspace.openFullDiskAccessSettings() }
            }
        }

        // The shared About page (../AboutKit, synced into Sources/About by aboutkit.py).
        Window("About Disk Scout", id: AboutWindow.id) {
            AboutWindow()
        }
        .defaultSize(width: 440, height: 760)
        .windowResizability(.contentMinSize)
    }
}
