// Terminal.swift — OOEKit: the serial terminal's text, fed with the machine's serial output (COM1).
//
// The web page's terminal (apps/web/ui/src/crt/terminal.ts), at its level and no further, with scrollback:
//
// - CR starts a new line, and an LF straight after a CR is swallowed, so CR, LF and CRLF endings all give one
//   new line; a lone LF is a new line too. BS moves left. Bit 7 is dropped (the Woz Monitor sets it), and
//   anything else below space, or DEL, is ignored. Writing past column 80 wraps.
// - ANSI's cursor and erase controls, as OODOS sends them on the serial line: ESC [ n A, B, C, D move the
//   cursor n (1 if none), stopping at the edges; ESC [ row ; col H (or f) moves to that row and column, from 1;
//   ESC [ J and ESC [ K erase to the end of the screen and of the line, 1 to their start, 2 all of it. Any
//   other ESC [ sequence is dropped, to its final byte; an ESC not followed by [ is ignored.
//
// The screen is the last 30 lines (80 x 30, as the page's); the cursor moves only there. A new line past the
// bottom row scrolls the top one into the scrollback, which keeps `scrollback` lines and drops the oldest.
// A view shows `lines`: what scrolled off stays as it was, so a view appends it (`scrolled`, `dropped` say how
// many lines came and went) and redraws only the screen.

import Foundation

public final class Terminal {
    public static let columns = 80, rows = 30

    /// Lines kept above the screen.
    public let scrollback: Int
    /// Every line: the scrollback, then the screen's `rows` (blank-padded to `columns`).
    public private(set) var lines: [[UInt8]]
    public private(set) var row = 0, col = 0
    /// Lines that scrolled off the screen, ever.
    public private(set) var scrolled = 0
    /// Lines dropped from the top of the scrollback, ever.
    public private(set) var dropped = 0
    /// Changed since the last `takeChanged()`.
    private var changed = true

    private var afterCr = false
    /// 0, 1 after ESC, 2 in an ESC [ sequence (its parameters in `params`).
    private var esc = 0
    private var params: [UInt8] = []

    private static let blank = [UInt8](repeating: 0x20, count: columns)

    public init(scrollback: Int = 5_000) {
        self.scrollback = scrollback
        lines = Array(repeating: Self.blank, count: Self.rows)
    }

    /// The first line of the screen in `lines`.
    public var top: Int { lines.count - Self.rows }

    public func write(_ bytes: [UInt8]) {
        for b in bytes { put(b & 0x7F) }
    }

    /// Whether anything changed since the last call.
    public func takeChanged() -> Bool {
        defer { changed = false }
        return changed
    }

    public func clear() {
        lines = Array(repeating: Self.blank, count: Self.rows)
        row = 0
        col = 0
        scrolled = 0
        dropped = 0
        afterCr = false
        esc = 0
        changed = true
    }

    /// A line as text, its trailing blanks dropped.
    public func line(_ i: Int) -> String {
        var l = lines[i][...]
        while l.last == 0x20 { l = l.dropLast() }
        return String(decoding: l, as: Unicode.ASCII.self)
    }

    /// Everything, scrollback and screen, with the screen's blank lines past the cursor dropped.
    public var text: String {
        var end = lines.count
        while end > top + row + 1 && line(end - 1).isEmpty { end -= 1 }
        return (0..<end).map(line).joined(separator: "\n")
    }

    private func put(_ c: UInt8) {
        if esc == 1 {
            esc = 0
            if c == 0x5B {
                esc = 2
                params = []
                return
            }
        } else if esc == 2 {
            if (0x40...0x7E).contains(c) {
                esc = 0
                control(c)
            } else if c >= 0x20 {
                params.append(c)
            }
            return
        }
        changed = true
        switch c {
        case 0x1B:
            esc = 1
            afterCr = false
            return
        case 0x0A where afterCr:
            afterCr = false
            return
        default:
            break
        }
        afterCr = c == 0x0D
        if c == 0x0D || c == 0x0A {
            newline()
        } else if c == 0x08 {
            if col > 0 { col -= 1 }
        } else if c >= 0x20 && c != 0x7F {
            if col >= Self.columns { newline() }
            lines[top + row][col] = c
            col += 1
        }
    }

