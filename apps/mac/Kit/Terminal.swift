// Terminal.swift — OOEKit: the COM1 terminal's screen, fed with the machine's serial output (COM1), and the bytes
// its keys and mouse send (ooe-6502 issue 64).
//
// It has two ways of reading COM1, `xterm` off or on.
//
// Off (the OO-1's, and OODOS 1.x's): the web page's terminal (apps/web/ui/src/crt/terminal.ts) as it was, at its
// level and no further, 80 x 30 with a scrollback:
//
// - CR starts a new line, and an LF straight after a CR is swallowed, so CR, LF and CRLF endings all give one
//   new line; a lone LF is a new line too. BS moves left. Bit 7 is dropped (the Woz Monitor sets it), and
//   anything else below space, or DEL, is ignored. Writing past column 80 wraps.
// - ANSI's cursor and erase controls, as OODOS sends them on the serial line: ESC [ n A, B, C, D move the
//   cursor n (1 if none), stopping at the edges; ESC [ row ; col H (or f) moves to that row and column, from 1;
//   ESC [ J and ESC [ K erase to the end of the screen and of the line, 1 to their start, 2 all of it. Any
//   other ESC [ sequence is dropped, to its final byte; an ESC not followed by [ is ignored.
//
// On (the OO-2's: OODOS 2.14's full-screen programs on COM1, oodos issue 159): an xterm, as far as OODOS and the
// programs on COM1 use one, at the size its window gives it (resize()):
//
// - UTF-8 (a byte that isn't is shown as U+FFFD), and DEC's line drawing (ESC ( 0, back with ESC ( B).
// - CR to the line's start, LF (and VT, FF) down a line and to its start, BS left, HT to the next multiple of 8;
//   writing in the last column waits there, so the next character wraps (and the bottom right cell is written
//   without a scroll).
// - The cursor's moves (CUU CUD CUF CUB CNL CPL CHA VPA CUP HVP, IND NEL RI, ESC 7 and ESC 8, CSI s and u), the
//   erases (ED, EL, ECH), inserts and deletes (ICH DCH IL DL), scrolling (SU SD) and the scroll region (DECSTBM).
// - SGR: bold, dim, underline, reverse, hidden, their ends, and 16 colours (30-37, 90-97, 40-47, 100-107, 39, 49;
//   a 256-colour or RGB one as the nearest of the 16).
// - Modes: the cursor keys' application form (?1), wrapping (?7), the cursor shown (?25), the mouse's reports
//   (?1000 presses, ?1002 with moves while a button is held, ?1003 taken as 1002; ?1006 their SGR form), and the
//   second screen (?1049, ?1047, ?47), which has no scrollback.
// - Answers, kept for the caller to send back on COM1 (takeReplies()): the size (CSI 18 t: ESC [ 8 ; rows ; cols t),
//   the cursor's place (CSI 6 n), the status (CSI 5 n) and what it is (CSI c: ESC [ ? 62 ; 22 c, a VT220 without
//   sixel's 4, as the window draws none).
// - OSC 0 and 2 set the title (`title`); any other OSC, DCS (a sixel image), APC, PM or SOS string is taken whole
//   and dropped (OODOS's debug lines are taken out before: DebugSplitter).
//
// The screen is `height` rows of `width` cells, each a character and its colours. A new line past the bottom of the
// first screen (its scroll region the whole screen) scrolls the top row into the scrollback, which keeps
// `scrollback` lines and drops the oldest. A view shows the lines: what scrolled off stays as it was, so a view
// appends it (`scrolled`, `dropped` say how many lines came and went) and redraws only the screen.

import Foundation

/// A cell's look: its colours (0-15, in ANSI's order: 0 black, 1 red ... 7 white, 8-15 bright; `TermAttr.normal` the
/// window's own) and its styles.
public struct TermAttr: Equatable, Sendable {
    public static let normal: UInt8 = 255
    public static let bold: UInt8 = 1, dim: UInt8 = 2, underline: UInt8 = 4, reverse: UInt8 = 8, hidden: UInt8 = 16

    public var fg: UInt8
    public var bg: UInt8
    public var flags: UInt8

    public init(fg: UInt8 = TermAttr.normal, bg: UInt8 = TermAttr.normal, flags: UInt8 = 0) {
        self.fg = fg
        self.bg = bg
        self.flags = flags
    }

    public static let plain = TermAttr()
}

/// A cell: a character (a Unicode scalar's value; a space when blank) and its look.
public struct TermCell: Equatable, Sendable {
    public var ch: UInt32
    public var attr: TermAttr

    public init(_ ch: UInt32 = 0x20, _ attr: TermAttr = .plain) {
        self.ch = ch
        self.attr = attr
    }

    public static let blank = TermCell()
}

