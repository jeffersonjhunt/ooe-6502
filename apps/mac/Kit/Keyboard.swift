// Keyboard.swift — OOEKit: the Mac's keys as USB HID usages for the USB card, mapped as the web page maps
// them (apps/web/ui/src/crt/usb-keyboard.ts).
//
// The page maps KeyboardEvent.code, the physical key whatever the layout; a Mac's key events carry the same
// thing as a virtual key code (Carbon's kVK_ codes, which name ANSI positions). The card cooks the usages in
// its own US layout, as a real USB keyboard's go. A Mac key the page has no code for (fn, F13, F14 and F16 up,
// the keypad's =) sends nothing, as there. F15 is Pause (HID $48: what a PC keyboard's Pause/Break key is under
// macOS), OODOS 2.x's Break, which a Mac's keyboard has no key for. The page's rules hold too: Command with another key is the app's
// (its menus' shortcuts) unless Settings ▸ Keyboard sends it to the machine as a Control key (CommandKeys.swift, control()), and ⌘- and ⌥-arrows go as Home, End, Page Up, Page Down and Ctrl+← and → (arrow()),
// Shift, Control and Option are kept in step with each event's own flags, auto-repeat
// is the card's job (repeats are swallowed), and everything held is let go when the window loses focus.
// Letters come out as the Mac makes them, its own Caps Lock included: the app keeps no Caps Lock and never sends the
// Caps Lock key (the owner, 2026-12-20, ooe-6502 issue 73). A letter goes with Shift when the Mac's character is a
// capital and the card's own Caps Lock is off, or a small letter and it is on (`cardCaps`: the OO-1's card and the
// OO-2's before firmware 1.2 keep one, on from power-up; firmware 1.2 keeps none).

/// Virtual key code to HID usage: the page's table, through the code a browser gives each Mac key.
public enum KeyMap {
    /// HID Caps Lock.
    public static let capsLock: UInt8 = 0x39

    static let usages: [UInt16: UInt8] = [
        // letters (kVK_ANSI_A... are by position, not in order)
        0x00: 0x04, 0x0B: 0x05, 0x08: 0x06, 0x02: 0x07, 0x0E: 0x08, 0x03: 0x09, 0x05: 0x0A, 0x04: 0x0B,
        0x22: 0x0C, 0x26: 0x0D, 0x28: 0x0E, 0x25: 0x0F, 0x2E: 0x10, 0x2D: 0x11, 0x1F: 0x12, 0x23: 0x13,
        0x0C: 0x14, 0x0F: 0x15, 0x01: 0x16, 0x11: 0x17, 0x20: 0x18, 0x09: 0x19, 0x0D: 0x1A, 0x07: 0x1B,
        0x10: 0x1C, 0x06: 0x1D,
        // digits 1-9, 0
        0x12: 0x1E, 0x13: 0x1F, 0x14: 0x20, 0x15: 0x21, 0x17: 0x22, 0x16: 0x23, 0x1A: 0x24, 0x1C: 0x25,
        0x19: 0x26, 0x1D: 0x27,
        // Enter, Escape, Backspace (the Mac's Delete), Tab, Space, punctuation
        0x24: 0x28, 0x35: 0x29, 0x33: 0x2A, 0x30: 0x2B, 0x31: 0x2C, 0x1B: 0x2D, 0x18: 0x2E, 0x21: 0x2F,
        0x1E: 0x30, 0x2A: 0x31, 0x29: 0x33, 0x27: 0x34, 0x32: 0x35, 0x2B: 0x36, 0x2F: 0x37, 0x2C: 0x38,
        0x39: 0x39, // Caps Lock
        // F1-F12
        0x7A: 0x3A, 0x78: 0x3B, 0x63: 0x3C, 0x76: 0x3D, 0x60: 0x3E, 0x61: 0x3F, 0x62: 0x40, 0x64: 0x41,
        0x65: 0x42, 0x6D: 0x43, 0x67: 0x44, 0x6F: 0x45,
        0x71: 0x48, // F15: Pause (Break)
        // Help (a browser's Insert), Home, Page Up, forward Delete, End, Page Down, the arrows
        0x72: 0x49, 0x73: 0x4A, 0x74: 0x4B, 0x75: 0x4C, 0x77: 0x4D, 0x79: 0x4E, 0x7C: 0x4F, 0x7B: 0x50,
        0x7D: 0x51, 0x7E: 0x52,
        // the keypad: Clear (a browser's NumLock), / * - + Enter, 1-9, 0, .
        0x47: 0x53, 0x4B: 0x54, 0x43: 0x55, 0x4E: 0x56, 0x45: 0x57, 0x4C: 0x58,
        0x53: 0x59, 0x54: 0x5A, 0x55: 0x5B, 0x56: 0x5C, 0x57: 0x5D, 0x58: 0x5E, 0x59: 0x5F, 0x5B: 0x60,
        0x5C: 0x61, 0x52: 0x62, 0x41: 0x63,
        0x0A: 0x64, // the ISO key beside Shift (IntlBackslash)
        // the modifiers: Control, Shift, Option (Alt), Command (Meta); left then right
        0x3B: 0xE0, 0x38: 0xE1, 0x3A: 0xE2, 0x37: 0xE3, 0x3E: 0xE4, 0x3C: 0xE5, 0x3D: 0xE6, 0x36: 0xE7,
    ]

