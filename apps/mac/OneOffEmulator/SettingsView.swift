// SettingsView.swift — the app's Settings (⌘,): the Keyboard pane, the Command- and Option-arrows sent to the machine
// as Home, End, Page Up, Page Down and Ctrl+← and → (OOEKit's ArrowKeyMap), and the Command shortcuts sent to it as
// Control keys (OOEKit's CommandKeyMap; ScreenView.swift sends both).
//
// First the arrows: a switch for each, on by default (⇧⌘↑ and ⇧⌘↓, Shift with the Page keys, among them), apart from
// the Command shortcuts' master switch; and for ⌥⇧←
// and ⌥⇧→ a choice each, Alt+Shift with the arrow (as on a PC keyboard: the default) or Ctrl+Shift (a word
// selected), which is the chord off or on. Then a
// master switch, then a row for each Command shortcut the app doesn't use (the defaults first): on or off, and
// the Control key it sends (Ctrl+A to Ctrl+Z). Below, the app's own shortcuts, greyed: they stay the app's. Each change is kept at once
// (Emulator.commandKeys). The rows' identifiers are for the UI tests: `cmdkeys-on`, `cmdkey-<id>` (the shortcut's
// switch: `cmdkey-z`, `cmdkey-shift-z`) and `cmdkey-<id>-sends` (its picker); `arrowkey-<id>` for an arrow's switch (`arrowkey-cmd-left`)
// or its choice (`arrowkey-opt-shift-left`).
//
// The Controllers pane (ooe-6502 issue 65; OOEKit's Controllers.swift has the rules): the connected game controllers
// on the left, each with its gamepad and joystick; the chosen one's on the right: its gamepad (1-4, None, or
// automatic: the lowest free), its joystick (1-2, None or automatic), its face buttons by place or by letter, a
// picture of the pad whose buttons light as they are pressed, each labelled with what it is on the OO-2's pad, the
// remap table (each of its buttons to one of the card's, or none) and Reset to Default. Each change is kept at once,
// by the controller. Identifiers: `controller-<n>` (the list's rows, from 1: the value says its gamepad and
// joystick), `controller-gamepad`, `controller-joystick`, `controller-face`, `controller-picture`,
// `controller-pressed` (the line under it: what the card has pressed), `remap-<button>` (`remap-east`) and
// `controller-reset`.

//
// The Machine pane (ooe-6502 issue 114): CPU 1, the dual-816 card's second CPU, off by default (Emulator.cpu1), and
// whether the machine open has its socket. It takes effect at the next power on. Identifier: `cpu1-switch`.
//
// The Display pane (ooe-6502 issue 175, the owner's option B): the screen's three choices, each with a line saying what
// it does, each kept at once (Emulator's crt, scaling and phosphor; Display in Emulator.swift): CRT Look, the same
// setting as View ▸ CRT Look (⇧⌘K); Scaling, Integer (the default), Sharp or Stretch (OOEKit's ScreenFit); and
// Phosphor, Colour (the default) or a monochrome monitor's, P1, P3 or P4, in the web page's colours, with the look on
// or off. Identifiers: `crt-switch`, `scaling` and `phosphor` (the choices are their titles).

import AppKit
import OOEKit
import SwiftUI

struct SettingsView: View {
    @ObservedObject var emulator: Emulator

    var body: some View {
        TabView {
            KeyboardSettings(emulator: emulator)
                .frame(width: 520, height: 720)
                .tabItem { Label("Keyboard", systemImage: "keyboard") }
            ControllersSettings(pads: emulator.pads)
                .frame(width: 720, height: 640)
                .tabItem { Label("Controllers", systemImage: "gamecontroller") }
            MachineSettings(emulator: emulator)
                .frame(width: 520, height: 240)
                .tabItem { Label("Machine", systemImage: "cpu") }
            DisplaySettings(emulator: emulator)
                .frame(width: 560, height: 400)
                .tabItem { Label("Display", systemImage: "display") }
        }
    }
}

struct KeyboardSettings: View {
    @ObservedObject var emulator: Emulator

