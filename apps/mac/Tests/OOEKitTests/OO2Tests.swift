// OO2Tests.swift — the OO-2 0.12 kit through the C API's 65816 calls, as the app opens it (at launch, and File ▸
// OO-2 0.12 Kit): its machine file and the BIOS's labels beside it. With no card, the BIOS's banner on COM1, a lit
// frame and the ROM's monitor; a listing with the 24-bit labels; one instruction a step; the USB card's mouse, its
// mode read from the card and a picture point put where the program reads it.

import Foundation
import Testing

@testable import OOEKit

let repository = kitMachine.deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()
let oo2Machine = repository.appendingPathComponent("oo2/0.12/oo-2.machine")
let oo2Labels = repository.appendingPathComponent("oo2/0.12/bios.rom.lbl")

/// The ROM's monitor's prompt, after its line (oo-2's BIOS 0.7 on).
let oo2Monitor = "monitor: ? for its commands\r\n*"

func openedOO2() throws -> Machine {
    let m = Machine()
    try m.open(machine: oo2Machine, symbols: oo2Labels)
    return m
}

@Test func theOO2KitBootsToItsBannerALitScreenAndWithNoCardTheMonitor() throws {
    let m = try openedOO2()
    #expect(m.is65816 && m.cpu == "w65c816s")
    #expect(m.hasVideo && m.hasCard && m.hasUsb && m.hasSd)
    #expect(m.registers816.e) // out of reset in emulation mode
    let said = run(m, until: oo2Monitor, frames: 900)
    #expect(said.range(of: #"OO-2 BIOS \d+\.\d+"#, options: .regularExpression) != nil, "\(said)")
    #expect(said.contains("boot: SD: no card\r\n") && said.contains(oo2Monitor), "\(said)")
    let lit = m.withVideoFrame { px in stride(from: 0, to: px.count, by: 4).contains { px[$0] | px[$0 + 1] | px[$0 + 2] != 0 } }
    #expect(lit == true)
}

@Test func theListingFromALabelHasThe24BitLabels() throws {
    let m = try openedOO2()
    let putc = try #require(m.resolveLong("putc"))
    #expect(putc >> 16 == 0xFF && m.symbol(atLong: putc) == "putc") // bios.rom.lbl's: in the ROM's bank
    let lines = m.disassemblyLong(from: putc, count: 6, m8: true, x8: true, emulation: true)
    #expect(lines.count == 6 && lines[0].label == "putc")
    for (a, b) in zip(lines, lines.dropFirst()) {
        #expect(b.addr == (a.addr & 0xFF_0000) | ((a.addr + UInt32(a.bytes.count)) & 0xFFFF))
        #expect((1...4).contains(a.bytes.count) && !a.text.isEmpty)
    }
    #expect(m.disassemble(0xF800) == nil) // the 6502's call has nothing to say of a 65816
}

@Test func aStepIsOneInstruction() throws {
    let m = try openedOO2()
    _ = run(m, until: oo2Monitor, frames: 900)
    // A budget of one cycle is one instruction: its own cycles (at most 8, a long read-modify-write's, with wait
    // states), and an interrupt's entry if one is taken after it: never a run of instructions.
    for _ in 0..<20 {
        let before = m.registers816
        #expect(m.disassembleLong(before.pc, m8: before.m8, x8: before.x8) != nil)
        let cycles = m.cycles
        m.run(cycles: 1)
        #expect(m.cycles > cycles && m.lastCycles <= 16)
        #expect(m.registers816.pc >> 16 == UInt32(m.registers816.pbr))
    }
}

@Test func onTheOO2APicturePointIsTheCardsAndTheMacsPointerShowsAtTheMonitor() throws {
    // The OO-2's USB card is at $F8B000. App 1.2 read the mouse's mode at the OO-1's I/O offsets ($590-$59A), which
    // are nothing on the OO-2 and read $FF: absolute mode with limits of 65535, so it hid the Mac's pointer for every
    // program and every point landed in the corner, (639,479). The card's own registers, by C API 0.7.0, instead.
    let m = try openedOO2()
    _ = run(m, until: oo2Monitor, frames: 900)
    let mode = m.usbMouseMode
    #expect(!mode.absolute && mode.maxX == 639 && mode.maxY == 479) // relative, as the BIOS leaves it
    #expect(!m.programDrawsPointer) // so the Mac's pointer shows over the picture

    // Absolute mode, as EDIT sets it, by the monitor through the bus: the picture's middle is the card's.
    m.send("F8B010: 01\r")
    _ = run(m, until: "\r\n*", frames: 60)
    #expect(m.usbMouseAbsolute && m.programDrawsPointer)
    m.usbMouseAt(pictureX: 320, y: 240)
    m.send("F8B012.F8B015\r") // MX, MY: read by the machine, latched as a program reads them
    let said = run(m, until: "\r\n*", frames: 60)
    #expect(said.contains("F8B012: 40 01 F0 00"), "\(said)")
}

@Test func theGamepadsAreTheUsbCardsPads() throws {
    let m = try openedOO2()
    #expect(m.hasPads)
    _ = run(m, until: oo2Monitor, frames: 900)
    /// PAD0 to PAD3 at $F8B040-$F8B047 as a program reads them: by the ROM's monitor.
    func pads() -> String {
        m.send("F8B040.F8B047\r")
        return run(m, until: "\r\n*", frames: 60)
    }
    m.setPad(0, [.left, .a, .start])
    m.setPad(3, .b)
    #expect(m.pad(0) == [.left, .a, .start])
    var said = pads()
    #expect(said.contains("F8B040: 14 08 00 00 00 00 20 00"), "\(said)")
    m.unplugPad(0)
    said = pads()
    #expect(said.contains("F8B040: 00 00 00 00 00 00 20 00"), "\(said)")
}

@Test func aControllerKeepsItsGamepadNumberUntilItGoes() {
    var n = PadNumbers<String>()
    #expect(n.update(["p", "q", "r", "s", "t"]) == [])
    #expect(["p", "q", "r", "s"].map { n.number(of: $0) } == [0, 1, 2, 3] && n.number(of: "t") == nil)
    #expect(n.update(["q", "r", "s", "t"]) == [0])
    #expect(n.number(of: "t") == 0 && n.number(of: "q") == 1)
    #expect(PadBits(directions: [.up, .right, .fire]) == [.up, .right])
}
