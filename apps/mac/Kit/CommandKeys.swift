// CommandKeys.swift — OOEKit: the Mac's Command shortcuts sent to the machine as Control keys (Settings ▸ Keyboard).
//
// On a Mac the hand goes to ⌘Z, ⌘X, ⌘C and ⌘V; on the machine those are Control keys (D-Flat's EDIT and the BASIC IDE:
// Ctrl+Z Undo, Ctrl+Y Redo, Ctrl+X Cut, Ctrl+C Copy, Ctrl+V Paste, Ctrl+F Find, Ctrl+N New). While the machine's
// screen has the keys, a Command shortcut that is on here goes to the machine's USB keyboard as that Control key
// (UsbKeyboard.control: Control down, the letter down and up, Control up); one that is off goes to the app's menus, as
// before. A master switch turns the lot off.
//
// The app's own shortcuts win and can't be mapped: Save SD Card (⌘S), Insert SD Card… (⌘O), Eject SD Card (⌘E),
// Break (⌘.), Settings… (⌘,), and the Mac's Quit (⌘Q), Close (⌘W), Hide (⌘H) and Minimize (⌘M); of the Shift-Command
// shortcuts, only ⇧⌘Z (Redo) is offered, since the app's menus use the others (⇧⌘O, P, R, S, J, T, D, F, K).
//
// Kept in UserDefaults: `commandKeys.on` (the master switch) and `commandKeys` (each shortcut changed from its
// default: its id, "z" or "shift-z", to the letter it sends, with "!" in front while it is off).
//
// The arrows, below (ArrowKeyMap): a Mac keyboard often has no Home, End, Page Up or Page Down, so while the
// machine's screen has the keys ⌘← and ⌘→ go as Home and End, ⌘↑ and ⌘↓ as Page Up and Page Down, and ⌥← and ⌥→ as
// Ctrl+← and Ctrl+→ (a word left and right), Shift passed through (⇧⌘← is Shift+Home). Each is a switch, on by
// default. ⌥⇧← and ⌥⇧→ are switches of their own, off by default: off they go as Alt+Shift with the arrow, as on a
// PC keyboard (EDIT's Compare copies a difference across with them); on, as Ctrl+Shift with the arrow (a word
// selected). ⇧⌘↑ and ⇧⌘↓ are switches of their own too, on by default: Shift+Page Up and Shift+Page Down, which look
// back through OODOS's console (its scrollback, oodos 2.10) on a keyboard with no Page keys; off, the app's, as the
// ⌘-arrows off are (before they had their own, ⌘↑ and ⌘↓ took Shift with them, so the keys sent are the same). The app has no ⌘-arrow of its own in the machine's window (the debugger's Step, ⌘↓, is its own window's,
// and the screen's monitor takes a chord only while the screen has the keys). Kept in `arrowKeys`: each chord's id
// ("cmd-left") to whether it is on, for each that differs from its default (a store from before ⌥⇧ had its own
// switches holds only false ones, and means what it did, ⌥⇧ aside).

import Foundation

/// A Command shortcut: ⌘ with a letter, and Shift or not.
public struct CommandChord: Hashable, Sendable, Identifiable, CustomStringConvertible {
    /// The letter, a to z (the key's character, as the menus match it).
    public let letter: Character
    public let shift: Bool

    public init(_ letter: Character, shift: Bool = false) {
        self.letter = Character(letter.lowercased())
        self.shift = shift
    }

    /// The id it is kept by: "z", or "shift-z".
    public var id: String { (shift ? "shift-" : "") + String(letter) }

    public init?(id: String) {
        let shift = id.hasPrefix("shift-")
        let rest = shift ? String(id.dropFirst(6)) : id
        guard rest.count == 1, let c = rest.first, CommandKeyMap.letters.contains(c) else { return nil }
        self.init(c, shift: shift)
    }

    /// As the Mac's menus show it: "⌘Z", "⇧⌘Z".
    public var title: String { (shift ? "⇧⌘" : "⌘") + letter.uppercased() }
    public var description: String { title }
}

/// One of the app's own shortcuts, shown in the pane as the app's and never mapped.
public struct AppShortcut: Sendable, Identifiable {
    public let keys: String
    public let action: String
    public var id: String { keys }
}

/// Which Command shortcuts go to the machine, and as which Control key.
public struct CommandKeyMap: Equatable, Sendable {
    /// The master switch: off, every Command shortcut is the app's.
    public var on: Bool
    /// The shortcuts that are on.
    public private(set) var enabled: Set<CommandChord>
    /// The letter each shortcut sends with Control (kept while it is off).
    public private(set) var targets: [CommandChord: Character]

    static let letters: [Character] = Array("abcdefghijklmnopqrstuvwxyz")

