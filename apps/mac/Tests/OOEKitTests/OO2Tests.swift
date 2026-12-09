// OO2Tests.swift — the OO-2 0.12 kit through the C API's 65816 calls, as the app opens it (at launch, and File ▸
// OO-2 0.12 Kit): its machine file and the BIOS's labels beside it. With no card, the BIOS's banner on COM1, a lit
// frame and the ROM's monitor; a listing with the 24-bit labels; one instruction a step.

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
    #expect(said.contains("OO-2 BIOS 0.12"), "\(said)")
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
