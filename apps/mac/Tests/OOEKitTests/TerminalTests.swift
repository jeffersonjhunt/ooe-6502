// TerminalTests.swift — the COM1 terminal's text (OOEKit's Terminal: off, the page's crt/terminal.ts with a
// scrollback; on, the xterm of the OO-2's COM1 window) and the bytes its keys and mouse send.

import Testing

@testable import OOEKit

private func written(_ text: String, _ t: Terminal = Terminal()) -> Terminal {
    t.write(Array(text.utf8))
    return t
}

@Test func lineEndsOfEveryKindGiveOneNewLine() {
    #expect(written("A\rB\nC\r\nD\n\rE").text == "A\nB\nC\nD\n\nE")
}

@Test func bit7IsDroppedAndBackspaceMovesLeft() {
    let t = Terminal()
    t.write([0xC1, 0xC2, 0x08, 0x43]) // the Woz Monitor's "AB", BS, "C"
    #expect(t.text == "AC")
}

@Test func ansiMovesTheCursorAndErases() {
    #expect(written("HELLO\u{1B}[2DXY").text == "HELXY")
    #expect(written("ONE\r\nTWO\u{1B}[1;2HZ").text == "OZE\nTWO")
    #expect(written("ABCDEF\u{1B}[3D\u{1B}[K").text == "ABC")
    #expect(written("TOP\r\nBOTTOM\u{1B}[2J").text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
}

@Test func linesPastTheScreenScrollIntoAScrollbackThatKeepsItsCap() {
    let t = Terminal(scrollback: 10)
    for i in 0..<100 { t.write(Array("LINE \(i)\r\n".utf8)) }
    #expect(t.scrolled == 100 - Terminal.rows + 1)
    #expect(t.lines.count == 10 + Terminal.rows)
    #expect(t.dropped == t.scrolled - 10)
    #expect(t.line(0) == "LINE \(t.dropped)")
    #expect(t.line(t.top + t.row - 1) == "LINE 99")
}

@Test func keysBecomeWhatASerialTerminalSends() {
    #expect(SerialKeys.bytes(keyCode: 0x24, characters: "\r", modifiers: []) == [0x0D])
    #expect(SerialKeys.bytes(keyCode: 0x33, characters: "\u{7F}", modifiers: []) == [0x08])
    #expect(SerialKeys.bytes(keyCode: 0x00, characters: "A", modifiers: []) == [0x41])
    #expect(SerialKeys.bytes(keyCode: 0x00, characters: "a", modifiers: []) == [0x61])
    #expect(SerialKeys.bytes(keyCode: 0x08, characters: "c", modifiers: .control) == [0x03])
    #expect(SerialKeys.bytes(keyCode: 0x0C, characters: "q", modifiers: .command) == nil)
    #expect(SerialKeys.paste("ab\r\nCd\né") == Array("ab\rCd\r".utf8))
}

// MARK: the xterm (the OO-2's COM1 window, ooe-6502 issue 64)

private func xterm(_ text: String = "", columns: Int = 80, rows: Int = 24) -> Terminal {
    let t = Terminal()
    t.xterm = true
    t.resize(columns: columns, rows: rows)
    t.write(Array(text.utf8))
    return t
}

private func ascii(_ b: [UInt8]?) -> String? { b.map { String(decoding: $0, as: UTF8.self) } }

// Guards OODOS's ask (oodos issue 159: ESC [ 18 t, the cursor probe, ESC [ c) getting the window's size wrong, or a
// sixel "4" the window can't draw: COM1's programs lay themselves out by these answers.
@Test func theXtermAnswersItsSizeTheCursorsPlaceAndWhatItIs() {
    let t = xterm("\u{1B}[18t", columns: 100, rows: 40)
    #expect(ascii(t.takeReplies()) == "\u{1B}[8;40;100t")
    t.resize(columns: 132, rows: 43)
    t.write(Array("\u{1B}7\u{1B}[999;999H\u{1B}[6n\u{1B}8\u{1B}[c".utf8))
    #expect(ascii(t.takeReplies()) == "\u{1B}[43;132R\u{1B}[?62;22c")
    // UTF-8 found as OODOS finds it: a box character written at the top left takes one column.
    t.write(Array("\u{1B}[H┌\u{1B}[6n".utf8))
    #expect(ascii(t.takeReplies()) == "\u{1B}[1;2R")
    #expect(t.takeReplies().isEmpty)
}

