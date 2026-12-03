// TerminalTests.swift — the serial terminal's text (OOEKit's Terminal, the page's crt/terminal.ts with a
// scrollback) and the bytes its keys send.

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
    #expect(SerialKeys.bytes(keyCode: 0x24, characters: "\r", modifiers: [], caps: true) == [0x0D])
    #expect(SerialKeys.bytes(keyCode: 0x33, characters: "\u{7F}", modifiers: [], caps: true) == [0x08])
    #expect(SerialKeys.bytes(keyCode: 0x00, characters: "a", modifiers: [], caps: true) == [0x41])
    #expect(SerialKeys.bytes(keyCode: 0x00, characters: "a", modifiers: [], caps: false) == [0x61])
    #expect(SerialKeys.bytes(keyCode: 0x08, characters: "c", modifiers: .control, caps: true) == [0x03])
    #expect(SerialKeys.bytes(keyCode: 0x0C, characters: "q", modifiers: .command, caps: true) == nil)
    #expect(SerialKeys.paste("ab\r\ncd\né", caps: true) == Array("AB\rCD\r".utf8))
}
