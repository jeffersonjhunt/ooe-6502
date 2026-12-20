// Controllers.swift — OOEKit: Settings ▸ Controllers (ooe-6502 issue 65): which game controller is which of the OO-2's
// gamepads and the serial card's joysticks, and what each of its buttons is on the USB card's pad. The web page has
// the same model (apps/web/ui/src/ui/controllers.ts).
//
// A controller is known by its identity: what the platform says of it, and an ordinal among those alike. Apple's
// GameController gives a product name (vendorName) and a category ("Xbox One", "DualShock 4", "MFi"), and no vendor
// or product number and no serial, so two controllers of the same model are told apart only by the order they came
// in: the first is "<category>: <name>", the second the same with " #2" (ControllerIDs). Each keeps its identity
// until it goes.
//
// Each identity may have a setting (ControllerSetting), kept across reconnects and relaunches:
//   - its gamepad, 1-4 or None, and its joystick, 1-2 or None; unset (auto), the lowest free number, as before, kept
//     until it goes (PadNumbers). A number set here is the controller's whenever it is connected: an auto controller
//     holding it moves to the lowest free one. Setting a controller to a number another remembered controller has
//     gives that one what this one had (the two swap), so two pads go to gamepads 1 and 2 in either order.
//   - its face buttons, by place as on a SNES-style pad (the default and the card's own set: A right, B below, X
//     above, Y left) or by letter, as an Xbox-style pad prints them (A below, B right, X left, Y above);
//   - a remap: any of its buttons to any one of the card's (A, B, X, Y, L, R, Start, Select, the d-pad) or none.
//     Reset to default puts back by place and no remap. The left stick past half way is always the d-pad.
// The joysticks read the controller as before (the d-pad or the left stick, any face button fire): the mapping is
// the gamepad's.

import Foundation

/// A controller's buttons, by where they are on an Xbox-style pad: GameController's extended gamepad's elements and
/// the Gamepad API's standard mapping are both laid out so.
public enum ControllerButton: String, CaseIterable, Sendable, Hashable {
    case south, east, west, north, l1, r1, l2, r2, select, start, l3, r3, up, down, left, right, home

    /// Its name in the remap table: by place, since the letters printed on pads differ.
    public var title: String {
        switch self {
        case .south: return "Bottom face button"
        case .east: return "Right face button"
        case .west: return "Left face button"
        case .north: return "Top face button"
        case .l1: return "Left shoulder"
        case .r1: return "Right shoulder"
        case .l2: return "Left trigger"
        case .r2: return "Right trigger"
        case .select: return "Select (options, view)"
        case .start: return "Start (menu)"
        case .l3: return "Left stick press"
        case .r3: return "Right stick press"
        case .up: return "D-pad up"
        case .down: return "D-pad down"
        case .left: return "D-pad left"
        case .right: return "D-pad right"
        case .home: return "Home"
        }
    }

    public static let face: Set<ControllerButton> = [.south, .east, .west, .north]
}

/// The OO-2 gamepad's buttons a controller button can be, in the order the pane offers them, with their names.
public enum OO2Buttons {
    public static let all: [(PadBits, String)] = [
        (.a, "A"), (.b, "B"), (.x, "X"), (.y, "Y"), (.l, "L"), (.r, "R"), (.start, "Start"), (.select, "Select"),
        (.up, "Up"), (.down, "Down"), (.left, "Left"), (.right, "Right"),
    ]

    public static func name(_ bits: PadBits) -> String { all.first { $0.0 == bits }?.1 ?? "None" }

    /// Its name on a small key in the pad's picture: "A", "Sel", "↑"; "" for none.
    public static func short(_ bits: PadBits) -> String {
        let shorter: [PadBits: String] = [.select: "Sel", .start: "Sta", .up: "↑", .down: "↓", .left: "←", .right: "→"]
        return shorter[bits] ?? all.first { $0.0 == bits }?.1 ?? ""
    }

    /// "A Start", or "" for nothing pressed.
    public static func describe(_ bits: PadBits) -> String {
        all.filter { bits.contains($0.0) }.map(\.1).joined(separator: " ")
    }
}