    /// The app's own shortcuts, in the pane's order.
    public static let appShortcuts: [AppShortcut] = [
        AppShortcut(keys: "⌘S", action: "Save SD Card"),
        AppShortcut(keys: "⌘O", action: "Insert SD Card…"),
        AppShortcut(keys: "⌘E", action: "Eject SD Card"),
        AppShortcut(keys: "⌘.", action: "Break"),
        AppShortcut(keys: "⌘,", action: "Settings…"),
        AppShortcut(keys: "⌘Q", action: "Quit"),
        AppShortcut(keys: "⌘W", action: "Close"),
        AppShortcut(keys: "⌘H", action: "Hide"),
        AppShortcut(keys: "⌘M", action: "Minimize"),
        AppShortcut(keys: "⇧⌘ others", action: "the app's menus (⇧⌘O, P, R, S, J, T, D, F, K)"),
    ]

    /// The app's own Command-letter shortcuts: never mapped.
    public static let appOwned: Set<CommandChord> = Set("soeqwhm".map { CommandChord($0) })
        .union("oprsjtdfk".map { CommandChord($0, shift: true) })

    /// The shortcuts the pane offers: ⌘ with each letter the app doesn't use, then ⇧⌘Z.
    public static let mappable: [CommandChord] =
        letters.map { CommandChord($0) }.filter { !appOwned.contains($0) } + [CommandChord("z", shift: true)]

    /// Whether a shortcut can be mapped at all (the app's own can't, nor ⇧⌘ but Z).
    public static func isMappable(_ chord: CommandChord) -> Bool { mappable.contains(chord) }

    /// On by default: Undo, Redo (⇧⌘Z and ⌘Y both Ctrl+Y), Cut, Copy, Paste, Select All, Find and New. (⌘O, Open in
    /// D-Flat's programs, is the app's Insert SD Card…, so it isn't offered.)
    public static let defaultOn: Set<CommandChord> = Set("zyxcvafn".map { CommandChord($0) }).union([CommandChord("z", shift: true)])

    /// A shortcut's default letter: its own, but ⇧⌘Z's Ctrl+Y (Redo).
    public static func defaultTarget(_ chord: CommandChord) -> Character {
        chord == CommandChord("z", shift: true) ? "y" : chord.letter
    }

    public static let defaults = CommandKeyMap()

    public init() {
        on = true
        enabled = Self.defaultOn
        targets = Dictionary(uniqueKeysWithValues: Self.mappable.map { ($0, Self.defaultTarget($0)) })
    }

    /// Whether the shortcut is on (the master switch aside).
    public func isOn(_ chord: CommandChord) -> Bool { enabled.contains(chord) }

    /// The letter the shortcut sends with Control, on or off.
    public func target(_ chord: CommandChord) -> Character { targets[chord] ?? Self.defaultTarget(chord) }

    /// A shortcut turned on or off. The app's own stay off. @return whether it was taken
    @discardableResult
    public mutating func setOn(_ chord: CommandChord, _ isOn: Bool) -> Bool {
        guard Self.isMappable(chord) else { return false }
        if isOn { enabled.insert(chord) } else { enabled.remove(chord) }
        return true
    }

    /// The letter a shortcut sends with Control. @return whether it was taken (a mappable shortcut, a letter a to z)
    @discardableResult
    public mutating func setTarget(_ chord: CommandChord, _ letter: Character) -> Bool {
        let l = Character(letter.lowercased())
        guard Self.isMappable(chord), Self.letters.contains(l) else { return false }
        targets[chord] = l
        return true
    }

    /// The letter to send with Control for this shortcut, or nil: the shortcut is the app's (as before).
    public func control(for chord: CommandChord) -> Character? {
        guard on, Self.isMappable(chord), enabled.contains(chord) else { return nil }
        return target(chord)
    }

    /// For a key event: its character without modifiers and its modifiers. Command must be held, Control and Option
    /// not. @return the letter to send with Control, or nil: the event is the app's
    public func control(for characters: String?, modifiers: KeyModifiers) -> Character? {
        guard modifiers.contains(.command), modifiers.isDisjoint(with: [.control, .option]),
              let s = characters?.lowercased(), s.count == 1, let c = s.first, Self.letters.contains(c) else { return nil }
        return control(for: CommandChord(c, shift: modifiers.contains(.shift)))
    }

    // MARK: kept

    public static let onKey = "commandKeys.on"
    public static let mapKey = "commandKeys"