/// What a program has the mouse report (xterm's modes).
public enum MouseTracking: Int, Sendable {
    case off = 0
    /// 1000: presses and releases (and the wheel).
    case clicks = 1000
    /// 1002: those, and moves while a button is held.
    case drags = 1002
}

public final class Terminal {
    /// The size off (fixed), and on until a window gives another.
    public static let columns = 80, rows = 30

    /// Lines kept above the screen.
    public let scrollback: Int
    /// The xterm's way (on) or the OO-1's (off): set by the machine. A change starts the screen again.
    public var xterm = false {
        didSet {
            guard xterm != oldValue else { return }
            if !xterm { size(Self.columns, Self.rows) }
            clear()
        }
    }
    public private(set) var width = Terminal.columns, height = Terminal.rows
    /// The cursor, on the screen shown; `col` is `width` while a character written in the last column waits to wrap.
    public private(set) var row = 0, col = 0
    /// Lines that scrolled off the screen into the scrollback, ever.
    public private(set) var scrolled = 0
    /// Lines dropped from the top of the scrollback, ever.
    public private(set) var dropped = 0

    // The xterm's state, read by the window.
    /// The second screen is shown (?1049).
    public private(set) var alternate = false
    public private(set) var cursorShown = true
    /// The cursor keys' application form (?1): ESC O A, not ESC [ A.
    public private(set) var appCursor = false
    public private(set) var mouse = MouseTracking.off
    /// The mouse reports in SGR's form (?1006).
    public private(set) var mouseSGR = false
    /// The title a program gave the window (OSC 0 or 2), "" for none.
    public private(set) var title = ""

    /// The scrollback, oldest first, and the two screens.
    private var history: [[TermCell]] = []
    private var main: [[TermCell]]
    private var alt: [[TermCell]]
    /// Changed since the last `takeChanged()`.
    private var changed = true
    private var replies: [UInt8] = []

    // Off: as the page's terminal.
    private var afterCr = false
    /// 0, 1 after ESC, 2 in an ESC [ sequence (its parameters in `params`).
    private var esc = 0
    private var params: [UInt8] = []

    // On.
    private enum State {
        case ground, esc, csi, string, stringEsc
        /// After ESC (: G0's set (0 line drawing, else ASCII).
        case charset
        /// After ESC ) * + # or space: the byte that follows taken, nothing set.
        case skip
    }
    private var state = State.ground
    /// The string's kind: ] (OSC, its title kept) or another (dropped).
    private var stringKind: UInt8 = 0
    private var stringBytes: [UInt8] = []
    private var utf8Left = 0
    private var utf8Code: UInt32 = 0
    private var attr = TermAttr.plain
    private var lineDrawing = false
    private var wraps = true
    private var regionTop = 0, regionBottom = Terminal.rows - 1
    private var saved = (row: 0, col: 0, attr: TermAttr.plain, lineDrawing: false)
    /// The first screen's cursor while the second is shown.
    private var mainSaved = (row: 0, col: 0)

    public init(scrollback: Int = 5_000) {
        self.scrollback = scrollback
        main = Self.grid(Self.columns, Self.rows)
        alt = Self.grid(Self.columns, Self.rows)
    }

    private static func grid(_ w: Int, _ h: Int) -> [[TermCell]] {
        Array(repeating: Array(repeating: TermCell.blank, count: w), count: h)
    }

    // MARK: what a view reads

    /// The lines: the scrollback's, then the first screen's `height`.
    public var lineCount: Int { history.count + height }
    /// Every line: the scrollback, then the first screen.
    public var lines: [[TermCell]] { history + main }
    /// The first line of the first screen in `lines`.
    public var top: Int { history.count }

    /// Line `i` of `lines`, its cells.
    public func cells(_ i: Int) -> [TermCell] { i < history.count ? history[i] : main[i - history.count] }

    /// Row `r` of the screen shown (the second, while it is on).
    public func screenRow(_ r: Int) -> [TermCell] { alternate ? alt[r] : main[r] }

    /// A line as text, its trailing blanks dropped.
    public func line(_ i: Int) -> String { Self.string(cells(i)) }

    /// A row of the screen shown as text, its trailing blanks dropped.
    public func screenLine(_ r: Int) -> String { Self.string(screenRow(r)) }

    static func string(_ cells: [TermCell]) -> String {
        var end = cells.count
        while end > 0 && cells[end - 1].ch == 0x20 { end -= 1 }
        var s = String.UnicodeScalarView()
        for c in cells[..<end] { s.append(Unicode.Scalar(c.ch) ?? "\u{FFFD}") }
        return String(s)
    }

    /// What is shown, as text: the scrollback and the first screen, its blank lines past the cursor dropped; or the
    /// second screen, its blank lines at the end dropped.
    public var text: String {
        if alternate {
            var end = height
            while end > 1 && screenLine(end - 1).isEmpty { end -= 1 }
            return (0..<end).map(screenLine).joined(separator: "\n")
        }
        var end = lineCount
        while end > top + row + 1 && line(end - 1).isEmpty { end -= 1 }
        return (0..<end).map(line).joined(separator: "\n")
    }