/// How the face buttons go to the card's A, B, X and Y.
public enum FaceButtons: String, CaseIterable, Sendable {
    /// As on a SNES-style pad, the card's set: A right, B below, X above, Y left.
    case byPlace = "place"
    /// As an Xbox-style pad's letters: A below, B right, X left, Y above.
    case byLetter = "letter"
}

/// A gamepad or joystick number set for a controller: auto (the lowest free), none, or 0-based n.
public enum Slot: Equatable, Hashable, Sendable {
    case auto, none, number(Int)
}

/// One controller's setting.
public struct ControllerSetting: Equatable, Sendable {
    public var gamepad: Slot = .auto
    public var joystick: Slot = .auto
    public var face: FaceButtons = .byPlace
    /// The buttons changed from their default, to what they are (empty: none).
    public private(set) var remap: [ControllerButton: PadBits] = [:]

    public init() {}

    /// A button's default on the card, with these face buttons.
    public static func defaultTarget(_ button: ControllerButton, _ face: FaceButtons) -> PadBits {
        switch (button, face) {
        case (.east, .byPlace), (.south, .byLetter): return .a
        case (.south, .byPlace), (.east, .byLetter): return .b
        case (.north, .byPlace), (.west, .byLetter): return .x
        case (.west, .byPlace), (.north, .byLetter): return .y
        case (.l1, _): return .l
        case (.r1, _): return .r
        case (.select, _): return .select
        case (.start, _): return .start
        case (.up, _): return .up
        case (.down, _): return .down
        case (.left, _): return .left
        case (.right, _): return .right
        default: return []
        }
    }

    /// What a button is on the card now.
    public func target(_ button: ControllerButton) -> PadBits { remap[button] ?? Self.defaultTarget(button, face) }

    /// A button to one of the card's (or none, []); its default clears the change.
    public mutating func setTarget(_ button: ControllerButton, _ bits: PadBits) {
        remap[button] = bits == Self.defaultTarget(button, face) ? nil : bits
    }

    /// Back to by place and no remap (the numbers stay).
    public mutating func resetButtons() {
        face = .byPlace
        remap = [:]
    }

    /// The card's bits for what is pressed, and the left stick's directions.
    public func map(_ pressed: Set<ControllerButton>, stick: StickBits = []) -> PadBits {
        var bits = PadBits(directions: stick)
        for b in pressed { bits.formUnion(target(b)) }
        return bits
    }

    var isDefault: Bool { self == ControllerSetting() }

    // Kept as a plain dictionary: "gamepad"/"joystick" (n, or -1 for none; absent, auto), "face" ("letter"; absent,
    // by place), "map" (a button's name to the card's bits, 0 for none).
    init(plist: [String: Any]) {
        func slot(_ key: String) -> Slot {
            guard let n = plist[key] as? Int else { return .auto }
            return n < 0 ? .none : .number(n)
        }
        gamepad = slot("gamepad")
        joystick = slot("joystick")
        face = (plist["face"] as? String).flatMap(FaceButtons.init(rawValue:)) ?? .byPlace
        for (name, bits) in plist["map"] as? [String: Int] ?? [:] {
            if let b = ControllerButton(rawValue: name) { setTarget(b, PadBits(rawValue: UInt16(truncatingIfNeeded: bits) & 0xFFF)) }
        }
    }

    var plist: [String: Any] {
        var d: [String: Any] = [:]
        func put(_ key: String, _ s: Slot) {
            switch s {
            case .auto: break
            case .none: d[key] = -1
            case .number(let n): d[key] = n
            }
        }
        put("gamepad", gamepad)
        put("joystick", joystick)
        if face != .byPlace { d["face"] = face.rawValue }
        if !remap.isEmpty { d["map"] = Dictionary(uniqueKeysWithValues: remap.map { ($0.key.rawValue, Int($0.value.rawValue)) }) }
        return d
    }
}

/// Every remembered controller's setting, by identity.
public struct ControllerSettings: Equatable, Sendable {
    public private(set) var byID: [String: ControllerSetting] = [:]