    private static let letters = Array("ABCDEFGHIJKLMNOPQRSTUVWXYZ")
    /// The rows: those on by default first (Undo, Redo, Cut, Copy, Paste, Select All, Find, New), then the rest.
    private static let order: [CommandChord] = {
        let first = [CommandChord("z"), CommandChord("z", shift: true), CommandChord("y"), CommandChord("x"),
                     CommandChord("c"), CommandChord("v"), CommandChord("a"), CommandChord("f"), CommandChord("n")]
        return first + CommandKeyMap.mappable.filter { !first.contains($0) }
    }()

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            arrows
            Divider().padding(.vertical, 2)
            Toggle("Send Command shortcuts to the machine as Control keys",
                   isOn: Binding(get: { emulator.commandKeys.on }, set: { emulator.commandKeys.on = $0 }))
                .accessibilityIdentifier("cmdkeys-on")
            Text("While the machine's screen has the keys, each shortcut that is on goes to the machine as the Control key beside it (⌘Z as Ctrl+Z: Undo in EDIT and BASIC). One that is off, or anywhere else, stays the Mac's.")
                .font(.callout)
                .foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
            // A plain stack, not a List: every row is there at once (a List makes only the rows it shows).
            ScrollView {
                VStack(alignment: .leading, spacing: 6) {
                    Text("Shortcuts").font(.headline)
                    ForEach(Self.order) { chord in
                        row(chord)
                    }
                    Divider().padding(.vertical, 4)
                    Text("The app's own (not mapped)").font(.headline)
                    ForEach(CommandKeyMap.appShortcuts) { s in
                        HStack {
                            Text(s.keys).frame(width: 90, alignment: .leading)
                            Text(s.action)
                            Spacer()
                        }
                        .foregroundStyle(.tertiary)
                        .accessibilityElement(children: .combine)
                        .accessibilityIdentifier("cmdkey-app-\(s.keys)")
                    }
                }
                .padding(.horizontal, 4)
            }
            HStack {
                Spacer()
                Button("Restore Defaults") {
                    emulator.arrowKeys = .defaults
                    emulator.commandKeys = .defaults
                }
                    .accessibilityIdentifier("cmdkeys-defaults")
            }
        }
        .padding(16)
    }

    /// The arrows: ⌘← ⌘→ ⌥← in the first column, ⌘↑ ⌘↓ ⌥→ in the second, then ⇧⌘↑ and ⇧⌘↓ (Shift+Page Up and Down,
    /// OODOS's console looking back), each with the key it sends.
    private var arrows: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text("Arrows as Home, End and Page keys").font(.headline)
            Grid(alignment: .leading, horizontalSpacing: 24, verticalSpacing: 4) {
                GridRow { arrow(.commandLeft); arrow(.commandUp) }
                GridRow { arrow(.commandRight); arrow(.commandDown) }
                GridRow { arrow(.optionLeft); arrow(.optionRight) }
                GridRow { arrow(.commandShiftUp); arrow(.commandShiftDown) }
            }
            optionShift(.optionShiftLeft)
            optionShift(.optionShiftRight)
            Text("While the machine's screen has the keys, each that is on goes to the machine as the key beside it, with Shift if it is held (⇧⌘← is Shift+Home: selecting in EDIT). ⇧⌘↑ and ⇧⌘↓ look back through OODOS's console and forward again, as Shift+Page Up and Shift+Page Down do. ⌥⇧← and ⌥⇧→ go as you choose: Alt+Shift with the arrow, as a PC keyboard sends them (EDIT's Compare copies a difference across with them), or Ctrl+Shift, selecting a word. The keyboard's own Home, End and Page keys work as ever. On a Mac ⌘↑ and ⌘↓ usually mean the top and bottom of a document; fn+↑ and fn+↓ are Page Up and Page Down, and still are.")
                .font(.callout)
                .foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
        }
    }

    private func arrow(_ chord: ArrowChord) -> some View {
        Toggle(isOn: Binding(get: { emulator.arrowKeys.isOn(chord) }, set: { emulator.arrowKeys.setOn(chord, $0) })) {
            HStack(spacing: 6) {
                Text(chord.title).lineLimit(1).fixedSize().frame(width: 36, alignment: .leading)
                Image(systemName: "arrow.right").foregroundStyle(.secondary)
                Text(chord.sends).lineLimit(1).fixedSize()
            }
        }
        .frame(width: 220, alignment: .leading)
        .accessibilityIdentifier("arrowkey-\(chord.id)")
    }

    /// ⌥⇧← or ⌥⇧→: Alt+Shift with the arrow (the chord off, as on a PC keyboard) or Ctrl+Shift (on, a word selected).
    private func optionShift(_ chord: ArrowChord) -> some View {
        HStack(spacing: 6) {
            Text(chord.title).lineLimit(1).fixedSize().frame(width: 40, alignment: .leading)
            Image(systemName: "arrow.right").foregroundStyle(.secondary)
            Picker(chord.title, selection: Binding(get: { emulator.arrowKeys.isOn(chord) },
                                                   set: { emulator.arrowKeys.setOn(chord, $0) })) {
                Text("\(chord.unmapped ?? "") (as on a PC keyboard)").tag(false)
                Text("\(chord.sends) (select by word)").tag(true)
            }
            .labelsHidden()
            .frame(width: 280)
            .accessibilityIdentifier("arrowkey-\(chord.id)")
            Spacer()
        }
    }

    private func row(_ chord: CommandChord) -> some View {
        HStack {
            Toggle(chord.title, isOn: Binding(get: { emulator.commandKeys.isOn(chord) },
                                              set: { emulator.commandKeys.setOn(chord, $0) }))
                .frame(width: 90, alignment: .leading)
                .accessibilityIdentifier("cmdkey-\(chord.id)")
            Image(systemName: "arrow.right").foregroundStyle(.secondary)
            Picker("Sends", selection: Binding(get: { Character(emulator.commandKeys.target(chord).uppercased()) },
                                               set: { emulator.commandKeys.setTarget(chord, $0) })) {
                ForEach(Self.letters, id: \.self) { l in Text("Ctrl+\(String(l))").tag(l) }
            }
            .labelsHidden()
            .frame(width: 110)
            .accessibilityIdentifier("cmdkey-\(chord.id)-sends")
            Spacer()
        }
        .disabled(!emulator.commandKeys.on)
    }
}

