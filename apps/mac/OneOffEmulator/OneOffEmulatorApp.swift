// OneOffEmulatorApp.swift — the One Off Emulator on a Mac: a window running the OO-2 0.12 kit with the latest OODOS's
// card (or the OO-1 1.0 kit, or a machine file: File ▸), its screen, keyboard, mouse, joysticks and sound, an SD card from a file (its changes written back
// to it), power, reset and the machine's speeds, Apple II mode's ROMs and the Disk II (a disk's changes written back
// too), the disk catalog and the CRT look, and Settings' Keyboard pane (Command shortcuts as the machine's Control
// keys: SettingsView.swift); and more windows, the serial terminal on COM1, the Debug window (OODOS's debug lines,
// Machine ▸ Debug Lines, ⇧⌘L, or Window ▸ Debug: DebugView.swift) and the debugger, which close with the machine's.
// Closing the machine's window is quitting: the window stays until the quit is confirmed. The emulator is ooe-6502's core, reached through its C API only (OOEKit over components/capi).

import AppKit
import OOEKit
import SwiftUI
import UniformTypeIdentifiers

/// The app's delegate: it owns the emulator, so quitting can write the SD card's and the disks' changes first.
@MainActor
final class AppDelegate: NSObject, NSApplicationDelegate {
    let emulator = Emulator()

    /// Every way out comes here (⌘Q, the menu, the machine's window closing: ScreenView's close guard). Changes that
    /// can't be written back are asked about; Don't Quit leaves everything, the machine's window included, as it was.
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        let why = emulator.saveForQuit()
        guard !why.isEmpty else { return .terminateNow }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Some changes aren't saved"
        alert.informativeText = why.joined(separator: "\n\n") + "\n\nQuit anyway, and lose them?"
        alert.addButton(withTitle: "Don't Quit")
        alert.addButton(withTitle: "Quit Anyway")
        return alert.runModal() == .alertSecondButtonReturn ? .terminateNow : .terminateCancel
    }

    /// The machine's window doesn't close by itself (ScreenView asks to quit instead), so this is for the side
    /// windows' sake only: with the machine's window gone the app has gone too.
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}

@main
struct OneOffEmulatorApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate

    var body: some Scene {
        Window("One Off Emulator", id: "main") {
            ContentView(emulator: delegate.emulator)
        }
        .defaultSize(width: 960, height: 720)
        .commands { MachineCommands(emulator: delegate.emulator) }
        Window("Serial Terminal", id: "terminal") {
            TerminalWindow(emulator: delegate.emulator)
        }
        .defaultSize(width: 700, height: 520)
        // Machine ▸ Debug Lines and Window ▸ Debug (⇧⌘L): OODOS's debug lines, out of COM1's (DebugView.swift).
        Window("Debug", id: "debug") {
            DebugWindow(emulator: delegate.emulator)
        }
        .defaultSize(width: 760, height: 420)
        Window("Debugger", id: "debugger") {
            DebuggerWindow(emulator: delegate.emulator)
        }
        .defaultSize(width: 600, height: 620)
        Window("Front Panel", id: "panel") {
            PanelWindow(emulator: delegate.emulator)
        }
        .defaultSize(width: 880, height: 300)
        .windowResizability(.contentSize)
        Settings {
            SettingsView(emulator: delegate.emulator)
        }
    }
}

/// The About box: the standard panel, titled with the app's display name, with the products' statement
/// (NSHumanReadableCopyright, project.yml) whole as its credits, its source a link. The panel's own title would be
/// the bundle name (OOE6502), and its copyright line cuts a long statement off, so neither is used: the bundle name
/// stays, as the executable's, with the support folder and the defaults (the bundle identifier's) where they are.
@MainActor
enum AboutPanel {
    static var name: String {
        Bundle.main.object(forInfoDictionaryKey: "CFBundleDisplayName") as? String ?? "One Off Emulator"
    }

    /// The version, with the pre-release label (Kit/AppVersion.swift).
    static var version: AppVersion { AppVersion(info: Bundle.main.infoDictionary ?? [:]) }