    /// Whether anything changed since the last call.
    public func takeChanged() -> Bool {
        defer { changed = false }
        return changed
    }

    /// The terminal's answers since the last call, for COM1's input.
    public func takeReplies() -> [UInt8] {
        defer { replies = [] }
        return replies
    }

    // MARK: what the machine and the window do

    public func write(_ bytes: [UInt8]) {
        if xterm {
            for b in bytes { feed(b) }
        } else {
            for b in bytes { put(b & 0x7F) }
        }
    }

    /// Everything as it was at the start: the screens and the scrollback blank, the modes off; the size kept.
    public func clear() {
        history = []
        main = Self.grid(width, height)
        alt = Self.grid(width, height)
        row = 0
        col = 0
        scrolled = 0
        dropped = 0
        afterCr = false
        esc = 0
        state = .ground
        utf8Left = 0
        replies = []
        alternate = false
        cursorShown = true
        appCursor = false
        mouse = .off
        mouseSGR = false
        title = ""
        attr = .plain
        lineDrawing = false
        wraps = true
        regionTop = 0
        regionBottom = height - 1
        saved = (0, 0, .plain, false)
        mainSaved = (0, 0)
        changed = true
    }

    /// The window's size in cells (xterm on only; off, the screen stays 80 x 30). The first screen keeps its top left,
    /// rows above the cursor going into the scrollback when it gets too short for it; the second keeps its top left.
    public func resize(columns w: Int, rows h: Int) {
        guard xterm, w > 0, h > 0, w != width || h != height else { return }
        size(w, h)
    }

    private func size(_ w: Int, _ h: Int) {
        let mainRow = alternate ? mainSaved.row : row
        let over = max(0, mainRow + 1 - h)
        if over > 0 {
            history += main.prefix(over)
            main.removeFirst(over)
            scrolled += over
            trimHistory()
            if alternate { mainSaved.row -= over } else { row -= over }
        }
        main = Self.fit(main, w, h)
        alt = Self.fit(alt, w, h)
        width = w
        height = h
        row = min(max(row, 0), h - 1)
        col = min(col, w - 1)
        mainSaved = (min(mainSaved.row, h - 1), min(mainSaved.col, w - 1))
        saved.row = min(saved.row, h - 1)
        saved.col = min(saved.col, w - 1)
        regionTop = 0
        regionBottom = h - 1
        changed = true
    }

    private static func fit(_ g: [[TermCell]], _ w: Int, _ h: Int) -> [[TermCell]] {
        var out = g.prefix(h).map { r in
            r.count >= w ? Array(r.prefix(w)) : r + Array(repeating: TermCell.blank, count: w - r.count)
        }
        while out.count < h { out.append(Array(repeating: .blank, count: w)) }
        return out
    }

    private func trimHistory() {
        if history.count > scrollback {
            let over = history.count - scrollback
            history.removeFirst(over)
            dropped += over
        }
    }

