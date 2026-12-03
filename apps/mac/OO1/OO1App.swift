// OO1App.swift — the OO-1 on a Mac: a window running the OO-1 1.0 kit, its screen, keyboard and sound, an SD
// card from a file (its changes written back to it), power, reset and the page's speeds; and a second window,
// the serial terminal on COM1. The emulator is ooe-6502's core, reached through its C API only (OOEKit over
// components/capi).

import AppKit
import OOEKit
import SwiftUI
import UniformTypeIdentifiers

/// The app's delegate: it owns the emulator, so quitting can write the SD card's changes first.
@MainActor
final class AppDelegate: NSObject, NSApplicationDelegate {
    let emulator = Emulator()

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard let why = emulator.saveForQuit() else { return .terminateNow }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "The SD card's changes weren't saved"
        alert.informativeText = why + "\n\nQuit anyway, and lose them?"
        alert.addButton(withTitle: "Don't Quit")
        alert.addButton(withTitle: "Quit Anyway")
        return alert.runModal() == .alertSecondButtonReturn ? .terminateNow : .terminateCancel
    }

    /// The machine's window closed: the app goes (and saves the card), as the machine stops with its window.
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}

@main
struct OO1App: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate

    var body: some Scene {
        Window("OO-1", id: "oo1") {
            ContentView(emulator: delegate.emulator)
        }
        .defaultSize(width: 960, height: 720)
        .commands { MachineCommands(emulator: delegate.emulator) }
        Window("Serial Terminal", id: "terminal") {
            TerminalWindow(emulator: delegate.emulator)
        }
        .defaultSize(width: 700, height: 520)
    }
}

struct MachineCommands: Commands {
    @ObservedObject var emulator: Emulator
    @Environment(\.openWindow) private var openWindow

    var body: some Commands {
        CommandGroup(replacing: .newItem) {}
        CommandMenu("Machine") {
            Button(emulator.powered ? "Power Off" : "Power On") { emulator.setPower(!emulator.powered) }
                .keyboardShortcut("p", modifiers: [.command, .shift])
            Button("Reset (START)") { emulator.reset() }
                .keyboardShortcut("r", modifiers: [.command, .shift])
                .disabled(!emulator.powered)
            Divider()
            Picker("Clock", selection: $emulator.speed) {
                ForEach(Speed.allCases) { Text($0.title).tag($0) }
            }
            Divider()
            Button("Insert SD Card…") { emulator.choosingCard = true }
                .keyboardShortcut("o")
            Button("Save SD Card") { emulator.saveSdNow() }
                .keyboardShortcut("s")
                .disabled(emulator.sdName == nil)
            Toggle("Write-Protect SD Card", isOn: Binding(get: { emulator.sdProtected }, set: { emulator.setSdProtected($0) }))
                .disabled(emulator.sdName == nil || emulator.sdReadOnly)
            Button("Eject SD Card") { emulator.ejectSd() }
                .keyboardShortcut("e")
                .disabled(emulator.sdName == nil)
            Divider()
            Button("Serial Terminal") { openWindow(id: "terminal") }
                .keyboardShortcut("t", modifiers: [.command, .shift])
        }
    }
}

struct ContentView: View {
    @ObservedObject var emulator: Emulator
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        // The whole content, black: the view letterboxes the picture itself (ScreenView.swift).
        ScreenView(emulator: emulator)
            .frame(minWidth: 640, idealWidth: 960, minHeight: 480, idealHeight: 720)
            .background(Color.black)
            .toolbar {
                ToolbarItemGroup(placement: .navigation) {
                    Toggle(isOn: Binding(get: { emulator.powered }, set: { emulator.setPower($0) })) {
                        Label("Power", systemImage: "power")
                    }
                    .help("The power switch: on is a cold start")
                    Button { emulator.reset() } label: { Label("Reset", systemImage: "arrow.counterclockwise") }
                        .help("START: a hard reset through the north bridge")
                        .disabled(!emulator.powered)
                }
                ToolbarItem(placement: .principal) {
                    Picker("Clock", selection: $emulator.speed) {
                        ForEach(Speed.allCases) { speed in
                            Text(speed == .native ? "Native (\(emulator.nativeMHz))" : speed.title).tag(speed)
                        }
                    }
                    .pickerStyle(.menu)
                    .help("The CPU's clock: the machine's own, a slower one, or as fast as this Mac can")
                }
                ToolbarItemGroup(placement: .primaryAction) {
                    Button { emulator.choosingCard = true } label: { Label("SD Card", systemImage: "sdcard") }
                        .help("Put an SD card image in the slot")
                    if emulator.sdName != nil {
                        Button { emulator.ejectSd() } label: { Label("Eject", systemImage: "eject") }
                            .help("Take the card out, its changes written to its file")
                    }
                    Button { openWindow(id: "terminal") } label: { Label("Terminal", systemImage: "terminal") }
                        .help("The serial terminal: COM1")
                }
            }
            .navigationTitle("OO-1")
            .navigationSubtitle(subtitle)
            .fileImporter(isPresented: $emulator.choosingCard, allowedContentTypes: [.data]) { result in
                if case .success(let url) = result {
                    let scoped = url.startAccessingSecurityScopedResource()
                    defer { if scoped { url.stopAccessingSecurityScopedResource() } }
                    emulator.insertSd(from: url)
                }
            }
            .alert("OO-1", isPresented: Binding(get: { emulator.failure != nil }, set: { if !$0 { emulator.dismissFailure() } })) {
                Button("OK") { emulator.dismissFailure() }
            } message: {
                Text(emulator.failure ?? "")
            }
    }

    private var subtitle: String {
        var parts: [String] = []
        parts.append(emulator.powered ? String(format: "%.2f MHz", emulator.measuredHz / 1e6) : "off")
        if let card = emulator.sdName {
            parts.append("SD: \(card)" + (emulator.sdProtected ? " (protected)" : "") + (emulator.sdBusy ? " ●" : ""))
        }
        return parts.joined(separator: " · ")
    }
}
