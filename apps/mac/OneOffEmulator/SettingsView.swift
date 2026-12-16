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

import OOEKit
import SwiftUI

struct SettingsView: View {
    @ObservedObject var emulator: Emulator

    var body: some View {
        TabView {
            KeyboardSettings(emulator: emulator)
                .tabItem { Label("Keyboard", systemImage: "keyboard") }
        }
        .frame(width: 520, height: 720)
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