    // MARK: off: the page's terminal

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
            col = 0
            lineFeed()
        } else if c == 0x08 {
            if col > 0 { col -= 1 }
        } else if c >= 0x20 && c != 0x7F {
            if col >= width {
                col = 0
                lineFeed()
            }
            main[row][col] = TermCell(UInt32(c))
            col += 1
        }
    }

    /// An ESC [ sequence's final byte `f`, with its parameters (off).
    private func control(_ f: UInt8) {
        changed = true
        let n = numbers(params)
        let first = n.first ?? 0, count = max(1, first)
        let c = min(col, width - 1)
        switch f {
        case UInt8(ascii: "A"): moveTo(row - count, c)
        case UInt8(ascii: "B"): moveTo(row + count, c)
        case UInt8(ascii: "C"): moveTo(row, c + count)
        case UInt8(ascii: "D"): moveTo(row, c - count)
        case UInt8(ascii: "H"), UInt8(ascii: "f"): moveTo(max(1, first) - 1, max(1, n.count > 1 ? n[1] : 0) - 1)
        case UInt8(ascii: "J"): eraseScreen(first, plain: true)
        case UInt8(ascii: "K"): eraseLine(first, plain: true)
        default: break
        }
    }

    /// A sequence's numbers, by its semicolons (an empty one 0); anything but digits in one ends it.
    private func numbers(_ p: [UInt8]) -> [Int] {
        String(decoding: p, as: Unicode.ASCII.self).split(separator: ";", omittingEmptySubsequences: false)
            .map { Int($0.prefix(while: { $0 >= "0" && $0 <= "9" })) ?? 0 }
    }

    // MARK: on: the xterm

    private func feed(_ b: UInt8) {
        changed = true
        switch state {
        case .ground:
            if utf8Left > 0 {
                if b & 0xC0 == 0x80 {
                    utf8Code = utf8Code << 6 | UInt32(b & 0x3F)
                    utf8Left -= 1
                    if utf8Left == 0 { printChar(utf8Code < 0x80 || utf8Code > 0x10FFFF ? 0xFFFD : utf8Code) }
                    return
                }
                utf8Left = 0
                printChar(0xFFFD)
            }
            if b == 0x1B {
                state = .esc
            } else if b < 0x20 || b == 0x7F {
                c0(b)
            } else if b < 0x80 {
                printChar(UInt32(b))
            } else if b & 0xE0 == 0xC0 {
                utf8Code = UInt32(b & 0x1F)
                utf8Left = 1
            } else if b & 0xF0 == 0xE0 {
                utf8Code = UInt32(b & 0x0F)
                utf8Left = 2
            } else if b & 0xF8 == 0xF0 {
                utf8Code = UInt32(b & 0x07)
                utf8Left = 3
            } else {
                printChar(0xFFFD)
            }
        case .esc:
            state = .ground
            escape(b)
        case .charset:
            state = .ground
            lineDrawing = b == UInt8(ascii: "0")
        case .skip:
            state = .ground
        case .csi:
            if (0x40...0x7E).contains(b) {
                state = .ground
                csi(b)
            } else if b == 0x1B {
                state = .esc
            } else if b >= 0x20 && params.count < 64 {
                params.append(b)
            }
        case .string:
            if b == 0x1B {
                state = .stringEsc
            } else if b == 0x07 && stringKind == UInt8(ascii: "]") {
                state = .ground
                endString()
            } else if stringBytes.count < 256 {
                stringBytes.append(b)
            }
        case .stringEsc:
            if b == UInt8(ascii: "\\") {
                state = .ground
                endString()
            } else if b != 0x1B {
                state = .string
            }
        }
    }

    private func c0(_ b: UInt8) {
        switch b {
        case 0x0D: col = 0
        case 0x0A, 0x0B, 0x0C:
            col = 0
            lineFeed()
        case 0x08: col = max(0, min(col, width - 1) - 1)
        case 0x09: col = min(width - 1, (min(col, width - 1) / 8 + 1) * 8)
        default: break
        }
    }

    private func escape(_ b: UInt8) {
        switch b {
        case UInt8(ascii: "["):
            state = .csi
            params = []
        case UInt8(ascii: "]"), UInt8(ascii: "P"), UInt8(ascii: "_"), UInt8(ascii: "^"), UInt8(ascii: "X"):
            state = .string
            stringKind = b
            stringBytes = []
        case UInt8(ascii: "("): state = .charset
        case UInt8(ascii: ")"), UInt8(ascii: "*"), UInt8(ascii: "+"), UInt8(ascii: "#"), UInt8(ascii: " "): state = .skip
        case UInt8(ascii: "7"): saveCursor()
        case UInt8(ascii: "8"): restoreCursor()
        case UInt8(ascii: "D"): lineFeed()
        case UInt8(ascii: "E"):
            col = 0
            lineFeed()
        case UInt8(ascii: "M"): reverseLineFeed()
        case UInt8(ascii: "c"): clear()
        default: break // ESC = and ESC > (the keypad's forms) and the rest: nothing
        }
    }

    private func endString() {
        if stringKind == UInt8(ascii: "]") {
            let s = String(decoding: stringBytes, as: UTF8.self)
            if let semi = s.firstIndex(of: ";"), ["0", "2"].contains(s[..<semi]) {
                title = String(s[s.index(after: semi)...].prefix(64))
            }
        }
        stringBytes = []
    }

    private func printChar(_ cp: UInt32) {
        var cp = cp
        if lineDrawing, (0x5F...0x7E).contains(cp) { cp = Self.decGraphics[Int(cp - 0x5F)] }
        if col >= width {
            if wraps {
                col = 0
                lineFeed()
            } else {
                col = width - 1
            }
        }
        let cell = TermCell(cp, attr)
        if alternate { alt[row][col] = cell } else { main[row][col] = cell }
        col += 1
    }

    /// DEC's special graphics for _ through ~: the line drawing a VT100 has.
    private static let decGraphics: [UInt32] = [
        0x00A0, 0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1, 0x2424, 0x240B, 0x2518, 0x2510,
        0x250C, 0x2514, 0x253C, 0x23BA, 0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524, 0x2534, 0x252C, 0x2502,
        0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7,
    ]

    /// A blank in the current background (as xterm erases).
    private func blankCell() -> TermCell { TermCell(0x20, TermAttr(bg: attr.bg)) }

    private func blankLine() -> [TermCell] { Array(repeating: blankCell(), count: width) }

    /// Down a line: at the scroll region's bottom, the region scrolls up.
    private func lineFeed() {
        if row == regionBottom {
            scrollUp(1, intoHistory: true)
        } else if row < height - 1 {
            row += 1
        }
    }

    private func reverseLineFeed() {
        if row == regionTop {
            scrollDown(1)
        } else if row > 0 {
            row -= 1
        }
    }

    /// The scroll region up `n`. A line feed's, on the first screen with the whole screen its region: the top rows
    /// into the scrollback. Otherwise they are lost.
    private func scrollUp(_ n: Int, intoHistory: Bool = false) {
        let n = min(n, regionBottom - regionTop + 1)
        guard n > 0 else { return }
        if intoHistory && !alternate && regionTop == 0 && regionBottom == height - 1 {
            history += main.prefix(n)
            main.removeFirst(n)
            let blank = xterm ? blankLine() : Array(repeating: TermCell.blank, count: width)
            for _ in 0..<n { main.append(blank) }
            scrolled += n
            trimHistory()
            return
        }
        let blank = blankLine()
        edit { g in
            for _ in 0..<n {
                g.remove(at: regionTop)
                g.insert(blank, at: regionBottom)
            }
        }
    }

    private func scrollDown(_ n: Int) {
        let n = min(n, regionBottom - regionTop + 1)
        guard n > 0 else { return }
        let blank = blankLine()
        edit { g in
            for _ in 0..<n {
                g.remove(at: regionBottom)
                g.insert(blank, at: regionTop)
            }
        }
    }

    private func edit(_ body: (inout [[TermCell]]) -> Void) {
        if alternate { body(&alt) } else { body(&main) }
    }

    private func moveTo(_ r: Int, _ c: Int) {
        row = min(max(r, 0), height - 1)
        col = min(max(c, 0), width - 1)
    }

    private func saveCursor() { saved = (row, min(col, width - 1), attr, lineDrawing) }

    private func restoreCursor() {
        moveTo(saved.row, saved.col)
        attr = saved.attr
        lineDrawing = saved.lineDrawing
    }

    /// ED: from the cursor to the end (0), from the start through the cursor (1), or all (2, and 3).
    private func eraseScreen(_ mode: Int, plain: Bool = false) {
        guard mode <= (plain ? 2 : 3) else { return }
        let blank = plain ? TermCell.blank : blankCell()
        let c = min(col, width - 1), w = width, h = height, at = row
        edit { g in
            for r in 0..<h {
                let span: Range<Int>
                switch mode {
                case 0: span = r < at ? 0..<0 : r == at ? c..<w : 0..<w
                case 1: span = r > at ? 0..<0 : r == at ? 0..<(c + 1) : 0..<w
                default: span = 0..<w
                }
                for i in span { g[r][i] = blank }
            }
        }
    }

    /// EL: from the cursor to the line's end (0), from its start through the cursor (1), or all of it (2).
    private func eraseLine(_ mode: Int, plain: Bool = false) {
        guard mode <= 2 else { return }
        let blank = plain ? TermCell.blank : blankCell()
        let c = min(col, width - 1), at = row
        let span = mode == 1 ? 0..<(c + 1) : mode == 2 ? 0..<width : c..<width
        edit { g in for i in span { g[at][i] = blank } }
    }

    private func csi(_ f: UInt8) {
        let lead = params.first
        let isPrivate = lead == UInt8(ascii: "?")
        let isOther = lead == UInt8(ascii: ">") || lead == UInt8(ascii: "=") || lead == UInt8(ascii: "<")
        // CSI n SP q (the cursor's shape) and the rest with an intermediate byte: the far end's own, nothing here.
        if let last = params.last, (0x20...0x2F).contains(last) { return }
        let n = numbers(isPrivate || isOther ? Array(params.dropFirst()) : params)
        if isPrivate {
            if f == UInt8(ascii: "h") || f == UInt8(ascii: "l") { for m in n { mode(m, f == UInt8(ascii: "h")) } }
            return
        }
        if isOther { return } // (CSI > c, the secondary attributes, and the like: no answer)
        let p0 = n.first ?? 0
        let count = max(1, p0)
        let c = min(col, width - 1), at = row
        switch f {
        case UInt8(ascii: "A"): moveTo(max(row - count, row >= regionTop ? regionTop : 0), c)
        case UInt8(ascii: "B"), UInt8(ascii: "e"): moveTo(min(row + count, row <= regionBottom ? regionBottom : height - 1), c)
        case UInt8(ascii: "C"), UInt8(ascii: "a"): moveTo(row, c + count)
        case UInt8(ascii: "D"): moveTo(row, c - count)
        case UInt8(ascii: "E"): moveTo(row + count, 0)
        case UInt8(ascii: "F"): moveTo(row - count, 0)
        case UInt8(ascii: "G"), UInt8(ascii: "`"): moveTo(row, count - 1)
        case UInt8(ascii: "d"): moveTo(count - 1, c)
        case UInt8(ascii: "H"), UInt8(ascii: "f"): moveTo(max(1, p0) - 1, max(1, n.count > 1 ? n[1] : 0) - 1)
        case UInt8(ascii: "J"): eraseScreen(p0)
        case UInt8(ascii: "K"): eraseLine(p0)
        case UInt8(ascii: "X"):
            let blank = blankCell(), span = c..<min(width, c + count)
            edit { g in for i in span { g[at][i] = blank } }
        case UInt8(ascii: "@"), UInt8(ascii: "P"):
            let blank = blankCell(), k = min(count, width - c), insert = f == UInt8(ascii: "@")
            edit { g in
                if insert {
                    g[at].removeLast(k)
                    g[at].insert(contentsOf: Array(repeating: blank, count: k), at: c)
                } else {
                    g[at].removeSubrange(c..<(c + k))
                    g[at] += Array(repeating: blank, count: k)
                }
            }
            col = c
        case UInt8(ascii: "L"), UInt8(ascii: "M"):
            guard row >= regionTop && row <= regionBottom else { return }
            let top = regionTop
            regionTop = row
            if f == UInt8(ascii: "L") { scrollDown(count) } else { scrollUp(count) }
            regionTop = top
            col = 0
        case UInt8(ascii: "S"): scrollUp(count)
        case UInt8(ascii: "T"): scrollDown(count)
        case UInt8(ascii: "m"): sgr(n)
        case UInt8(ascii: "r"):
            let t = max(1, p0) - 1, b = (n.count > 1 && n[1] > 0 ? n[1] : height) - 1
            if t < b && b < height {
                regionTop = t
                regionBottom = b
                moveTo(0, 0)
            }
        case UInt8(ascii: "s"): saveCursor()
        case UInt8(ascii: "u"): restoreCursor()
        case UInt8(ascii: "n"):
            if p0 == 6 { reply("\u{1B}[\(row + 1);\(c + 1)R") } else if p0 == 5 { reply("\u{1B}[0n") }
        case UInt8(ascii: "c"):
            if p0 == 0 { reply("\u{1B}[?62;22c") }
        case UInt8(ascii: "t"):
            if p0 == 18 { reply("\u{1B}[8;\(height);\(width)t") }
        default: break
        }
    }

    private func reply(_ s: String) { replies += Array(s.utf8) }

    private func mode(_ m: Int, _ on: Bool) {
        switch m {
        case 1: appCursor = on
        case 7: wraps = on
        case 25: cursorShown = on
        case 1000: mouse = on ? .clicks : .off
        case 1002, 1003: mouse = on ? .drags : .off
        case 1006: mouseSGR = on
        case 1049, 1047, 47: second(on, saving: m == 1049, clearing: m != 47)
        case 1048: if on { saveCursor() } else { restoreCursor() }
        default: break
        }
    }

    /// The second screen on or off: 1049 saves the cursor and clears the screen on the way in, 1047 clears it.
    private func second(_ on: Bool, saving: Bool, clearing: Bool) {
        guard on != alternate else { return }
        if on {
            if saving { saveCursor() }
            mainSaved = (row, min(col, width - 1))
            alternate = true
            if clearing { alt = Self.grid(width, height) }
        } else {
            alternate = false
            moveTo(mainSaved.row, mainSaved.col)
            if saving { restoreCursor() }
        }
    }

    private func sgr(_ n: [Int]) {
        var i = 0
        let n = n.isEmpty ? [0] : n
        while i < n.count {
            let v = n[i]
            switch v {
            case 0: attr = .plain
            case 1: attr.flags |= TermAttr.bold
            case 2: attr.flags |= TermAttr.dim
            case 4: attr.flags |= TermAttr.underline
            case 7: attr.flags |= TermAttr.reverse
            case 8: attr.flags |= TermAttr.hidden
            case 21, 22: attr.flags &= ~(TermAttr.bold | TermAttr.dim)
            case 24: attr.flags &= ~TermAttr.underline
            case 27: attr.flags &= ~TermAttr.reverse
            case 28: attr.flags &= ~TermAttr.hidden
            case 30...37: attr.fg = UInt8(v - 30)
            case 39: attr.fg = TermAttr.normal
            case 40...47: attr.bg = UInt8(v - 40)
            case 49: attr.bg = TermAttr.normal
            case 90...97: attr.fg = UInt8(v - 90 + 8)
            case 100...107: attr.bg = UInt8(v - 100 + 8)
            case 38, 48:
                var colour: UInt8?
                if i + 2 < n.count && n[i + 1] == 5 {
                    colour = Self.nearest(index: n[i + 2])
                    i += 2
                } else if i + 4 < n.count && n[i + 1] == 2 {
                    colour = Self.nearest(r: n[i + 2], g: n[i + 3], b: n[i + 4])
                    i += 4
                }
                if let colour { if v == 38 { attr.fg = colour } else { attr.bg = colour } }
            default: break
            }
            i += 1
        }
    }

    /// The 16 colours' RGB, as the PC's (VGA's) are, in ANSI's order: what the window draws them as.
    public static let palette: [(r: Int, g: Int, b: Int)] = [
        (0, 0, 0), (0xAA, 0, 0), (0, 0xAA, 0), (0xAA, 0x55, 0), (0, 0, 0xAA), (0xAA, 0, 0xAA), (0, 0xAA, 0xAA),
        (0xAA, 0xAA, 0xAA), (0x55, 0x55, 0x55), (0xFF, 0x55, 0x55), (0x55, 0xFF, 0x55), (0xFF, 0xFF, 0x55),
        (0x55, 0x55, 0xFF), (0xFF, 0x55, 0xFF), (0x55, 0xFF, 0xFF), (0xFF, 0xFF, 0xFF),
    ]

    /// A 256-colour index as the nearest of the 16.
    static func nearest(index i: Int) -> UInt8 {
        if i < 16 { return UInt8(max(0, i)) }
        if i >= 232 {
            let l = 8 + (min(i, 255) - 232) * 10
            return nearest(r: l, g: l, b: l)
        }
        let k = i - 16, steps = [0, 95, 135, 175, 215, 255]
        return nearest(r: steps[k / 36], g: steps[k / 6 % 6], b: steps[k % 6])
    }

    static func nearest(r: Int, g: Int, b: Int) -> UInt8 {
        var best = 0, bestD = Int.max
        for (i, p) in palette.enumerated() {
            let d = (p.r - r) * (p.r - r) + (p.g - g) * (p.g - g) + (p.b - b) * (p.b - b)
            if d < bestD {
                best = i
                bestD = d
            }
        }
        return UInt8(best)
    }
}