// Guards EDIT's colours on COM1 (16-colour SGR, oodos issue 159) being lost or swapped.
@Test func sgrSetsSixteenColoursAndResetsThem() {
    let t = xterm("\u{1B}[37;44mA\u{1B}[97;101mB\u{1B}[0mC\u{1B}[1;31mD")
    let row = t.screenRow(0)
    #expect(row[0] == TermCell(0x41, TermAttr(fg: 7, bg: 4)))
    #expect(row[1] == TermCell(0x42, TermAttr(fg: 15, bg: 9)))
    #expect(row[2] == TermCell(0x43))
    #expect(row[3] == TermCell(0x44, TermAttr(fg: 1, flags: TermAttr.bold)))
    // An erase is in the background's colour, as xterm's.
    t.write(Array("\u{1B}[0;46m\u{1B}[2J".utf8))
    #expect(t.screenRow(5)[10].attr.bg == 6)
}

@Test func utf8AndLineDrawingShowAsTheirCharacters() {
    let t = xterm("┌──┐\r\n│é │\r\n\u{1B}(0lqqk\u{1B}(Bq")
    #expect(t.screenLine(0) == "┌──┐")
    #expect(t.screenLine(1) == "│é │")
    #expect(t.screenLine(2) == "┌──┐q")
    t.write([0x41, 0xFF, 0x42]) // a byte that isn't UTF-8
    #expect(t.screenLine(2).hasSuffix("A\u{FFFD}B"))
}

// Guards a full-screen program's last cell (the bottom right) scrolling its screen up a line.
@Test func theBottomRightCellIsWrittenWithoutAScroll() {
    let t = xterm(columns: 10, rows: 3)
    t.write(Array("\u{1B}[1;1Htop\u{1B}[3;10HZ".utf8))
    #expect(t.screenLine(0) == "top")
    #expect(t.screenLine(2) == "         Z")
    #expect(t.scrolled == 0)
    t.write(Array("!".utf8)) // the next character wraps
    #expect(t.scrolled == 1)
    #expect(t.screenLine(2) == "!")
}

// Guards the prompt's lines being lost to a full-screen program, or the program's screen left behind it (1049).
@Test func theSecondScreenIsAProgramsAndTheFirstComesBackAsItWas() {
    let t = xterm("A:\\> EDIT\r\n")
    t.write(Array("\u{1B}[?1049h\u{1B}[44m\u{1B}[2J\u{1B}[1;1HFile  Edit".utf8))
    #expect(t.alternate)
    #expect(t.text == "File  Edit")
    #expect(t.screenRow(10)[40].attr.bg == 4)
    t.write(Array("\u{1B}[?1049l\u{1B}[0m".utf8))
    #expect(!t.alternate)
    #expect(t.text == "A:\\> EDIT\n")
    #expect(t.row == 1 && t.col == 0)
}

// Guards the window's resize: the rows above the cursor go into the scrollback, none lost, and the next answer is
// the new size.
@Test func aSmallerWindowKeepsTheCursorsRowAndScrollsTheRestBack() {
    let t = xterm(columns: 80, rows: 24)
    for i in 0..<20 { t.write(Array("line \(i)\r\n".utf8)) }
    t.resize(columns: 60, rows: 10)
    #expect(t.width == 60 && t.height == 10)
    #expect(t.row == 9)
    #expect(t.line(t.top + 8) == "line 19")
    #expect(t.line(0) == "line 0")
    t.write(Array("\u{1B}[18t".utf8))
    #expect(ascii(t.takeReplies()) == "\u{1B}[8;10;60t")
}

