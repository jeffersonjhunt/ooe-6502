// Joysticks.swift — OOEKit: the serial card's two digital joysticks from this Mac, as the web page has them
// (apps/web/ui/src/ui/joysticks.ts): game controllers, and keys for those without one.
//
// A controller (the app's GameController side) takes the lowest free stick and keeps it until it goes; a
// direction is the left stick past half way, or the d-pad, and any face button is fire. Keys are off by default,
// since they take the arrows and Space from the USB keyboard: while on, joystick 1 is the arrows and Space,
// joystick 2 W A S D and the left Shift, by physical key. A key pressed with Command, Control or Option is a
// shortcut, the keyboard's; who has a key is decided at its press and kept until it is let go. A stick's state
// is its controller's and its keys' together, and only changes go to the machine.

/// Mac virtual key code to (stick, bit): the page's KEYS, by the Mac's codes.
public enum StickKeys {
    public static let map: [UInt16: (Int, StickBits)] = [
        0x7E: (0, .up), 0x7D: (0, .down), 0x7B: (0, .left), 0x7C: (0, .right), 0x31: (0, .fire),
        0x0D: (1, .up), 0x01: (1, .down), 0x00: (1, .left), 0x02: (1, .right), 0x38: (1, .fire),
    ]
}

/// The two sticks' state, from keys and controllers, sent on change.
public final class Joysticks {
    public static let deadZone: Float = 0.5

    /// Keys drive the sticks (off by default).
    public var keysOn = false {
        didSet { if !keysOn { releaseKeys() } }
    }

    private var keyBits: [StickBits] = [[], []]
    private var padBits: [StickBits] = [[], []]
    private var sent: [StickBits] = [[], []]
    /// Keys a stick has (held), so their key-up goes there too.
    private var held = Set<UInt16>()
    private let send: (Int, StickBits) -> Void

    public init(send: @escaping (Int, StickBits) -> Void) { self.send = send }

    /// What stick n has pressed now.
    public func pressed(_ n: Int) -> StickBits { keyBits[n].union(padBits[n]) }

    private func flush() {
        for n in 0..<2 where pressed(n) != sent[n] {
            sent[n] = pressed(n)
            send(n, sent[n])
        }
    }

    /// A key went down. @return true if a stick took it (the keyboard should not have it too)
    public func keyDown(keyCode: UInt16, shortcut: Bool) -> Bool {
        guard keysOn, let (n, bit) = StickKeys.map[keyCode] else { return false }
        if held.contains(keyCode) { return true } // a repeat
        if shortcut { return false }
        held.insert(keyCode)
        keyBits[n].insert(bit)
        flush()
        return true
    }

    /// A key came up. @return true if a stick had it
    public func keyUp(keyCode: UInt16) -> Bool {
        guard held.remove(keyCode) != nil, let (n, bit) = StickKeys.map[keyCode] else { return false }
        keyBits[n].remove(bit)
        flush()
        return true
    }

    /// The left Shift (a modifier: flagsChanged) as joystick 2's fire. @return true if taken
    public func shift(isDown: Bool) -> Bool {
        guard keysOn else { return false }
        return isDown ? keyDown(keyCode: 0x38, shortcut: false) : keyUp(keyCode: 0x38)
    }

    /// Whether the left Shift is a stick's now (the keyboard should not shift with it).
    public var shiftTaken: Bool { held.contains(0x38) }

    /// Focus went: every key let go.
    public func releaseKeys() {
        held.removeAll()
        keyBits = [[], []]
        flush()
    }

    /// A controller's state for stick n.
    public func setPad(_ n: Int, _ bits: StickBits) {
        padBits[n] = bits
        flush()
    }

    /// A controller's reading as stick bits: the left stick past the dead zone or the d-pad, and fire.
    public static func padBits(x: Float, y: Float, up: Bool, down: Bool, left: Bool, right: Bool, fire: Bool) -> StickBits {
        var b: StickBits = []
        if up || y > deadZone { b.insert(.up) } // GameController's y is up-positive
        if down || y < -deadZone { b.insert(.down) }
        if left || x < -deadZone { b.insert(.left) }
        if right || x > deadZone { b.insert(.right) }
        if fire { b.insert(.fire) }
        return b
    }

    /// "up fire", or "" for nothing pressed.
    public static func describe(_ bits: StickBits) -> String {
        [(StickBits.up, "up"), (.down, "down"), (.left, "left"), (.right, "right"), (.fire, "fire")]
            .filter { bits.contains($0.0) }.map(\.1).joined(separator: " ")
    }
}

/// The numbers of the USB card's gamepads: each controller takes the lowest free one, 0-3, and keeps it until it
/// goes, as on the card. A fifth waits for one.
public struct PadNumbers<ID: Hashable> {
    private var numbers: [ID: Int] = [:]
    public init() {}

    public func number(of id: ID) -> Int? { numbers[id] }

    /// The controllers there are now. @return the numbers of those that went
    public mutating func update(_ present: [ID]) -> [Int] {
        let gone = numbers.filter { !present.contains($0.key) }
        for id in gone.keys { numbers[id] = nil }
        for id in present where numbers[id] == nil {
            guard let free = (0..<4).first(where: { !numbers.values.contains($0) }) else { break }
            numbers[id] = free
        }
        return gone.values.sorted()
    }
}