struct ControllersSettings: View {
    @ObservedObject var pads: GamePads
    @State private var chosen: String?

    /// The chosen controller: the one clicked, while it is connected, else the first.
    private var current: ControllerInfo? { pads.connected.first { $0.id == chosen } ?? pads.connected.first }

    var body: some View {
        HStack(alignment: .top, spacing: 0) {
            list.frame(width: 220)
            Divider()
            if let c = current {
                ControllerDetail(pads: pads, controller: c)
            } else {
                Text("No game controller is connected. Connect one by Bluetooth or USB and it shows here; press a button on it if it doesn't.")
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                    .padding(16)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
        }
    }

    static func summary(_ c: ControllerInfo) -> String {
        [c.gamepad.map { "Gamepad \($0 + 1)" } ?? "No gamepad", c.joystick.map { "Joystick \($0 + 1)" } ?? "no joystick"]
            .joined(separator: " · ")
    }

    private var list: some View {
        VStack(alignment: .leading, spacing: 6) {
            ForEach(Array(pads.connected.enumerated()), id: \.element.id) { i, c in
                let on = c.id == current?.id
                Button { chosen = c.id } label: {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(c.name).lineLimit(2)
                        Text(Self.summary(c)).font(.caption).foregroundStyle(on ? Color.white.opacity(0.85) : .secondary)
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .padding(.horizontal, 10)
                    .padding(.vertical, 7)
                    .foregroundStyle(on ? Color.white : Color.primary)
                    .background(RoundedRectangle(cornerRadius: 6).fill(on ? Color.accentColor : Color.secondary.opacity(0.12)))
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .accessibilityLabel(c.name)
                .accessibilityValue(Self.summary(c))
                .accessibilityIdentifier("controller-\(i + 1)")
            }
            Text("Each is remembered by the controller when it reconnects and next time: by its name and kind, and the order it came in among others alike (macOS gives no serial number). One not set here takes the lowest free number.")
                .font(.caption)
                .foregroundStyle(.secondary)
                .fixedSize(horizontal: false, vertical: true)
                .padding(.top, 6)
            Spacer()
        }
        .padding(10)
    }
}

/// One controller's settings, and its picture.
struct ControllerDetail: View {
    @ObservedObject var pads: GamePads
    let controller: ControllerInfo

    private var setting: ControllerSetting { pads.settings[controller.id] }

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack(spacing: 16) {
                slotPicker("Gamepad", 4, setting.gamepad, now: controller.gamepad, id: "controller-gamepad") {
                    pads.setGamepad(controller.id, $0)
                }
                slotPicker("Joystick", 2, setting.joystick, now: controller.joystick, id: "controller-joystick") {
                    pads.setJoystick(controller.id, $0)
                }
            }
            Picker("Face buttons", selection: Binding(get: { setting.face }, set: { pads.settings[controller.id].face = $0 })) {
                Text("By place (SNES: A right, B below)").tag(FaceButtons.byPlace)
                Text("By letter (Xbox: A below, B right)").tag(FaceButtons.byLetter)
            }
            .frame(width: 380)
            .accessibilityIdentifier("controller-face")
            PadPicture(setting: setting, pressed: controller.pressed)
                .frame(width: 400, height: 170)
                .accessibilityElement()
                .accessibilityLabel("The controller")
                .accessibilityValue(controller.bits.isEmpty ? "nothing pressed" : "pressed: " + OO2Buttons.describe(controller.bits))
                .accessibilityIdentifier("controller-picture")
            Text("On the OO-2's gamepad: " + (controller.bits.isEmpty ? "nothing pressed" : OO2Buttons.describe(controller.bits)))
                .font(.callout)
                .accessibilityIdentifier("controller-pressed")
            Text("Its buttons and what each is on the OO-2's gamepad").font(.headline)
            // A plain stack, not a List: every row is there at once.
            ScrollView {
                VStack(alignment: .leading, spacing: 4) {
                    ForEach(ControllerButton.allCases, id: \.self) { b in row(b) }
                }
                .padding(.horizontal, 4)
            }
            HStack {
                Text("The left stick is always the d-pad. The joysticks read the controller as before: the d-pad or the left stick, any face button fire.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                Spacer()
                Button("Reset to Default") { pads.settings[controller.id].resetButtons() }
                    .accessibilityIdentifier("controller-reset")
            }
        }
        .padding(16)
    }

    private func slotPicker(_ title: String, _ count: Int, _ slot: Slot, now: Int?, id: String,
                            set: @escaping (Slot) -> Void) -> some View {
        Picker(title, selection: Binding(get: { slot }, set: set)) {
            Text("Automatic (\(now.map { String($0 + 1) } ?? "none free"))").tag(Slot.auto)
            ForEach(0..<count, id: \.self) { n in Text("\(n + 1)").tag(Slot.number(n)) }
            Text("None").tag(Slot.none)
        }
        .frame(width: 230)
        .accessibilityIdentifier(id)
    }

    private func row(_ b: ControllerButton) -> some View {
        HStack {
            Circle()
                .fill(controller.pressed.contains(b) ? Color.accentColor : Color.secondary.opacity(0.25))
                .frame(width: 8, height: 8)
                .accessibilityHidden(true)
            Text(b.title).frame(width: 190, alignment: .leading)
            Image(systemName: "arrow.right").foregroundStyle(.secondary)
            Picker(b.title, selection: Binding(get: { setting.target(b).rawValue },
                                               set: { pads.settings[controller.id].setTarget(b, PadBits(rawValue: $0)) })) {
                ForEach(OO2Buttons.all, id: \.0.rawValue) { bits, name in Text(name).tag(bits.rawValue) }
                Text("None").tag(UInt16(0))
            }
            .labelsHidden()
            .frame(width: 110)
            .accessibilityIdentifier("remap-\(b.rawValue)")
            Spacer()
        }
    }
}

/// A picture of the pad: an Xbox-style layout (the places every pad has), each button lit while pressed and
/// labelled with what it is on the OO-2's gamepad.
struct PadPicture: View {
    let setting: ControllerSetting
    let pressed: Set<ControllerButton>