/// Keys and pastes to the bytes a serial terminal sends (the page's crt/keyboard.ts): Return is CR, Delete
/// (backspace) BS, Escape ESC, Tab HT, Control with a letter its control code. Letters go as the Mac made them
/// (its own Caps Lock and Shift): no case is changed. Command is the app's (its menus); Option's characters are
/// typed if they are ASCII.
///
/// The xterm's (`xterm(...)`, the OO-2's COM1 window) adds the keys a terminal sends: the arrows (ESC [ A, or ESC O A
/// in the cursor keys' application form), Home and End (ESC [ H, F), Help as Insert, Forward Delete, Page Up and
/// Page Down (ESC [ 2 ~, 3 ~, 5 ~, 6 ~), F1-F4 (ESC O P-S) and F5-F12 (ESC [ 15 ~ to 24 ~), each with xterm's
/// modifier when one is held (ESC [ 1 ; m A, ESC [ 3 ; m ~: m is 1, and Shift 1, Option 2, Control 4); Shift-Tab
/// (ESC [ Z); and Option as Alt, Escape before the key (Option-X is ESC x).
public enum SerialKeys {
    /// Mac key codes with a byte of their own: Return, Enter, Tab, Delete, Escape.
    private static let named: [UInt16: UInt8] = [0x24: 0x0D, 0x4C: 0x0D, 0x30: 0x09, 0x33: 0x08, 0x35: 0x1B]