    /// As kept in `defaults`; what isn't there is the default.
    public init(defaults: UserDefaults) {
        self.init()
        if defaults.object(forKey: Self.onKey) != nil { on = defaults.bool(forKey: Self.onKey) }
        for (id, value) in defaults.dictionary(forKey: Self.mapKey) as? [String: String] ?? [:] {
            guard let chord = CommandChord(id: id), Self.isMappable(chord) else { continue }
            let off = value.hasPrefix("!")
            if let letter = (off ? String(value.dropFirst()) : value).first { setTarget(chord, letter) }
            setOn(chord, !off)
        }
    }

    /// Kept in `defaults`: the master switch, and each shortcut that differs from its default.
    public func save(to defaults: UserDefaults) {
        defaults.set(on, forKey: Self.onKey)
        var map: [String: String] = [:]
        for chord in Self.mappable {
            let isOn = enabled.contains(chord), letter = target(chord)
            if isOn != Self.defaultOn.contains(chord) || letter != Self.defaultTarget(chord) {
                map[chord.id] = (isOn ? "" : "!") + String(letter)
            }
        }
        defaults.set(map, forKey: Self.mapKey)
    }
}

// MARK: - the arrows

/// One of the Mac's Command- and Option-arrows sent to the machine as the key a Mac keyboard often lacks (Settings ▸
/// Keyboard): ⌘← Home, ⌘→ End, ⌘↑ Page Up, ⌘↓ Page Down, ⌥← Ctrl+← and ⌥→ Ctrl+→ (a word left and right in EDIT),
/// and ⌥⇧← Ctrl+Shift+← and ⌥⇧→ Ctrl+Shift+→ (a word selected), whose default is off: Alt+Shift with the arrow, as on
/// a PC keyboard; ⇧⌘↑ Shift+Page Up and ⇧⌘↓ Shift+Page Down (OODOS's console looking back). ⌥↑ and ⌥↓ aren't mapped:
/// they go as Alt with the arrow, as before.
public enum ArrowChord: String, CaseIterable, Sendable, Identifiable, CustomStringConvertible {
    case commandLeft = "cmd-left", commandRight = "cmd-right", commandUp = "cmd-up", commandDown = "cmd-down"
    case optionLeft = "opt-left", optionRight = "opt-right"
    case optionShiftLeft = "opt-shift-left", optionShiftRight = "opt-shift-right"
    case commandShiftUp = "cmd-shift-up", commandShiftDown = "cmd-shift-down"

    /// The id it is kept by ("cmd-left").
    public var id: String { rawValue }

    /// The Mac's virtual key code of its arrow (kVK_LeftArrow and the rest).
    public var keyCode: UInt16 {
        switch self {
        case .commandLeft, .optionLeft, .optionShiftLeft: 0x7B
        case .commandRight, .optionRight, .optionShiftRight: 0x7C
        case .commandDown, .commandShiftDown: 0x7D
        case .commandUp, .commandShiftUp: 0x7E
        }
    }

    /// The modifier it is held with: Command or Option.
    public var modifier: KeyModifiers {
        switch self {
        case .optionLeft, .optionRight, .optionShiftLeft, .optionShiftRight: .option
        default: .command
        }
    }

    /// Whether Shift is part of the chord: true for ⌥⇧←, ⌥⇧→, ⇧⌘↑ and ⇧⌘↓, false for ⌥←, ⌥→, ⌘↑ and ⌘↓ (so the
    /// Shift chord is never theirs), nil for ⌘← and ⌘→, which take Shift with them (⇧⌘← is Shift+Home).
    public var shift: Bool? {
        switch self {
        case .optionShiftLeft, .optionShiftRight, .commandShiftUp, .commandShiftDown: true
        case .optionLeft, .optionRight, .commandUp, .commandDown: false
        default: nil
        }
    }

    /// The key the machine gets.
    public var press: ArrowPress {
        switch self {
        case .commandLeft: ArrowPress(usage: 0x4A) // Home
        case .commandRight: ArrowPress(usage: 0x4D) // End
        case .commandUp: ArrowPress(usage: 0x4B) // Page Up
        case .commandDown: ArrowPress(usage: 0x4E) // Page Down
        case .optionLeft: ArrowPress(usage: 0x50, control: true)
        case .optionRight: ArrowPress(usage: 0x4F, control: true)
        case .optionShiftLeft: ArrowPress(usage: 0x50, control: true, shift: true)
        case .optionShiftRight: ArrowPress(usage: 0x4F, control: true, shift: true)
        case .commandShiftUp: ArrowPress(usage: 0x4B, shift: true) // Shift+Page Up
        case .commandShiftDown: ArrowPress(usage: 0x4E, shift: true) // Shift+Page Down
        }
    }