    static var statement: String {
        Bundle.main.object(forInfoDictionaryKey: "NSHumanReadableCopyright") as? String ?? ""
    }

    static func show() {
        let centred = NSMutableParagraphStyle()
        centred.alignment = .center
        let credits = NSMutableAttributedString(string: statement, attributes: [
            .font: NSFont.systemFont(ofSize: NSFont.smallSystemFontSize),
            .foregroundColor: NSColor.labelColor,
            .paragraphStyle: centred,
        ])
        let text = statement as NSString
        let at = text.range(of: "https://")
        if at.location != NSNotFound {
            let range = NSRange(location: at.location, length: text.length - at.location)
            if let url = URL(string: text.substring(with: range)) { credits.addAttribute(.link, value: url, range: range) }
        }
        var options: [NSApplication.AboutPanelOptionKey: Any] = [
            .applicationName: name,
            .credits: credits,
            NSApplication.AboutPanelOptionKey(rawValue: "Copyright"): "",
        ]
        // A pre-release: "Version 1.3.1 beta (build)". A release leaves the panel its own, from the bundle.
        if version.isPrerelease {
            options[.applicationVersion] = version.shown
            options[.version] = version.build
        }
        NSApp.orderFrontStandardAboutPanel(options: options)
        NSApp.activate()
    }
}

struct MachineCommands: Commands {
    @ObservedObject var emulator: Emulator
    @Environment(\.openWindow) private var openWindow

