// OO2Tests.swift — the OO-2 proof machine through the C API's 65816 calls (0.4.0), as the app opens it: its file,
// the proof ROM and its labels; the banner on COM1, a lit frame, the registers, a listing with 24-bit labels, and
// one instruction a step.

import Foundation
import Testing

@testable import OOEKit

let repository = kitMachine.deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()
let oo2Machine = repository.appendingPathComponent("machines/oo2-proof/oo2-proof.machine")
let oo2Rom = repository.appendingPathComponent("test/host/roms/oo2proof.rom")
let oo2Labels = repository.appendingPathComponent("test/host/roms/oo2proof.lbl")

func openedOO2() throws -> Machine {
    let m = Machine()
    try m.open(machine: oo2Machine, rom: oo2Rom, symbols: oo2Labels)
    return m
}

@Test func theOO2ProofMachineBootsToItsBannerAndALitScreen() throws {
    let m = try openedOO2()
    #expect(m.is65816 && m.cpu == "w65c816s")
    #expect(m.hasVideo && m.hasCard && m.hasUsb) // M5: the Console card's revision 2, the USB card's
    #expect(m.registers816.e) // out of reset in emulation mode
    #expect(run(m, until: "OO-2 proof ROM", frames: 30).contains("OO-2 proof ROM"))
    runFrames(m, 60)
    let lit = m.withVideoFrame { px in stride(from: 0, to: px.count, by: 4).contains { px[$0] | px[$0 + 1] | px[$0 + 2] != 0 } }
    #expect(lit == true)
}

@Test func theListingFromThePCHasThe24BitLabels() throws {
    let m = try openedOO2()
    let entry = try #require(m.resolveLong("entry"))
    #expect(entry == 0xFF_F800 && m.symbol(atLong: entry) == "entry")
    let lines = m.disassemblyLong(from: entry, count: 6, m8: true, x8: true, emulation: true)
    #expect(lines.count == 6 && lines[0].label == "entry")
    for (a, b) in zip(lines, lines.dropFirst()) {
        #expect(b.addr == (a.addr & 0xFF_0000) | ((a.addr + UInt32(a.bytes.count)) & 0xFFFF))
        #expect((1...4).contains(a.bytes.count) && !a.text.isEmpty)
    }
    #expect(m.disassemble(0xF800) == nil) // the 6502's call has nothing to say of a 65816
}

@Test func aStepIsOneInstruction() throws {
    let m = try openedOO2()
    _ = run(m, until: "OO-2 proof ROM", frames: 30)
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