    public init() {}

    public static let defaultsKey = "controllers"

    public init(defaults: UserDefaults) {
        for (id, value) in defaults.dictionary(forKey: Self.defaultsKey) ?? [:] {
            if let d = value as? [String: Any] { byID[id] = ControllerSetting(plist: d) }
        }
    }

    public func save(to defaults: UserDefaults) {
        defaults.set(byID.mapValues(\.plist), forKey: Self.defaultsKey)
    }

    public subscript(id: String) -> ControllerSetting {
        get { byID[id] ?? ControllerSetting() }
        set { byID[id] = newValue.isDefault ? nil : newValue }
    }

    /// Gamepad `slot` for `id`, which has gamepad `current` now (nil: none). Another controller with that number,
    /// set to it or holding it now (`holder`), gets what `id` had: its number now if it was auto, else its setting.
    public mutating func setGamepad(_ id: String, _ slot: Slot, current: Int?, holder: String? = nil) {
        swap(id, slot, current: current, holder: holder, \.gamepad)
    }

    /// Joystick `slot` for `id`, as setGamepad.
    public mutating func setJoystick(_ id: String, _ slot: Slot, current: Int?, holder: String? = nil) {
        swap(id, slot, current: current, holder: holder, \.joystick)
    }

    private mutating func swap(_ id: String, _ slot: Slot, current: Int?, holder: String?,
                               _ key: WritableKeyPath<ControllerSetting, Slot>) {
        let had = self[id][keyPath: key]
        if case .number = slot, slot != had {
            let theirs: Slot = had == .auto ? current.map(Slot.number) ?? .auto : had
            let others = Set(byID.keys.filter { byID[$0]![keyPath: key] == slot } + (holder.map { [$0] } ?? []))
            for other in others where other != id { self[other][keyPath: key] = theirs }
        }
        self[id][keyPath: key] = slot
    }
}

/// The controllers' identities: each connected one, by its handle (the GameController object, the browser's index),
/// is its name, or its name and " #k" for the k-th alike connected, kept until it goes.
public struct ControllerIDs<Handle: Hashable> {
    private var ids: [Handle: String] = [:]
    public init() {}

    /// The controllers there are now, in the order the platform lists them. @return their identities, in that order
    public mutating func update(_ present: [(Handle, String)]) -> [String] {
        let here = Set(present.map(\.0))
        ids = ids.filter { here.contains($0.key) }
        return present.map { handle, name in
            if let id = ids[handle] { return id }
            var k = 1
            var id = name
            while ids.values.contains(id) {
                k += 1
                id = "\(name) #\(k)"
            }
            ids[handle] = id
            return id
        }
    }
}

/// The numbers of the USB card's gamepads (count 4) or the joysticks (count 2): a controller set to a number has it
/// whenever it is there (the first in the list if two are); the others (auto) take the lowest free one and keep it
/// until they go or a set one comes for it. None: no number. A controller with no number free waits for one.
public struct PadNumbers<ID: Hashable> {
    private var numbers: [ID: Int] = [:]
    public let count: Int
    public init(count: Int = 4) { self.count = count }

    public func number(of id: ID) -> Int? { numbers[id] }

    /// The controllers there are now, and each one's setting. @return the numbers that went from their controller
    /// (unplugged, or another's now), lowest first
    public mutating func update(_ present: [ID], slot: (ID) -> Slot = { _ in .auto }) -> [Int] {
        var next: [ID: Int] = [:]
        for id in present {
            if case .number(let n) = slot(id), (0..<count).contains(n), !next.values.contains(n) { next[id] = n }
        }
        let free = { (n: Int) in !next.values.contains(n) }
        for id in present where next[id] == nil && slot(id) != .none {
            if let n = numbers[id], free(n) { next[id] = n }
        }
        for id in present where next[id] == nil && slot(id) != .none {
            guard let n = (0..<count).first(where: free) else { break }
            next[id] = n
        }
        let gone = numbers.filter { next[$0.key] != $0.value }.map(\.value)
        numbers = next
        return gone.sorted()
    }
}