    /// The HID usage for a Mac virtual key code, or nil for a key the card has no usage for.
    public static func usage(forKeyCode code: UInt16) -> UInt8? { usages[code] }

    /// A letter's usage, a to z (HID's A is $04, in order), or nil for anything else.
    public static func usage(forLetter letter: Character) -> UInt8? {
        guard let a = letter.lowercased().unicodeScalars.first, letter.lowercased().count == 1,
              a.value >= 0x61, a.value <= 0x7A else { return nil }
        return UInt8(0x04 + a.value - 0x61)
    }
}

/// The modifier flags an event carries (NSEvent.ModifierFlags, without AppKit here).
public struct KeyModifiers: OptionSet, Sendable {
    public let rawValue: UInt8
    public init(rawValue: UInt8) { self.rawValue = rawValue }
    public static let shift = KeyModifiers(rawValue: 1)
    public static let control = KeyModifiers(rawValue: 2)
    public static let option = KeyModifiers(rawValue: 4)
    public static let command = KeyModifiers(rawValue: 8)
    /// The Mac's own Caps Lock: with Shift, it says whether the Mac makes a letter a capital.
    public static let capsLock = KeyModifiers(rawValue: 16)
}

/// The page's UsbKeyboard: keys down and up as usages, the modifiers kept in step with each event.
public final class UsbKeyboard {
    private var held = Set<UInt8>()
    private let send: (UInt8, Bool) -> Void
    private let cardCaps: () -> Bool

    /// - Parameters:
    ///   - cardCaps: the card's own Caps Lock now (Machine.usbCapsLock): off on firmware 1.2, which keeps none
    ///   - send: a key down or up, to the card
    public init(cardCaps: @escaping () -> Bool = { false }, send: @escaping (UInt8, Bool) -> Void) {
        self.cardCaps = cardCaps
        self.send = send
    }

    private static let commandKeys: Set<UInt16> = [0x37, 0x36]

    /// Press or release a modifier to match a flag: the left one if neither side is held.
    private func sync(_ on: Bool, _ left: UInt8, _ right: UInt8) {
        let isHeld = held.contains(left) || held.contains(right)
        if on && !isHeld {
            held.insert(left)
            send(left, true)
        } else if !on && isHeld {
            for u in [left, right] where held.remove(u) != nil { send(u, false) }
        }
    }

