import AppKit
import SwiftUI

final class AppDelegate: NSObject, NSApplicationDelegate {
    var onQuit: (() -> Void)?

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }

    func applicationWillTerminate(_ notification: Notification) { onQuit?() }
}

@main
struct DiskScoutApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate
    @StateObject private var model = AppModel()

    var body: some Scene {
        Window("Disk Scout", id: "main") {
            ContentView()
                .environmentObject(model)
                .frame(minWidth: 780, minHeight: 460)
                .onAppear { delegate.onQuit = { [model] in MainActor.assumeIsolated { model.shutdown() } } }
        }
        .defaultSize(width: 1080, height: 700)
        .commands {
            CommandGroup(replacing: .newItem) {}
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
                Button("Home") { model.open(model.home) }
                    .keyboardShortcut("h", modifiers: [.command, .shift])
                Button("Computer") { model.open("/") }
                    .keyboardShortcut("c", modifiers: [.command, .shift])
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
                Toggle("Auto-calculate", isOn: $model.autoCalculate)
                Picker("Depth", selection: $model.depth) {
                    ForEach(1...AppModel.maxDepth, id: \.self) { level in
                        Text("\(level) level\(level == 1 ? "" : "s") deep").tag(level)
                    }
                }
                Divider()
                Button("Open Full Disk Access Settings…") { model.openFullDiskAccessSettings() }
            }
        }
    }
}
