// CommandKeysTests.swift — Settings ▸ Keyboard's table (OOEKit's CommandKeyMap) and its Control press (UsbKeyboard's
// control): the defaults, a shortcut turned off or the master switch off leaving ⌘ to the app as before, the app's
// own shortcuts never mapped, what is kept in UserDefaults, and the press the USB card is sent. And the arrows
// (ArrowKeyMap, UsbKeyboard's arrow): ⌘-arrows as Home, End, Page Up and Page Down and ⌥← and ⌥→ as Ctrl+← and →, all on
// by default, Shift passed through the ⌘-arrows; ⌥⇧← and ⌥⇧→ as Alt+Shift with the arrow by default (as before: not
// mapped) or as Ctrl+Shift when on, whatever ⌥← and ⌥→ are set to; ⇧⌘↑ and ⇧⌘↓ as Shift+Page Up and Shift+Page Down
// (OODOS's scrollback), on by default and switches of their own; one turned off as before, kept in UserDefaults, and
// the presses sent.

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

// MARK: the arrows

private let left: UInt16 = 0x7B, right: UInt16 = 0x7C, down: UInt16 = 0x7D, up: UInt16 = 0x7E

@Test func theArrowsSendHomeEndThePageKeysAndControlArrowsByDefault() {
    let map = ArrowKeyMap.defaults
    let want: [(UInt16, KeyModifiers, ArrowPress)] = [
        (left, cmd, ArrowPress(usage: 0x4A)), (right, cmd, ArrowPress(usage: 0x4D)),
        (up, cmd, ArrowPress(usage: 0x4B)), (down, cmd, ArrowPress(usage: 0x4E)),
        (left, .option, ArrowPress(usage: 0x50, control: true)), (right, .option, ArrowPress(usage: 0x4F, control: true)),
    ]
    for (code, mods, press) in want {
        #expect(map.press(keyCode: code, modifiers: mods) == press, "\(code) \(mods.rawValue)")
        // With Shift: the ⌘-arrows the same key, Shift kept (⇧⌘← is Shift+Home); ⌥⇧← and ⌥⇧→ not mapped, as Alt+Shift
        // with the arrow (EDIT's Compare's Copy to the left and to the right).
        var shifted = press
        shifted.shift = true
        let withShift = map.press(keyCode: code, modifiers: mods.union(.shift))
        #expect(withShift == (mods == .option ? nil : shifted), "⇧ \(code) \(mods.rawValue)")
    }
    // The real keys are KeyMap's, as before: Home, Page Up, End, Page Down.
    #expect([0x73, 0x74, 0x77, 0x79].map { KeyMap.usage(forKeyCode: $0) } == [0x4A, 0x4B, 0x4D, 0x4E])
}

@Test func onlyAnArrowWithItsOwnModifierIsMapped() {
    let map = ArrowKeyMap.defaults
    for code in [left, right, up, down] {
        #expect(map.press(keyCode: code, modifiers: []) == nil) // a plain arrow is the keyboard's
        #expect(map.press(keyCode: code, modifiers: .shift) == nil)
        #expect(map.press(keyCode: code, modifiers: .control) == nil)
        #expect(map.press(keyCode: code, modifiers: [.command, .option]) == nil)
        #expect(map.press(keyCode: code, modifiers: [.command, .control]) == nil)
        #expect(map.press(keyCode: code, modifiers: [.option, .control]) == nil)
    }
    // ⌥↑ and ⌥↓ aren't offered: Alt with the arrow, as before.
    #expect(map.press(keyCode: up, modifiers: .option) == nil)
    #expect(map.press(keyCode: down, modifiers: .option) == nil)
    // Nor is any other key with Command or Option.
    #expect(map.press(keyCode: 0x73, modifiers: cmd) == nil)
    #expect(map.press(keyCode: 0x00, modifiers: .option) == nil)
}

@Test func anArrowTurnedOffIsAsBefore() {
    var map = ArrowKeyMap.defaults
    map.setOn(.commandUp, false)
    map.setOn(.optionRight, false)
    #expect(map.press(keyCode: up, modifiers: cmd) == nil)
    #expect(map.press(keyCode: right, modifiers: .option) == nil)
    #expect(map.press(keyCode: down, modifiers: cmd) == ArrowPress(usage: 0x4E))
    #expect(map.press(keyCode: left, modifiers: .option) == ArrowPress(usage: 0x50, control: true))
    #expect(ArrowChord.allCases.map(\.title) == ["⌘←", "⌘→", "⌘↑", "⌘↓", "⌥←", "⌥→", "⌥⇧←", "⌥⇧→", "⇧⌘↑", "⇧⌘↓"])
}

