// OO1App.swift — the OO-1 on a Mac, stage 1: one window running the OO-1 1.0 kit, its screen, keyboard and
// sound, an SD card from a file, power, reset and the page's speeds. The emulator is ooe-6502's core, reached
// through its C API only (OOEKit over components/capi).

import OOEKit
import SwiftUI
import UniformTypeIdentifiers

@main
struct OO1App: App {
    @StateObject private var emulator = Emulator()

    var body: some Scene {
        Window("OO-1", id: "oo1") {
            ContentView(emulator: emulator)
        }
        .defaultSize(width: 960, height: 760)
        .commands {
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
            }
        }
    }
}

struct ContentView: View {
    @ObservedObject var emulator: Emulator
    @State private var choosingCard = false

    var body: some View {
        ScreenView(emulator: emulator)
            .aspectRatio(CGSize(width: Machine.videoWidth, height: Machine.videoHeight), contentMode: .fit)
            .frame(minWidth: 640, minHeight: 480)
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
                    .pickerStyle(.segmented)
                    .help("The CPU's clock: the machine's own, a slower one, or as fast as this Mac can")
                }
                ToolbarItemGroup(placement: .primaryAction) {
                    Button { choosingCard = true } label: { Label("SD Card", systemImage: "sdcard") }
                        .help("Put an SD card image in the slot")
                    if emulator.sdName != nil {
                        Button { emulator.ejectSd() } label: { Label("Eject", systemImage: "eject") }
                            .help("Take the card out (its changes are not saved yet)")
                    }
                }
            }
            .navigationTitle("OO-1")
            .navigationSubtitle(subtitle)
            .fileImporter(isPresented: $choosingCard, allowedContentTypes: [.data]) { result in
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
        if let card = emulator.sdName { parts.append("SD: \(card)" + (emulator.sdBusy ? " ●" : "")) }
        return parts.joined(separator: " · ")
    }
}
