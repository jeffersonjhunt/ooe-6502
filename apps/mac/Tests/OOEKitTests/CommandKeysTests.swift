// CommandKeysTests.swift — Settings ▸ Keyboard's table (OOEKit's CommandKeyMap) and its Control press (UsbKeyboard's
// control): the defaults, a shortcut turned off or the master switch off leaving ⌘ to the app as before, the app's
// own shortcuts never mapped, what is kept in UserDefaults, and the press the USB card is sent.

import Foundation
import Testing

@testable import OOEKit

private let cmd: KeyModifiers = .command

@Test func theDefaultsSendTheirControlKeys() {
    let map = CommandKeyMap.defaults
    #expect(map.on)
    let want: [(String, KeyModifiers, Character)] = [
        ("z", cmd, "z"), ("Z", [.command, .shift], "y"), ("y", cmd, "y"), ("x", cmd, "x"), ("c", cmd, "c"),
        ("v", cmd, "v"), ("a", cmd, "a"), ("f", cmd, "f"), ("n", cmd, "n"),
    ]
    for (chars, mods, letter) in want {
        #expect(map.control(for: chars, modifiers: mods) == letter, "\(chars) \(mods.rawValue)")
    }
    // Offered but off by default: ⌘G, ⌘B, ⌘P.
    for c in ["g", "b", "p"] {
        #expect(CommandKeyMap.isMappable(CommandChord(Character(c))))
        #expect(map.control(for: c, modifiers: cmd) == nil, "\(c)")
    }
}

@Test func onlyCommandAloneOrWithShiftIsMapped() {
    let map = CommandKeyMap.defaults
    #expect(map.control(for: "z", modifiers: []) == nil)
    #expect(map.control(for: "z", modifiers: [.shift]) == nil)
    #expect(map.control(for: "z", modifiers: [.command, .control]) == nil)
    #expect(map.control(for: "z", modifiers: [.command, .option]) == nil)
    #expect(map.control(for: "1", modifiers: cmd) == nil)
    #expect(map.control(for: nil, modifiers: cmd) == nil)
    // ⇧⌘ with a letter other than Z isn't offered (the app's menus use them).
    #expect(map.control(for: "X", modifiers: [.command, .shift]) == nil)
}

@Test func aShortcutTurnedOffOrTheMasterSwitchOffLeavesCommandToTheApp() {
    var map = CommandKeyMap.defaults
    map.setOn(CommandChord("z"), false)
    #expect(map.control(for: "z", modifiers: cmd) == nil)
    #expect(map.control(for: "x", modifiers: cmd) == "x")
    #expect(map.target(CommandChord("z")) == "z") // kept while off
    map.on = false
    for c in ["x", "c", "v", "a", "f", "n", "y"] { #expect(map.control(for: c, modifiers: cmd) == nil, "\(c)") }
    #expect(map.control(for: "Z", modifiers: [.command, .shift]) == nil)
}

@Test func theAppsOwnShortcutsCantBeMapped() {
    var map = CommandKeyMap.defaults
    for c in "soeqwhm" {
        let chord = CommandChord(c)
        #expect(!CommandKeyMap.isMappable(chord), "\(chord)")
        #expect(!CommandKeyMap.mappable.contains(chord))
        let tookOn = map.setOn(chord, true), tookTarget = map.setTarget(chord, "z")
        #expect(!tookOn && !tookTarget, "\(chord)")
        #expect(map.control(for: chord) == nil, "\(chord)")
        #expect(map.control(for: String(c), modifiers: cmd) == nil)
    }
    for c in "oprsjtdfk" {
        #expect(!CommandKeyMap.isMappable(CommandChord(c, shift: true)))
        #expect(map.control(for: String(c).uppercased(), modifiers: [.command, .shift]) == nil)
    }
    // The pane shows each of them as the app's.
    let shown = Set(CommandKeyMap.appShortcuts.map(\.keys))
    for k in ["⌘S", "⌘.", "⌘Q", "⌘W", "⌘,", "⌘H", "⌘O", "⌘E", "⌘M"] { #expect(shown.contains(k), "\(k)") }
}

@Test func aShortcutsControlKeyCanBeChanged() {
    var map = CommandKeyMap.defaults
    let tookG = map.setTarget(CommandChord("g"), "g")
    #expect(tookG)
    map.setOn(CommandChord("g"), true)
    #expect(map.control(for: "g", modifiers: cmd) == "g")
    let tookR = map.setTarget(CommandChord("y"), "R")
    #expect(tookR)
    #expect(map.control(for: "y", modifiers: cmd) == "r")
    let tookDigit = map.setTarget(CommandChord("y"), "1")
    #expect(!tookDigit)
}

@Test func theMapIsKeptInUserDefaults() throws {
    let suite = "ooe-cmd-keys-\(UUID().uuidString)"
    let defaults = try #require(UserDefaults(suiteName: suite))
    defer { defaults.removePersistentDomain(forName: suite) }
    #expect(CommandKeyMap(defaults: defaults) == .defaults) // nothing kept: the defaults
    var map = CommandKeyMap.defaults
    map.setOn(CommandChord("a"), false)
    map.setOn(CommandChord("g"), true)
    map.setTarget(CommandChord("y"), "r")
    map.on = false
    map.save(to: defaults)
    #expect(CommandKeyMap(defaults: defaults) == map)
    // A kept entry for one of the app's own is ignored.
    defaults.set(["s": "s", "z": "!z"], forKey: CommandKeyMap.mapKey)
    let read = CommandKeyMap(defaults: defaults)
    #expect(read.control(for: CommandChord("s")) == nil)
    #expect(!read.isOn(CommandChord("z")))
}

@Test func aControlKeyIsSentAsARealControlPress() {
    var sent: [(UInt8, Bool)] = []
    let kb = UsbKeyboard { sent.append(($0, $1)) }
    // ⇧⌘ held on the Mac: the machine had Command (flagsChanged) and Shift (with an earlier key).
    kb.modifier(keyCode: 0x37, isDown: true)
    kb.down(keyCode: 0x00, modifiers: [.shift]) // Shift+A
    kb.up(keyCode: 0x00)
    sent.removeAll()
    #expect(kb.control("y"))
    let want: [(UInt8, Bool)] = [(0xE1, false), (0xE3, false), (0xE0, true), (0x1C, true), (0x1C, false), (0xE0, false)]
    #expect(sent.map(\.0) == want.map(\.0) && sent.map(\.1) == want.map(\.1), "\(sent)")
    // The Mac's Command let go later: nothing more for the machine.
    sent.removeAll()
    kb.modifier(keyCode: 0x37, isDown: false)
    #expect(sent.isEmpty, "\(sent)")
    #expect(!kb.control("1"))
    #expect(KeyMap.usage(forLetter: "a") == 0x04 && KeyMap.usage(forLetter: "Z") == 0x1D)
}