@Test func shiftCommandUpAndDownAreShiftWithThePageKeysAndSwitchesOfTheirOwn() {
    // The defaults: on, Shift+Page Up and Shift+Page Down (HID $4B and $4E with Shift held): OODOS's console looking
    // back, on a keyboard with no Page keys.
    var map = ArrowKeyMap.defaults
    #expect(map.isOn(.commandShiftUp) && map.isOn(.commandShiftDown))
    #expect(map.press(keyCode: up, modifiers: [.command, .shift]) == ArrowPress(usage: 0x4B, shift: true))
    #expect(map.press(keyCode: down, modifiers: [.command, .shift]) == ArrowPress(usage: 0x4E, shift: true))
    #expect(ArrowChord.commandShiftUp.sends == "Shift+Page Up" && ArrowChord.commandShiftDown.sends == "Shift+Page Down")
    #expect(ArrowChord.commandShiftUp.unmapped == nil) // off: the app's, as the ⌘-arrows off are

    // Each is its own setting: ⌘↑ off leaves ⇧⌘↑ on, and ⇧⌘↓ off leaves ⌘↓ as Page Down.
    map.setOn(.commandUp, false)
    #expect(map.press(keyCode: up, modifiers: cmd) == nil)
    #expect(map.press(keyCode: up, modifiers: [.command, .shift]) == ArrowPress(usage: 0x4B, shift: true))
    map.setOn(.commandShiftDown, false)
    #expect(map.press(keyCode: down, modifiers: [.command, .shift]) == nil)
    #expect(map.press(keyCode: down, modifiers: cmd) == ArrowPress(usage: 0x4E))

    // Not with Control or Option too.
    #expect(map.press(keyCode: up, modifiers: [.command, .shift, .control]) == nil)
    #expect(map.press(keyCode: up, modifiers: [.command, .shift, .option]) == nil)

    // Sent as a whole press: Command let go on the machine, Left Shift held ($E1), then Page Up down and up.
    var sent: [(UInt8, Bool)] = []
    let kb = UsbKeyboard { sent.append(($0, $1)) }
    kb.modifier(keyCode: 0x37, isDown: true)
    sent.removeAll()
    #expect(kb.arrow(ArrowPress(usage: 0x4B, shift: true)))
    let want: [(UInt8, Bool)] = [(0xE3, false), (0xE1, true), (0x4B, true), (0x4B, false)]
    #expect(sent.map(\.0) == want.map(\.0) && sent.map(\.1) == want.map(\.1), "\(sent)")
}

@Test func optionShiftArrowsAreAltShiftByDefaultOrCtrlShiftWhenOn() {
    // The defaults: ⌥⇧← and ⌥⇧→ off, so not mapped: the machine has Alt and Shift from the Mac's own, then the arrow.
    var map = ArrowKeyMap.defaults
    #expect(!map.isOn(.optionShiftLeft) && !map.isOn(.optionShiftRight))
    #expect(map.press(keyCode: left, modifiers: [.option, .shift]) == nil)
    #expect(map.press(keyCode: right, modifiers: [.option, .shift]) == nil)
    #expect(ArrowChord.optionShiftLeft.unmapped == "Alt+Shift+←" && ArrowChord.optionShiftRight.unmapped == "Alt+Shift+→")
    #expect(ArrowChord.optionShiftLeft.sends == "Ctrl+Shift+←" && ArrowChord.optionShiftRight.sends == "Ctrl+Shift+→")

    // On: Ctrl+Shift with the arrow (a word selected); ⌥← and ⌥→ as they were.
    map.setOn(.optionShiftLeft, true)
    map.setOn(.optionShiftRight, true)
    #expect(map.press(keyCode: left, modifiers: [.option, .shift]) == ArrowPress(usage: 0x50, control: true, shift: true))
    #expect(map.press(keyCode: right, modifiers: [.option, .shift]) == ArrowPress(usage: 0x4F, control: true, shift: true))
    #expect(map.press(keyCode: left, modifiers: .option) == ArrowPress(usage: 0x50, control: true))
    #expect(map.press(keyCode: right, modifiers: .option) == ArrowPress(usage: 0x4F, control: true))

    // Each is its own setting: ⌥← and ⌥→ off leave ⌥⇧ as it is, either way, and the other way round.
    map.setOn(.optionLeft, false)
    map.setOn(.optionRight, false)
    #expect(map.press(keyCode: left, modifiers: .option) == nil)
    #expect(map.press(keyCode: right, modifiers: [.option, .shift]) == ArrowPress(usage: 0x4F, control: true, shift: true))
    map.setOn(.optionShiftRight, false)
    #expect(map.press(keyCode: right, modifiers: [.option, .shift]) == nil)
    #expect(map.press(keyCode: left, modifiers: [.option, .shift]) == ArrowPress(usage: 0x50, control: true, shift: true))
    var wordsOnly = ArrowKeyMap.defaults
    wordsOnly.setOn(.optionLeft, false)
    #expect(wordsOnly.press(keyCode: left, modifiers: [.option, .shift]) == nil) // Alt+Shift, as before

    // Not with Control or Command too, and not ⌥⇧↑ or ⌥⇧↓.
    #expect(map.press(keyCode: left, modifiers: [.option, .shift, .control]) == nil)
    #expect(map.press(keyCode: left, modifiers: [.option, .shift, .command]) == nil)
    #expect(map.press(keyCode: up, modifiers: [.option, .shift]) == nil)
    #expect(map.press(keyCode: down, modifiers: [.option, .shift]) == nil)

    // Not mapped, ⌥⇧→ goes as any key does (ScreenView's keyDown): Shift and Alt with it, then the arrow.
    var sent: [(UInt8, Bool)] = []
    let kb = UsbKeyboard { sent.append(($0, $1)) }
    #expect(kb.down(keyCode: right, modifiers: [.option, .shift]))
    let want: [(UInt8, Bool)] = [(0xE1, true), (0xE2, true), (0x4F, true)]
    #expect(sent.map(\.0) == want.map(\.0) && sent.map(\.1) == want.map(\.1), "\(sent)")
}