    var body: some View {
        ZStack {
            RoundedRectangle(cornerRadius: 70).fill(Color.secondary.opacity(0.15))
                .overlay(RoundedRectangle(cornerRadius: 70).stroke(Color.secondary.opacity(0.5)))
                .frame(width: 380, height: 140)
                .position(x: 200, y: 95)
            key(.l1, x: 90, y: 14, w: 70, h: 18)
            key(.l2, x: 165, y: 14, w: 40, h: 18)
            key(.r2, x: 235, y: 14, w: 40, h: 18)
            key(.r1, x: 310, y: 14, w: 70, h: 18)
            key(.up, x: 85, y: 72, w: 26, h: 26)
            key(.down, x: 85, y: 124, w: 26, h: 26)
            key(.left, x: 59, y: 98, w: 26, h: 26)
            key(.right, x: 111, y: 98, w: 26, h: 26)
            key(.select, x: 170, y: 98, w: 44, h: 16)
            key(.home, x: 200, y: 130, w: 22, h: 22, round: true)
            key(.start, x: 230, y: 98, w: 44, h: 16)
            key(.north, x: 315, y: 70, w: 30, h: 30, round: true)
            key(.south, x: 315, y: 128, w: 30, h: 30, round: true)
            key(.west, x: 286, y: 99, w: 30, h: 30, round: true)
            key(.east, x: 344, y: 99, w: 30, h: 30, round: true)
        }
    }