    /// The bytes for a key: its Mac key code, the characters it made ignoring Control (NSEvent's
    /// charactersIgnoringModifiers keeps Shift), and its modifiers. nil for a key the terminal doesn't take.
    public static func bytes(keyCode: UInt16, characters: String, modifiers: KeyModifiers) -> [UInt8]? {
        if modifiers.contains(.command) { return nil }
        if let b = named[keyCode] { return [b] }
        guard characters.unicodeScalars.count == 1, let s = characters.unicodeScalars.first, s.value < 0x80 else {
            return nil
        }
        let c = UInt8(s.value)
        if modifiers.contains(.control) {
            let upper = c >= 0x61 && c <= 0x7A ? c - 0x20 : c
            return (0x40...0x5F).contains(upper) ? [upper & 0x1F] : nil
        }
        guard c >= 0x20 && c != 0x7F else { return nil }
        return [c]
    }

    /// The keys with a sequence, by Mac key code: ESC [ (or ESC O) and a letter, or ESC [ n ~.
    private enum Seq {
        case letter(UInt8, ss3: Bool)
        case tilde(Int)
    }

    private static let sequences: [UInt16: Seq] = [
        0x7E: .letter(UInt8(ascii: "A"), ss3: false), 0x7D: .letter(UInt8(ascii: "B"), ss3: false),
        0x7C: .letter(UInt8(ascii: "C"), ss3: false), 0x7B: .letter(UInt8(ascii: "D"), ss3: false),
        0x73: .letter(UInt8(ascii: "H"), ss3: false), 0x77: .letter(UInt8(ascii: "F"), ss3: false),
        0x72: .tilde(2), 0x75: .tilde(3), 0x74: .tilde(5), 0x79: .tilde(6),
        0x7A: .letter(UInt8(ascii: "P"), ss3: true), 0x78: .letter(UInt8(ascii: "Q"), ss3: true),
        0x63: .letter(UInt8(ascii: "R"), ss3: true), 0x76: .letter(UInt8(ascii: "S"), ss3: true),
        0x60: .tilde(15), 0x61: .tilde(17), 0x62: .tilde(18), 0x64: .tilde(19), 0x65: .tilde(20), 0x6D: .tilde(21),
        0x67: .tilde(23), 0x6F: .tilde(24),
    ]