@Test func theArrowsAreKeptInUserDefaults() throws {
    let suite = "ooe-arrow-keys-\(UUID().uuidString)"
    let defaults = try #require(UserDefaults(suiteName: suite))
    defer { defaults.removePersistentDomain(forName: suite) }
    #expect(ArrowKeyMap(defaults: defaults) == .defaults) // nothing kept: the defaults
    var map = ArrowKeyMap.defaults
    map.setOn(.commandDown, false)
    map.setOn(.optionLeft, false)
    map.save(to: defaults)
    #expect(ArrowKeyMap(defaults: defaults) == map)
    map.setOn(.commandDown, true)
    map.save(to: defaults)
    #expect(ArrowKeyMap(defaults: defaults) == map)
    // ⌥⇧→ on (off by default) is kept, and put back off it is the default again.
    map.setOn(.optionShiftRight, true)
    map.save(to: defaults)
    #expect(ArrowKeyMap(defaults: defaults) == map)
    #expect(ArrowKeyMap(defaults: defaults).isOn(.optionShiftRight))
    map.setOn(.optionShiftRight, false)
    map.save(to: defaults)
    #expect(ArrowKeyMap(defaults: defaults) == map)
    // ⇧⌘↑ off (on by default) is kept, and on again it is the default.
    map.setOn(.commandShiftUp, false)
    map.save(to: defaults)
    #expect(!ArrowKeyMap(defaults: defaults).isOn(.commandShiftUp))
    map.setOn(.commandShiftUp, true)
    map.save(to: defaults)
    #expect(ArrowKeyMap(defaults: defaults) == map)
    // A store from before ⌥⇧ had its own setting (⌥← and ⌥→ off): those still off, ⌥⇧ Alt+Shift (its default).
    defaults.set(["opt-left": false, "opt-right": false], forKey: ArrowKeyMap.mapKey)
    let older = ArrowKeyMap(defaults: defaults)
    #expect(!older.isOn(.optionLeft) && !older.isOn(.optionRight) && older.isOn(.commandLeft))
    #expect(older.press(keyCode: right, modifiers: [.option, .shift]) == nil)
    // An id it doesn't know is ignored.
    defaults.set(["cmd-left": false, "opt-up": false], forKey: ArrowKeyMap.mapKey)
    let read = ArrowKeyMap(defaults: defaults)
    #expect(!read.isOn(.commandLeft) && read.isOn(.commandRight))
}