    private func key(_ b: ControllerButton, x: CGFloat, y: CGFloat, w: CGFloat, h: CGFloat, round: Bool = false) -> some View {
        let lit = pressed.contains(b)
        return ZStack {
            RoundedRectangle(cornerRadius: round ? w / 2 : 5)
                .fill(lit ? Color.accentColor : Color(nsColor: .controlBackgroundColor))
                .overlay(RoundedRectangle(cornerRadius: round ? w / 2 : 5).stroke(Color.secondary))
            Text(OO2Buttons.short(setting.target(b)))
                .font(.system(size: 10, weight: .semibold))
                .foregroundStyle(lit ? Color.white : Color.primary)
        }
        .frame(width: w, height: h)
        .position(x: x, y: y)
    }
}

/// The Machine pane: the dual-816 card's CPU 1.
struct MachineSettings: View {
    @ObservedObject var emulator: Emulator

    var body: some View {
        Form {
            Section("CPU card") {
                Toggle("CPU 1", isOn: $emulator.cpu1)
                    .accessibilityIdentifier("cpu1-switch")
                Text(note).font(.caption).foregroundStyle(.secondary)
            }
        }
        .formStyle(.grouped)
        .padding(12)
    }

    /// What the switch does, and whether this machine's file has the socket.
    private var note: String {
        let what = "The dual-816 card's second CPU, off by default. It takes effect at the next power on."
        guard emulator.machine.isOpen else { return what }
        if !emulator.is65816 { return what + " This machine has a 6502: no CPU 1." }
        if !emulator.machine.cpu1Socket { return what + " This machine's file has no CPU 1 line, so the socket stays empty." }
        return what + (emulator.machine.cpu1Fitted ? " Fitted now." : " Not fitted now.")
    }
}

/// The Display pane: the CRT look, the scaling and the phosphor.
struct DisplaySettings: View {
    @ObservedObject var emulator: Emulator