    var body: some Commands {
        CommandGroup(replacing: .appInfo) {
            Button("About \(AboutPanel.name)") { AboutPanel.show() }
        }
        CommandGroup(replacing: .newItem) {
            Button(MachineChoice.menuTitle(MachineChoice.oo2Kit)) { emulator.switchMachine(to: .oo2) }
            Button(MachineChoice.menuTitle(MachineChoice.oo1Kit)) { emulator.switchMachine(to: .oo1) }
            Button("Open Machine File…") { emulator.choosingMachine = true }
                .keyboardShortcut("o", modifiers: [.command, .shift])
        }
        CommandMenu("Machine") {
            Button(emulator.powered ? "Power Off" : "Power On") { emulator.setPower(!emulator.powered) }
                .keyboardShortcut("p", modifiers: [.command, .shift])
            Button("Reset (START)") { emulator.reset() }
                .keyboardShortcut("r", modifiers: [.command, .shift])
                .disabled(!emulator.powered)
            // The OO-2's Break: the USB keyboard's Pause, which a Mac's keyboard hasn't got (F15 is Pause too).
            Button("Break") { emulator.sendBreak() }
                .keyboardShortcut(".", modifiers: [.command])
                .disabled(!emulator.powered || !emulator.is65816)
            Divider()
            Picker("Clock", selection: $emulator.speed) {
                ForEach(emulator.speeds) { Text($0.title).tag($0) }
            }
            Divider()
            Button("Insert SD Card…") { emulator.choosingCard = true }
                .keyboardShortcut("o")
                .disabled(!emulator.machine.hasSd)
            Button("Save SD Card") { emulator.saveSdNow() }
                .keyboardShortcut("s")
                .disabled(emulator.sdName == nil)
            Button("Save SD Card As…") { emulator.saveSdAs() }
                .keyboardShortcut("s", modifiers: [.command, .shift])
                .disabled(emulator.sdName == nil)
            Toggle("Write-Protect SD Card", isOn: Binding(get: { emulator.sdProtected }, set: { emulator.setSdProtected($0) }))
                .disabled(emulator.sdName == nil || emulator.sdReadOnly)
            Button("Eject SD Card") { emulator.ejectSd() }
                .keyboardShortcut("e")
                .disabled(emulator.sdName == nil)
            // The catalog's cards are the OO-1's (oo-1/catalogs/): none boots the OO-2.
            Button("SD Card from the Catalog…") { emulator.catalog = CatalogRequest(slot: .sd) }
                .disabled(!emulator.machine.hasSd || emulator.is65816)
            Button("Fresh OODOS Card…") { emulator.freshOodosCard() }
                .disabled(emulator.choice?.isOO2 != true || emulator.cardFetching)
            Divider()
            Toggle("Joystick Keys", isOn: Binding(get: { emulator.joysticks.keysOn }, set: { emulator.setJoystickKeys($0) }))
                .keyboardShortcut("j", modifiers: [.command, .shift])
            Divider()
            Button("Serial Terminal") { openWindow(id: "terminal") }
                .keyboardShortcut("t", modifiers: [.command, .shift])
            Button("Debug Lines") { openWindow(id: "debug") }
                .keyboardShortcut("l", modifiers: [.command, .shift])
            Button("Debugger") { openWindow(id: "debugger") }
                .keyboardShortcut("d", modifiers: [.command, .shift])
            Button("Front Panel") { openWindow(id: "panel") }
                .keyboardShortcut("f", modifiers: [.command, .shift])
                .disabled(!emulator.hasPanel)
        }
        CommandMenu("Apple II") {
            Button("Load IIe ROMs…") { emulator.choosingRoms = true }
                .disabled(!emulator.hasApple)
            Button("IIe ROM from the Catalog…") { emulator.catalog = CatalogRequest(slot: .iieRom) }
                .disabled(!emulator.hasApple)
            Menu("Other ROMs from the Catalog") {
                Button("Character ROM…") { emulator.catalog = CatalogRequest(slot: .iieChars) }
                Button("Disk II Boot PROM…") { emulator.catalog = CatalogRequest(slot: .disk2Boot) }
                Button("Disk II Sequencer PROM…") { emulator.catalog = CatalogRequest(slot: .disk2Seq) }
            }
            .disabled(emulator.cartridge == nil)
            Button("Eject IIe ROMs") { emulator.ejectRoms() }
                .disabled(emulator.cartridge == nil)
            Divider()
            Button("Start Apple IIe") { emulator.startApple() }
                .disabled(emulator.cartridge == nil || !emulator.powered)
            Button("Reset (Control-Reset)") { emulator.appleReset(reboot: false) }
                .disabled(!emulator.appleMode)
            Button("Reboot (Control-Open Apple-Reset)") { emulator.appleReset(reboot: true) }
                .disabled(!emulator.appleMode)
            Divider()
            ForEach(0..<2, id: \.self) { d in
                Menu(driveTitle(d)) {
                    Button("Insert Disk…") {
                        emulator.diskDrive = d
                        emulator.choosingDisk = true
                    }
                    .disabled(!emulator.hasDiskII)
                    Button("Disk from the Catalog…") { emulator.catalog = CatalogRequest(slot: .disk, drive: d) }
                        .disabled(!emulator.hasDiskII)
                    Button("Save Disk As…") { emulator.saveDiskAs(d) }
                        .disabled(emulator.drives[d].info == nil)
                    Toggle("Write-Protect", isOn: Binding(get: { emulator.drives[d].info?.writeProtected ?? false },
                                                         set: { emulator.setDiskProtect(d, $0) }))
                        .disabled(emulator.drives[d].info == nil || emulator.disks[d]?.readOnly == true)
                    Button("Eject Disk") { emulator.ejectDisk(d) }
                        .disabled(emulator.drives[d].info == nil)
                }
            }
        }
        CommandGroup(after: .toolbar) {
            Toggle("CRT Look", isOn: $emulator.crt)
                .keyboardShortcut("k", modifiers: [.command, .shift])
        }
    }

    private func driveTitle(_ d: Int) -> String {
        "Drive \(d + 1)" + (emulator.drives[d].name.map { ": \($0)" } ?? "")
    }
}

/// The OO-2's keyboard's Caps Lock light, beside the power: the machine's, not the Mac's.
struct CapsLamp: View {
    var on: Bool