@Test func anArrowIsSentAsAWholePressWithShiftKept() {
    var sent: [(UInt8, Bool)] = []
    let kb = UsbKeyboard { sent.append(($0, $1)) }
    // ⇧⌘→ (Shift+End): the machine has Command (flagsChanged) and Shift (with an earlier key).
    kb.modifier(keyCode: 0x37, isDown: true)
    kb.down(keyCode: 0x00, modifiers: [.shift])
    kb.up(keyCode: 0x00)
    sent.removeAll()
    #expect(kb.arrow(ArrowPress(usage: 0x4D, shift: true)))
    var want: [(UInt8, Bool)] = [(0xE3, false), (0x4D, true), (0x4D, false)]
    #expect(sent.map(\.0) == want.map(\.0) && sent.map(\.1) == want.map(\.1), "\(sent)")
    // ⌘→ with Shift let go on the Mac but still the machine's: Shift goes up first.
    sent.removeAll()
    kb.arrow(ArrowPress(usage: 0x4D))
    want = [(0xE1, false), (0x4D, true), (0x4D, false)]
    #expect(sent.map(\.0) == want.map(\.0) && sent.map(\.1) == want.map(\.1), "\(sent)")
    // ⌥← (Ctrl+←): Control down before Option is let go (Alt let go alone would be a tap: D-Flat's menu bar), then
    // the arrow, Control up; Shift pressed when held.
    sent.removeAll()
    kb.modifier(keyCode: 0x3A, isDown: true)
    kb.arrow(ArrowPress(usage: 0x50, control: true, shift: true))
    want = [(0xE2, true), (0xE0, true), (0xE2, false), (0xE1, true), (0x50, true), (0x50, false), (0xE0, false)]
    #expect(sent.map(\.0) == want.map(\.0) && sent.map(\.1) == want.map(\.1), "\(sent)")
    // The Mac's Option and Shift let go: Option was already up on the machine, Shift goes up.
    sent.removeAll()
    kb.modifier(keyCode: 0x3A, isDown: false)
    kb.modifier(keyCode: 0x38, isDown: false)
    want = [(0xE1, false)]
    #expect(sent.map(\.0) == want.map(\.0) && sent.map(\.1) == want.map(\.1), "\(sent)")
}

// Issue 19: Shift with the plain arrows (and the Home and End keys) is no chord's, whatever is on, and goes as any key
// does: the machine's Left Shift ($E1) held from the Mac's Shift going down, each arrow pressed and let go inside it, and
// Shift let go last. That is the order EDIT marks text by; ⇧⌘← and ⇧⌘→ are Home and End with that Shift kept.
@Test func shiftWithThePlainArrowsIsHeldAroundEachArrow() {
    var all = ArrowKeyMap.defaults
    for chord in ArrowChord.allCases { all.setOn(chord, true) }
    for map in [ArrowKeyMap.defaults, all] {
        for key in [left, right, down, up, 0x73, 0x77] as [UInt16] { // the arrows, Home, End
            #expect(map.press(keyCode: key, modifiers: .shift) == nil, "\(key)")
        }
    }
    #expect(ArrowKeyMap.defaults.press(keyCode: left, modifiers: [.command, .shift]) == ArrowPress(usage: 0x4A, shift: true))
    #expect(ArrowKeyMap.defaults.press(keyCode: right, modifiers: [.command, .shift]) == ArrowPress(usage: 0x4D, shift: true))

    var sent: [(UInt8, Bool)] = []
    let kb = UsbKeyboard { sent.append(($0, $1)) }
    // A person's Shift held over three presses of → and one of ←: Shift goes down once (flagsChanged), not again.
    kb.modifier(keyCode: 0x38, isDown: true)
    for _ in 0..<3 {
        #expect(kb.down(keyCode: right, modifiers: .shift))
        #expect(kb.up(keyCode: right))
    }
    #expect(kb.down(keyCode: left, modifiers: .shift))
    #expect(kb.up(keyCode: left))
    kb.modifier(keyCode: 0x38, isDown: false)
    var want: [(UInt8, Bool)] = [(0xE1, true), (0x4F, true), (0x4F, false), (0x4F, true), (0x4F, false), (0x4F, true),
                                 (0x4F, false), (0x50, true), (0x50, false), (0xE1, false)]
    #expect(sent.map(\.0) == want.map(\.0) && sent.map(\.1) == want.map(\.1), "\(sent)")

    // Shift's flagsChanged not seen (focus came with Shift already down): the arrow's own flags press it first.
    sent.removeAll()
    #expect(kb.down(keyCode: right, modifiers: .shift))
    #expect(kb.up(keyCode: right))
    want = [(0xE1, true), (0x4F, true), (0x4F, false)]
    #expect(sent.map(\.0) == want.map(\.0) && sent.map(\.1) == want.map(\.1), "\(sent)")
}