    var body: some View {
        Form {
            Section("Screen") {
                VStack(alignment: .leading, spacing: 4) {
                    Toggle("CRT Look", isOn: $emulator.crt)
                        .accessibilityIdentifier("crt-switch")
                    caption("Scanlines, the vignette, the glass and the bezel, as the web page's monitor draws them. Also View ▸ CRT Look (⇧⌘K).")
                }
                VStack(alignment: .leading, spacing: 4) {
                    Picker("Scaling", selection: $emulator.scaling) {
                        ForEach(Scaling.allCases) { Text($0.title).tag($0) }
                    }
                    .pickerStyle(.segmented)
                    .accessibilityIdentifier("scaling")
                    caption("Integer: each of the machine's pixels is the same whole number of the display's, with black around the picture. Sharp: that, then smoothed to fill the window. Stretch: fills the window, with some pixels wider than others.")
                }
                VStack(alignment: .leading, spacing: 4) {
                    // AppKit's own segments: SwiftUI's segmented Picker drops an item's image, and each has its swatch.
                    LabeledContent("Phosphor") {
                        PhosphorSegments(selection: $emulator.phosphor).fixedSize()
                    }
                    caption("Colour, or a monochrome monitor's: P1 green, P3 amber, P4 white (the web page's colours).")
                }
            }
        }
        .formStyle(.grouped)
        .padding(12)
    }

    private func caption(_ text: String) -> some View {
        Text(text).font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
    }

    /// A phosphor's swatch for its choice: its colour, or red, green and blue for Colour.
    static func swatch(_ p: Phosphor) -> NSImage {
        let image = NSImage(size: NSSize(width: 11, height: 11), flipped: false) { rect in
            let path = NSBezierPath(roundedRect: rect.insetBy(dx: 0.5, dy: 0.5), xRadius: 3, yRadius: 3)
            if let rgb = p.rgb {
                NSColor(srgbRed: CGFloat(rgb.r) / 255, green: CGFloat(rgb.g) / 255, blue: CGFloat(rgb.b) / 255, alpha: 1).setFill()
                path.fill()
            } else {
                NSGradient(colors: [NSColor(srgbRed: 0.93, green: 0.2, blue: 0.2, alpha: 1),
                                    NSColor(srgbRed: 0.2, green: 0.8, blue: 0.2, alpha: 1),
                                    NSColor(srgbRed: 0.2, green: 0.4, blue: 1, alpha: 1)])?.draw(in: path, angle: 0)
            }
            NSColor.black.withAlphaComponent(0.35).setStroke()
            path.lineWidth = 0.5
            path.stroke()
            return true
        }
        image.isTemplate = false
        return image
    }
}

/// The phosphors as a segmented control, each segment its swatch and its title (accessibility: a radio group,
/// `phosphor`, of radio buttons named by the titles).
struct PhosphorSegments: NSViewRepresentable {
    @Binding var selection: Phosphor

    func makeCoordinator() -> Coordinator { Coordinator(self) }

    func makeNSView(context: Context) -> NSSegmentedControl {
        let all = Phosphor.allCases
        let control = NSSegmentedControl(labels: all.map(\.title), trackingMode: .selectOne, target: context.coordinator,
                                         action: #selector(Coordinator.changed(_:)))
        for (i, p) in all.enumerated() {
            control.setImage(DisplaySettings.swatch(p), forSegment: i)
            control.setImageScaling(.scaleNone, forSegment: i)
        }
        control.setAccessibilityIdentifier("phosphor")
        control.selectedSegment = all.firstIndex(of: selection) ?? 0
        return control
    }

    func updateNSView(_ control: NSSegmentedControl, context: Context) {
        context.coordinator.parent = self
        control.selectedSegment = Phosphor.allCases.firstIndex(of: selection) ?? 0
    }

    @MainActor
    final class Coordinator: NSObject {
        var parent: PhosphorSegments
        init(_ parent: PhosphorSegments) { self.parent = parent }

        @objc func changed(_ sender: NSSegmentedControl) {
            let all = Phosphor.allCases
            guard all.indices.contains(sender.selectedSegment) else { return }
            parent.selection = all[sender.selectedSegment]
        }
    }
}
