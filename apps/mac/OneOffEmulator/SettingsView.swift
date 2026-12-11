// SettingsView.swift — the app's Settings (⌘,): the Keyboard pane, the Command shortcuts sent to the machine as
// Control keys (OOEKit's CommandKeyMap; ScreenView.swift sends them).
//
// A master switch, then a row for each Command shortcut the app doesn't use (the defaults first): on or off, and
// the Control key it sends (Ctrl+A to Ctrl+Z). Below, the app's own shortcuts, greyed: they stay the app's. Each change is kept at once
// (Emulator.commandKeys). The rows' identifiers are for the UI tests: `cmdkeys-on`, `cmdkey-<id>` (the shortcut's
// switch: `cmdkey-z`, `cmdkey-shift-z`) and `cmdkey-<id>-sends` (its picker).

import OOEKit
import SwiftUI

struct SettingsView: View {
    @ObservedObject var emulator: Emulator

    var body: some View {
        TabView {
            KeyboardSettings(emulator: emulator)
                .tabItem { Label("Keyboard", systemImage: "keyboard") }
        }
        .frame(width: 520, height: 600)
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
                Button("Restore Defaults") { emulator.commandKeys = .defaults }
                    .accessibilityIdentifier("cmdkeys-defaults")
            }
        }
        .padding(16)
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