    /// The xterm's bytes for a key (the OO-2's COM1 window): `characters` as for bytes(), but made with neither
    /// Control nor Option (charactersIgnoringModifiers); `appCursor` the terminal's ?1.
    public static func xterm(keyCode: UInt16, characters: String, modifiers: KeyModifiers, appCursor: Bool = false) -> [UInt8]? {
        if modifiers.contains(.command) { return nil }
        let esc: UInt8 = 0x1B, csi: [UInt8] = [0x1B, UInt8(ascii: "[")]
        if let seq = sequences[keyCode] {
            var m = 1
            if modifiers.contains(.shift) { m += 1 }
            if modifiers.contains(.option) { m += 2 }
            if modifiers.contains(.control) { m += 4 }
            switch seq {
            case .letter(let f, let ss3):
                if m > 1 { return csi + Array("1;\(m)".utf8) + [f] }
                let cursor = (UInt8(ascii: "A")...UInt8(ascii: "D")).contains(f) || f == UInt8(ascii: "H") || f == UInt8(ascii: "F")
                return [esc, ss3 || (cursor && appCursor) ? UInt8(ascii: "O") : UInt8(ascii: "["), f]
            case .tilde(let k):
                return csi + Array((m > 1 ? "\(k);\(m)" : "\(k)").utf8) + [UInt8(ascii: "~")]
            }
        }
        if keyCode == 0x30 && modifiers.contains(.shift) { return csi + [UInt8(ascii: "Z")] }
        var plain = modifiers
        plain.remove(.option)
        guard let b = bytes(keyCode: keyCode, characters: characters, modifiers: plain) else { return nil }
        return modifiers.contains(.option) ? [esc] + b : b
    }

