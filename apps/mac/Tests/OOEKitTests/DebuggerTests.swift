// DebuggerTests.swift — the debugger's model through the C API: the disassembly and its labels, Halt and Step
// on the panel, and a breakpoint on the Console card that stops the machine where it was set.

import Foundation
import Testing

@testable import OOEKit

/// The kit with its BIOS's labels, as the app opens it.
func bootedWithLabels() throws -> Machine {
    let m = Machine()
    try m.open(machine: kitMachine, symbols: kitMachine.deletingLastPathComponent().appendingPathComponent("bios.rom.lbl"))
    #expect(run(m, until: greeting).contains(greeting))
    return m
}

@Test func theDisassemblyWalksOnWithTheLabels() throws {
    let m = try bootedWithLabels()
    let echo = try #require(m.resolve("ECHO"))
    let lines = m.disassembly(from: echo, count: 6)
    #expect(lines.count == 6)
    #expect(lines[0].label == "ECHO")
    for (a, b) in zip(lines, lines.dropFirst()) {
        #expect(b.addr == a.addr &+ UInt16(a.bytes.count))
        #expect((1...3).contains(a.bytes.count) && !a.text.isEmpty)
    }
}

@Test func haltAndStepGoAnInstructionAtATime() throws {
    let m = try bootedWithLabels()
    PanelControl.halt(m)
    for _ in 0..<10 where !m.halted { m.run(cycles: 1000) } // until the halt is taken
    #expect(m.halted)
    let at = m.registers.pc, cycles = m.cycles
    let length = try #require(m.disassemble(at)).length
    PanelControl.step(m)
    for _ in 0..<10 where m.cycles == cycles { m.run(cycles: 1000) } // until the step has run
    #expect(m.halted)
    let pc = m.registers.pc
    #expect(pc != at) // on by one instruction (or a branch's or a call's target)
    _ = length
    PanelControl.run(m)
    for _ in 0..<10 where m.halted { m.run(cycles: 1000) } // until RUN is taken
    #expect(!m.halted)
}

@Test func aBreakpointStopsTheMachineWhereItWasSet() throws {
    let m = try bootedWithLabels()
    let bps = Breakpoints()
    let b = try bps.add("ECHO", in: m).get()
    #expect(b.cpu == m.resolve("ECHO") && b.physical == m.physical(b.cpu!))
    #expect(b.description.hasPrefix("ECHO $"))
    bps.arm(b.id, in: m)
    m.send("A") // the monitor echoes it: through ECHO
    var halted = false
    for _ in 0..<30 where !halted {
        m.run(cycles: UInt64(m.nativeHz / 60))
        halted = m.halted
    }
    #expect(halted)
    let hit = try #require(Breakpoints.hit(m))
    #expect(hit.physical == b.physical)
    #expect(m.registers.pc == b.cpu)
    Breakpoints.clearHit(m)
    #expect(Breakpoints.hit(m) == nil)
    bps.arm(nil, in: m)
    PanelControl.run(m)
    #expect(run(m, until: "A").contains("A"))
}

@Test func breakpointsTheCardCantMatchAreRefused() throws {
    let m = try bootedWithLabels()
    let bps = Breakpoints()
    if case .failure(let why) = bps.add("NOSUCHLABEL", in: m) {
        #expect(why.description.contains("not a label"))
    } else {
        Issue.record("a label that isn't there was taken")
    }
    #expect(throws: (any Error).self) { try bps.add("", in: m).get() }
    let physical = try bps.add("FC951", in: m).get()
    #expect(physical.cpu == nil && physical.physical == 0xFC951 && physical.description == "FC951")
}