// Guards the keys a terminal sends (oodos issue 159's decoder reads these): the cursor keys, the editing keys,
// F1-F12, xterm's modifiers, Option as Alt.
@Test func keysBecomeWhatAnXtermSends() {
    func k(_ code: UInt16, _ chars: String = "", _ m: KeyModifiers = [], app: Bool = false) -> String? {
        ascii(SerialKeys.xterm(keyCode: code, characters: chars, modifiers: m, appCursor: app))
    }
    #expect(k(0x7E) == "\u{1B}[A")
    #expect(k(0x7E, app: true) == "\u{1B}OA")
    #expect(k(0x7B, "", .shift) == "\u{1B}[1;2D")
    #expect(k(0x7C, "", [.control, .option]) == "\u{1B}[1;7C")
    #expect(k(0x73) == "\u{1B}[H")
    #expect(k(0x77) == "\u{1B}[F")
    #expect(k(0x72) == "\u{1B}[2~")
    #expect(k(0x75) == "\u{1B}[3~")
    #expect(k(0x74, "", .control) == "\u{1B}[5;5~")
    #expect(k(0x79) == "\u{1B}[6~")
    #expect(k(0x7A) == "\u{1B}OP")
    #expect(k(0x76, "", .shift) == "\u{1B}[1;2S")
    #expect(k(0x60) == "\u{1B}[15~")
    #expect(k(0x6F) == "\u{1B}[24~")
    #expect(k(0x07, "x", .option) == "\u{1B}x")
    #expect(k(0x07, "X", [.option, .shift]) == "\u{1B}X")
    #expect(k(0x07, "x", [.option, .control]) == "\u{1B}\u{18}")
    #expect(k(0x30, "\t", .shift) == "\u{1B}[Z")
    #expect(k(0x00, "A") == "A") // as the Mac typed it: no case changed
    #expect(k(0x0C, "q", .command) == nil)
}

// Guards the mouse in EDIT on COM1 (xterm's 1002 and 1006, oodos issue 159): a click, a drag, the wheel, and nothing
// when no program asked.
@Test func theMouseReportsAsTheModesAsk() {
    let t = xterm("\u{1B}[?1002h\u{1B}[?1006h")
    #expect(t.mouse == .drags && t.mouseSGR)
    func m(_ b: Int, _ k: SerialKeys.Mouse.Kind, _ x: Int, _ y: Int, _ mods: KeyModifiers = [], tracking: MouseTracking? = nil, sgr: Bool? = nil) -> String? {
        ascii(SerialKeys.mouse(SerialKeys.Mouse(button: b, kind: k, column: x, row: y, modifiers: mods),
                               tracking: tracking ?? t.mouse, sgr: sgr ?? t.mouseSGR))
    }
    #expect(m(0, .press, 4, 0) == "\u{1B}[<0;5;1M")
    #expect(m(0, .drag, 6, 2) == "\u{1B}[<32;7;3M")
    #expect(m(0, .release, 6, 2) == "\u{1B}[<0;7;3m")
    #expect(m(2, .press, 0, 0, .control) == "\u{1B}[<18;1;1M")
    #expect(m(65, .press, 1, 1) == "\u{1B}[<65;2;2M")
    #expect(m(0, .drag, 1, 1, tracking: .clicks) == nil)
    #expect(m(0, .press, 1, 1, sgr: false) == "\u{1B}[M \"\"") // 32 + the button, 32 + the column and row from 1
    #expect(m(0, .release, 1, 1, sgr: false) == "\u{1B}[M#\"\"")
    t.write(Array("\u{1B}[?1006l\u{1B}[?1002l".utf8))
    #expect(m(0, .press, 4, 0) == nil)
}

// Guards a debug line reaching COM1's screen (ooe-6502 issue 63's marker): the emulator splits COM1's bytes before
// the terminal has them, so a full-screen program's screen keeps its cells and the line is the Debug window's.
@Test func aDebugLineDuringAFullScreenProgramGoesToTheLogNotTheScreen() {
    let t = xterm("\u{1B}[?1049h\u{1B}[1;1HFile")
    let before = (0..<t.height).map(t.screenRow)
    let got = DebugSplitter().split(Array("\u{1B}_d;W;7;EDIT;disk nearly full\u{1B}\\".utf8), frame: 9)
    t.write(got.terminal)
    #expect((0..<t.height).map(t.screenRow) == before)
    #expect(got.lines == [DebugLine(frame: 9, level: .warning, pid: 7, text: "disk nearly full", name: "EDIT")])
}

@Test func theOO1sTerminalStaysAsItWas() {
    let t = Terminal()
    t.resize(columns: 120, rows: 50) // off: the size stays
    #expect(t.width == Terminal.columns && t.height == Terminal.rows)
    t.write(Array("A\rB\u{1B}[18t".utf8))
    #expect(t.text == "A\nB")
    #expect(t.takeReplies().isEmpty)
}