    /// An ESC [ sequence's final byte `f`, with its parameters.
    private func control(_ f: UInt8) {
        changed = true
        let n = String(decoding: params, as: Unicode.ASCII.self).split(separator: ";", omittingEmptySubsequences: false)
            .map { Int($0) ?? 0 }
        let first = n.first ?? 0, count = max(1, first)
        let c = min(col, Self.columns - 1)
        switch f {
        case UInt8(ascii: "A"): moveTo(row - count, c)
        case UInt8(ascii: "B"): moveTo(row + count, c)
        case UInt8(ascii: "C"): moveTo(row, c + count)
        case UInt8(ascii: "D"): moveTo(row, c - count)
        case UInt8(ascii: "H"), UInt8(ascii: "f"): moveTo(max(1, first) - 1, max(1, n.count > 1 ? n[1] : 0) - 1)
        case UInt8(ascii: "J"): erase(first, at: row * Self.columns + c, from: 0, to: Self.rows * Self.columns)
        case UInt8(ascii: "K"): erase(first, at: row * Self.columns + c, from: row * Self.columns, to: (row + 1) * Self.columns)
        default: break
        }
    }

    private func moveTo(_ r: Int, _ c: Int) {
        row = min(max(r, 0), Self.rows - 1)
        col = min(max(c, 0), Self.columns - 1)
    }

    /// Erase the screen's cells from the cursor `at` to `to` (mode 0), from `from` through it (1), or all of
    /// from-to (2); cells count from the screen's top left.
    private func erase(_ mode: Int, at: Int, from: Int, to: Int) {
        guard mode <= 2 else { return }
        let (a, b) = mode == 1 ? (from, at + 1) : mode == 2 ? (from, to) : (at, to)
        for cell in a..<b { lines[top + cell / Self.columns][cell % Self.columns] = 0x20 }
    }

    private func newline() {
        col = 0
        if row < Self.rows - 1 {
            row += 1
            return
        }
        lines.append(Self.blank)
        scrolled += 1
        if top > scrollback {
            let over = top - scrollback
            lines.removeFirst(over)
            dropped += over
        }
    }
}

/// Keys and pastes to the bytes a serial terminal sends (the page's crt/keyboard.ts): Return is CR, Delete
/// (backspace) BS, Escape ESC, Tab HT, Control with a letter its control code. With caps on (the page's
/// default: the Woz Monitor knows only capitals) letters go up in case. Command is the app's (its menus);
/// Option's characters are typed if they are ASCII.
public enum SerialKeys {
    /// Mac key codes with a byte of their own: Return, Enter, Tab, Delete, Escape.
    private static let named: [UInt16: UInt8] = [0x24: 0x0D, 0x4C: 0x0D, 0x30: 0x09, 0x33: 0x08, 0x35: 0x1B]

    /// The bytes for a key: its Mac key code, the characters it made ignoring Control (NSEvent's
    /// charactersIgnoringModifiers keeps Shift), and its modifiers. nil for a key the terminal doesn't take.
    public static func bytes(keyCode: UInt16, characters: String, modifiers: KeyModifiers, caps: Bool) -> [UInt8]? {
        if modifiers.contains(.command) { return nil }
        if let b = named[keyCode] { return [b] }
        guard characters.unicodeScalars.count == 1, let s = characters.unicodeScalars.first, s.value < 0x80 else {
            return nil
        }
        var c = UInt8(s.value)
        if modifiers.contains(.control) {
            let upper = c >= 0x61 && c <= 0x7A ? c - 0x20 : c
            return (0x40...0x5F).contains(upper) ? [upper & 0x1F] : nil
        }
        guard c >= 0x20 && c != 0x7F else { return nil }
        if caps && c >= 0x61 && c <= 0x7A { c -= 0x20 }
        return [c]
    }

    /// Pasted text: line ends become CR, anything else that isn't printable ASCII or a tab is dropped.
    public static func paste(_ text: String, caps: Bool) -> [UInt8] {
        var out: [UInt8] = []
        var lastCr = false
        for s in (caps ? text.uppercased() : text).unicodeScalars {
            let v = s.value
            if v == 0x0A && lastCr {
                lastCr = false
                continue
            }
            lastCr = v == 0x0D
            if v == 0x0D || v == 0x0A {
                out.append(0x0D)
            } else if v == 0x09 || (v >= 0x20 && v < 0x7F) {
                out.append(UInt8(v))
            }
        }
        return out
    }
}