    /// As the Mac's menus show it, its modifiers in the Mac's order: "⌘←", "⌥⇧←", "⇧⌘↑".
    public var title: String {
        let arrow = switch keyCode {
        case 0x7B: "←"
        case 0x7C: "→"
        case 0x7D: "↓"
        default: "↑"
        }
        let shifted = shift == true ? "⇧" : ""
        return (modifier == .option ? "⌥" + shifted : shifted + "⌘") + arrow
    }

    /// What the machine gets, for the pane: "Home", "Ctrl+←".
    public var sends: String {
        switch self {
        case .commandLeft: "Home"
        case .commandRight: "End"
        case .commandUp: "Page Up"
        case .commandDown: "Page Down"
        case .optionLeft: "Ctrl+←"
        case .optionRight: "Ctrl+→"
        case .optionShiftLeft: "Ctrl+Shift+←"
        case .optionShiftRight: "Ctrl+Shift+→"
        case .commandShiftUp: "Shift+Page Up"
        case .commandShiftDown: "Shift+Page Down"
        }
    }

    /// What the machine gets while the chord is off, for the pane: the Mac's Option is the machine's Alt ("Alt+←").
    /// The ⌘-arrows off are the app's: the machine gets nothing.
    public var unmapped: String? {
        guard modifier == .option else { return nil }
        return "Alt+" + (shift == true ? "Shift+" : "") + String(title.last!)
    }

    public var description: String { title }
}

/// A key sent for an arrow chord: its HID usage, with Control or not, and with Shift when the Mac's is held
/// (⇧⌘← is Shift+Home, selecting in EDIT).
public struct ArrowPress: Equatable, Sendable {
    public var usage: UInt8
    public var control = false
    public var shift = false
}

/// Which of the Command- and Option-arrows go to the machine. On by default (the owner's choice): on a Mac keyboard
/// without Home, End and the Page keys, these are the Mac's own ways to them (⇧⌘↑ and ⇧⌘↓ to Shift with the Page
/// keys, OODOS's scrollback). But ⌥⇧← and ⌥⇧→, off by default: as
/// Alt+Shift with the arrow they are what a PC keyboard sends (EDIT's Compare copies a difference across with them).
/// Off, a chord is as before: ⌘-arrows the app's (the machine gets nothing), ⌥-arrows Alt with the arrow, and Shift
/// too if it is held.
public struct ArrowKeyMap: Equatable, Sendable {
    /// The chords that are on.
    public private(set) var enabled: Set<ArrowChord>

    /// The chords on by default: all but ⌥⇧← and ⌥⇧→.
    public static let defaultOn: Set<ArrowChord> = Set(ArrowChord.allCases).subtracting([.optionShiftLeft, .optionShiftRight])

    public static let defaults = ArrowKeyMap()

    public init() { enabled = Self.defaultOn }

    public func isOn(_ chord: ArrowChord) -> Bool { enabled.contains(chord) }

    public mutating func setOn(_ chord: ArrowChord, _ isOn: Bool) {
        if isOn { enabled.insert(chord) } else { enabled.remove(chord) }
    }

    /// For a key event: its key code and modifiers. The chord's modifier must be held, the other two of Command,
    /// Option and Control not; Shift as the chord has it (⌥← and ⌘↑ without, ⌥⇧← and ⇧⌘↑ with), or passed through
    /// (⌘← and ⌘→).
    /// @return the key to send, or nil: the event is as before
    public func press(keyCode: UInt16, modifiers: KeyModifiers) -> ArrowPress? {
        let others: KeyModifiers = [.command, .option, .control]
        for chord in ArrowChord.allCases where chord.keyCode == keyCode {
            guard modifiers.contains(chord.modifier),
                  modifiers.isDisjoint(with: others.subtracting(chord.modifier)),
                  chord.shift.map({ $0 == modifiers.contains(.shift) }) ?? true else { continue }
            guard enabled.contains(chord) else { return nil }
            var p = chord.press
            p.shift = modifiers.contains(.shift)
            return p
        }
        return nil
    }

    // MARK: kept

    public static let mapKey = "arrowKeys"

    /// As kept in `defaults`; what isn't there is the default.
    public init(defaults: UserDefaults) {
        self.init()
        for (id, isOn) in defaults.dictionary(forKey: Self.mapKey) as? [String: Bool] ?? [:] {
            if let chord = ArrowChord(rawValue: id) { setOn(chord, isOn) }
        }
    }

    /// Kept in `defaults`: each chord that differs from its default, as whether it is on.
    public func save(to defaults: UserDefaults) {
        var map: [String: Bool] = [:]
        for chord in ArrowChord.allCases where enabled.contains(chord) != Self.defaultOn.contains(chord) {
            map[chord.id] = enabled.contains(chord)
        }
        defaults.set(map, forKey: Self.mapKey)
    }
}