    /// A mouse event for xterm's reports: the button (0 left, 1 middle, 2 right; 64 and 65 the wheel up and down),
    /// pressed, released or moved with it held, at a cell (from 0).
    public struct Mouse: Sendable {
        public enum Kind: Sendable { case press, release, drag }
        public var button: Int
        public var kind: Kind
        public var column: Int
        public var row: Int
        public var modifiers: KeyModifiers

        public init(button: Int, kind: Kind, column: Int, row: Int, modifiers: KeyModifiers = []) {
            self.button = button
            self.kind = kind
            self.column = column
            self.row = row
            self.modifiers = modifiers
        }
    }

    /// The report for `e` under the terminal's modes, or nil where they ask for none (off; a move under 1000; the
    /// wheel's release): SGR's ESC [ < b ; x ; y M (m for a release), else the first form, ESC [ M and the bytes
    /// 32 + b, 32 + x, 32 + y (a release is button 3; past column or row 223, nothing).
    public static func mouse(_ e: Mouse, tracking: MouseTracking, sgr: Bool) -> [UInt8]? {
        if tracking == .off || (e.kind == .drag && tracking != .drags) { return nil }
        if e.kind == .release && e.button >= 64 { return nil }
        var b = e.button
        if e.modifiers.contains(.shift) { b += 4 }
        if e.modifiers.contains(.option) { b += 8 }
        if e.modifiers.contains(.control) { b += 16 }
        if e.kind == .drag { b += 32 }
        let x = e.column + 1, y = e.row + 1
        if sgr { return Array("\u{1B}[<\(b);\(x);\(y)\(e.kind == .release ? "m" : "M")".utf8) }
        if e.kind == .release { b = b & ~3 | 3 }
        guard x <= 223, y <= 223 else { return nil }
        return [0x1B, UInt8(ascii: "["), UInt8(ascii: "M"), UInt8(32 + b), UInt8(32 + x), UInt8(32 + y)]
    }

    /// Pasted text: line ends become CR, anything else that isn't printable ASCII or a tab is dropped.
    public static func paste(_ text: String) -> [UInt8] {
        var out: [UInt8] = []
        var lastCr = false
        for s in text.unicodeScalars {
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
