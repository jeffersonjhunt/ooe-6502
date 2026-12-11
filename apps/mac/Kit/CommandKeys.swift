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