    var body: some View {
        HStack(spacing: 4) {
            Circle()
                .fill(on ? Color.green : Color.secondary.opacity(0.25))
                .frame(width: 8, height: 8)
            Text("CAPS").font(.system(size: 10, weight: .semibold, design: .monospaced))
                .foregroundStyle(on ? Color.primary : Color.secondary)
        }
        .padding(.horizontal, 4)
        .help("The machine's Caps Lock light (its keyboard's, not this Mac's)")
        .accessibilityElement(children: .ignore)
        .accessibilityIdentifier("caps-lamp")
        .accessibilityLabel(on ? "CAPS on" : "CAPS off")
        .accessibilityValue(on ? "on" : "off")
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
                    if emulator.hasCapsLamp {
                        CapsLamp(on: emulator.capsLight)
                    }
                }
                ToolbarItem(placement: .principal) {
                    Picker("Clock", selection: $emulator.speed) {
                        ForEach(emulator.speeds) { speed in
                            Text(speed == .native ? "Native (\(emulator.nativeMHz))" : speed.title).tag(speed)
                        }
                    }
                    .pickerStyle(.menu)
                    .help("The CPU's clock: the machine's own, a slower one, or as fast as this Mac can")
                }
                ToolbarItemGroup(placement: .primaryAction) {
                    Button { emulator.choosingCard = true } label: { Label("SD Card", systemImage: "sdcard") }
                        .help("Put an SD card image in the slot")
                        .disabled(!emulator.machine.hasSd)
                    if emulator.sdName != nil {
                        Button { emulator.ejectSd() } label: { Label("Eject", systemImage: "eject") }
                            .help("Take the card out, its changes written to its file")
                    }
                    Button { openWindow(id: "terminal") } label: { Label("Terminal", systemImage: "terminal") }
                        .help("The serial terminal: COM1")
                    Button { openWindow(id: "debugger") } label: { Label("Debugger", systemImage: "ladybug") }
                        .help("The debugger: registers, the disassembly, memory, breakpoints and the bus trace")
                }
            }
            .navigationTitle(AboutPanel.version.windowTitle(machine: emulator.choice?.title ?? "OO-2"))
            .navigationSubtitle(subtitle)
            .fileImporter(isPresented: $emulator.choosingCard, allowedContentTypes: [.data]) { result in
                if case .success(let url) = result {
                    let scoped = url.startAccessingSecurityScopedResource()
                    defer { if scoped { url.stopAccessingSecurityScopedResource() } }
                    emulator.insertSd(from: url)
                }
            }
            .background(Color.clear.fileImporter(isPresented: $emulator.choosingRoms, allowedContentTypes: [.data],
                                                 allowsMultipleSelection: true) { result in
                if case .success(let urls) = result {
                    let scoped = urls.map { $0.startAccessingSecurityScopedResource() }
                    defer { for (url, s) in zip(urls, scoped) where s { url.stopAccessingSecurityScopedResource() } }
                    emulator.loadRoms(urls)
                }
            })
            .background(Color.clear.fileImporter(isPresented: $emulator.choosingDisk, allowedContentTypes: Emulator.diskTypes) { result in
                if case .success(let url) = result {
                    let scoped = url.startAccessingSecurityScopedResource()
                    defer { if scoped { url.stopAccessingSecurityScopedResource() } }
                    emulator.insertDisk(emulator.diskDrive, from: url)
                }
            })
            .background(Color.clear.fileImporter(isPresented: $emulator.choosingMachine, allowedContentTypes: Emulator.machineTypes) { result in
                if case .success(let url) = result {
                    let scoped = url.startAccessingSecurityScopedResource()
                    defer { if scoped { url.stopAccessingSecurityScopedResource() } }
                    emulator.openMachineFile(url)
                }
            })
            .sheet(item: $emulator.catalog) { request in
                CatalogSheet(emulator: emulator, request: request)
            }
            .alert("One Off Emulator", isPresented: Binding(get: { emulator.failure != nil }, set: { if !$0 { emulator.dismissFailure() } })) {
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
        if let note = emulator.cardNote { parts.append(note) }
        parts += emulator.appleSubtitle
        if emulator.powered && emulator.halted { parts.append("halted") }
        return parts.joined(separator: " · ")
    }
}