    /// A key went down. @return true if it went to the machine (the app should not act on it too)
    @discardableResult
    public func down(keyCode: UInt16, modifiers: KeyModifiers) -> Bool {
        if modifiers.contains(.command) && !Self.commandKeys.contains(keyCode) { return false } // the app's shortcut
        guard let usage = KeyMap.usage(forKeyCode: keyCode), usage != KeyMap.capsLock else { return false }
        if usage < 0xE0 {
            // A letter: Shift if the Mac's character (its Shift and its own Caps Lock) differs from the card's Caps Lock.
            let letter = usage >= 0x04 && usage <= 0x1D
            let capital = modifiers.contains(.shift) != modifiers.contains(.capsLock)
            sync(letter ? capital != cardCaps() : modifiers.contains(.shift), 0xE1, 0xE5)
            sync(modifiers.contains(.control), 0xE0, 0xE4)
            sync(modifiers.contains(.option), 0xE2, 0xE6)
        }
        if !held.contains(usage) {
            held.insert(usage)
            send(usage, true)
        }
        return true // auto-repeat is the card's: repeats from the host are swallowed
    }

    /// A key came up. @return true if the machine had it
    @discardableResult
    public func up(keyCode: UInt16) -> Bool {
        guard let usage = KeyMap.usage(forKeyCode: keyCode), held.remove(usage) != nil else { return false }
        send(usage, false)
        return true
    }

    /// A modifier changed (the Mac sends flagsChanged, not down and up, for these): down if now held, else up. The
    /// Mac's Caps Lock is the Mac's: never sent.
    public func modifier(keyCode: UInt16, isDown: Bool) {
        guard let usage = KeyMap.usage(forKeyCode: keyCode), usage >= 0xE0 else { return }
        if isDown, !held.contains(usage) {
            held.insert(usage)
            send(usage, true)
        } else if !isDown, held.remove(usage) != nil {
            send(usage, false)
        }
    }

    /// A Command shortcut sent as a Control key (CommandKeys.swift), as a real Control press: Shift, Option and
    /// Command let go first if the machine has them (the Mac's are still held, but the machine sees Control and the
    /// letter alone), then Control down, the letter down and up, Control up. Command's key-up never reaches the view
    /// while Command is held, so the whole press goes at once; the card takes the changes at its own pace.
    /// @return true if it went to the machine
    @discardableResult
    public func control(_ letter: Character) -> Bool {
        guard let usage = KeyMap.usage(forLetter: letter) else { return false }
        for u: UInt8 in [0xE1, 0xE5, 0xE2, 0xE6, 0xE3, 0xE7, 0xE0, 0xE4, usage] where held.remove(u) != nil { send(u, false) }
        send(0xE0, true)
        send(usage, true)
        send(usage, false)
        send(0xE0, false)
        return true
    }

    /// A Command- or Option-arrow sent as Home, End, Page Up, Page Down or Ctrl with an arrow (CommandKeys.swift,
    /// ArrowKeyMap), as a whole press. For Ctrl with an arrow, Control goes down first, before Option is let go: the
    /// machine has had Alt since the Mac's Option went down, and Alt let go with nothing between is a tap, which opens
    /// D-Flat's menu bar (as F10); Control held first makes it Alt+Ctrl, then Ctrl, which isn't. Then Option and
    /// Command let go if the machine has them, and Control (but for Ctrl with an arrow) and Shift unless the press
    /// keeps it (then Shift down if it isn't), the key down and up, Control up. Shift stays down with the Mac's, let
    /// go when the Mac's is. The whole press goes at once (Command's key-up never reaches the view while Command is
    /// held); a repeat from the Mac is another press. @return true: it went to the machine
    @discardableResult
    public func arrow(_ press: ArrowPress) -> Bool {
        if press.control, !held.contains(0xE0), !held.contains(0xE4) {
            held.insert(0xE0)
            send(0xE0, true)
        }
        var letGo: [UInt8] = [0xE2, 0xE6, 0xE3, 0xE7, press.usage]
        if !press.control { letGo += [0xE0, 0xE4] }
        if !press.shift { letGo += [0xE1, 0xE5] }
        for u in letGo where held.remove(u) != nil { send(u, false) }
        if press.shift { sync(true, 0xE1, 0xE5) }
        send(press.usage, true)
        send(press.usage, false)
        if press.control { for u: UInt8 in [0xE0, 0xE4] where held.remove(u) != nil { send(u, false) } }
        return true
    }

    /// Focus went elsewhere: let go of everything.
    public func releaseAll() {
        for usage in held { send(usage, false) }
        held.removeAll()
    }
}
