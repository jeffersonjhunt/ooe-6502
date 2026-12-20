// OO2WindowTests.swift — the OO-2's window's parts through OOEKit, on kit 0.14 at the ROM's monitor (no card): the
// C API 0.5.0 wrappers the window reads (lights816()'s A20-A23 and TOPRAM, usbLeds, traceLong()'s bank), the
// keyboard's letters by the card's own Caps Lock (0.10.0's usbCapsLock) on each kit family,
// and the 24-bit breakpoints (docs/plans/oo2-mac.md, M8): a label in the ROM's bank stops the machine there, an
// address above $FFFFF is taken, and each kind of machine keeps its own saved list.

import Foundation
import Testing

@testable import OOEKit

/// Kit 0.14 at its ROM's monitor, with no card.
func oo2AtTheMonitor() throws -> Machine {
    let m = try openedOO2()
    let said = run(m, until: oo2Monitor, frames: 900)
    #expect(said.contains(oo2Monitor), "\(said)")
    return m
}

/// The panel's HALT switch down, and the halt's stop cycle latched (one cycle more), so an EXAM's cycle is the one the
/// lamps show after it, not the stop cycle.
func haltedByThePanel(_ m: Machine) -> Bool {
    PanelControl.halt(m)
    for _ in 0..<10 where !m.halted { m.run(cycles: 1000) }
    m.run(cycles: 1)
    return m.halted
}

/// LOAD ADRS at `addr`, then EXAM (taken at the next run; halted, time stands still).
func exam(_ m: Machine, _ addr: UInt32) {
    m.setSwitches(addr)
    m.press(.load)
    m.press(.exam)
    m.run(cycles: 1)
}

/// The Console card's CTRL, and its revision 2 bit that has EXAM and DEP drive /TOPRAM (console_card.h).
let consoleCtrl: UInt8 = 0x06, ctrlTopram: UInt8 = 0x10

@Test func lights816CarriesA20AndOnlyAnExamUnderTheTopMegabyteLightsTopram() throws {
    let m = try oo2AtTheMonitor()
    #expect(haltedByThePanel(m))
    exam(m, 0x12_3456)
    let l = try #require(m.lights816())
    #expect(l.count == 37)
    for bit in 0..<20 { #expect(l[bit] == Float(0x12_3456 >> bit & 1), "A\(bit)") }
    #expect(l[32] == 1) // A20
    #expect(l[33] + l[34] + l[35] == 0) // A21-A23
    #expect(l[36] == 0) // TOPRAM: one EXAM can't light both A20 and TOPRAM
    #expect(m.lights()?.count == 32) // the OO-1's 32 stay as they were
    // TOPRAM: an address in the top megabyte, with CTRL's TOPRAM bit.
    m.cardWrite(consoleCtrl, m.cardRead(consoleCtrl) | ctrlTopram)
    exam(m, 0xF0_1234)
    let top = try #require(m.lights816())
    #expect(top[32] + top[33] + top[34] + top[35] == 4)
    #expect(top[36] == 1)
}

@Test func theMacsCapsLockKeyIsNeverSentAndTheLightIsTheProgramsOnKit014() throws {
    // Firmware 1.2 keeps no Caps Lock (ooe-6502 issue 73): none in the card, its light dark until a program writes
    // LEDS, and the Mac's Caps Lock key (flagsChanged) goes nowhere.
    let m = try oo2AtTheMonitor()
    #expect(!m.usbCapsLock)
    #expect(m.usbLeds == [])
    var sent: [(UInt8, Bool)] = []
    let keyboard = UsbKeyboard { sent.append(($0, $1)) }
    keyboard.modifier(keyCode: 0x39, isDown: true)
    keyboard.modifier(keyCode: 0x39, isDown: false)
    #expect(!keyboard.down(keyCode: 0x39, modifiers: [.capsLock]))
    #expect(sent.isEmpty)
}

/// "MixedCase" typed on the Mac as the app's keyboard sends it, with the card's own Caps Lock from machine `m`, the
/// Mac's Caps Lock off and then on (Shift held for the small letters then): each letter's Shift as sent.
private func lettersTyped(on m: Machine) -> [[Bool]] {
    let text = "MixedCase"
    let keyCodes: [Character: UInt16] = ["m": 0x2E, "i": 0x22, "x": 0x07, "e": 0x0E, "d": 0x02, "c": 0x08, "a": 0x00, "s": 0x01]
    return [false, true].map { macCaps in
        var shifts: [Bool] = []
        var shift = false
        let keyboard = UsbKeyboard(cardCaps: { m.usbCapsLock }) { usage, down in
            if usage == 0xE1 || usage == 0xE5 { shift = down } else if down { shifts.append(shift) }
        }
        for ch in text {
            let capital = ch.isUppercase
            var mods: KeyModifiers = macCaps ? [.capsLock] : []
            if capital != macCaps { mods.insert(.shift) } // what the Mac needs held to make this character
            let code = keyCodes[Character(ch.lowercased())]!
            keyboard.down(keyCode: code, modifiers: mods)
            keyboard.up(keyCode: code)
        }
        return shifts
    }
}

/// What the card makes of each letter with the Shift it was sent: a capital when Shift differs from its Caps Lock.
private func cooked(_ shifts: [Bool], cardCaps: Bool) -> String {
    zip("MixedCase", shifts).map { ch, shift in shift != cardCaps ? ch.uppercased() : ch.lowercased() }.joined()
}

@Test func mixedCaseComesOutAsTypedOnKit014() throws {
    let m = try openedOO2() // firmware 1.2: no Caps Lock in the card
    #expect(!m.usbCapsLock)
    for shifts in lettersTyped(on: m) { #expect(cooked(shifts, cardCaps: m.usbCapsLock) == "MixedCase") }
}

@Test func mixedCaseComesOutAsTypedOnAnOlderOO2Kit() throws {
    let m = Machine()
    try m.open(machine: repository.appendingPathComponent("oo2/0.13/oo-2.machine")) // firmware 1.1: Caps Lock on
    #expect(m.usbCapsLock)
    for shifts in lettersTyped(on: m) { #expect(cooked(shifts, cardCaps: m.usbCapsLock) == "MixedCase") }
}

@Test func mixedCaseComesOutAsTypedOnTheOO1() throws {
    let m = Machine()
    try m.open(machine: kitMachine) // the OO-1's card: its Caps Lock on from power-up
    #expect(m.usbCapsLock)
    for shifts in lettersTyped(on: m) { #expect(cooked(shifts, cardCaps: m.usbCapsLock) == "MixedCase") }
}

@Test func traceLongsRowsCarryTheBankOfTheROMsFetches() throws {
    let m = try oo2AtTheMonitor()
    let pc = m.registers816.pc
    #expect(pc >> 16 != 0) // the monitor waits in the ROM's bank
    m.setTrace(true, depth: 64)
    m.run(cycles: 1)
    let rows = m.traceLong(max: 64)
    let first = try #require(rows.first)
    #expect(first.sync && first.cpuLong == pc)
    #expect(rows.map(\.cpu) == m.trace(max: 64).map(\.cpu)) // trace()'s rows, the bank besides
}

@Test func aBreakpointAtPutcInTheROMsBankStopsTheOO2WhenTheMonitorEchoes() throws {
    let m = try oo2AtTheMonitor()
    let bps = Breakpoints(wide: true)
    let b = try bps.add("putc", in: m).get()
    let putc = try #require(m.resolveLong("putc"))
    #expect(putc > Breakpoints.bpaddrMax) // in bank $FF: past the OO-1's 20 bits
    #expect(b.cpuLong == putc && b.physical == putc && b.cpu == nil)
    #expect(b.description == "putc $\(hex(putc, 6))")
    bps.arm(b.id, in: m)
    m.send("A") // the monitor echoes it through putc
    var halted = false
    for _ in 0..<60 where !halted {
        m.run(cycles: UInt64(m.nativeHz / 60))
        halted = m.halted
    }
    #expect(halted)
    let hit = try #require(Breakpoints.hit(m))
    #expect(hit.physical == putc && hit.stat & 1 != 0) // a fetch
    #expect(m.registers816.pc == putc)
    Breakpoints.clearHit(m)
    bps.arm(nil, in: m)
    PanelControl.run(m)
    #expect(run(m, until: "A", frames: 120).contains("A"))
}

@Test func theOO2sBreakpointsAreTwentyFourBitsAndEachMachineKeepsItsOwnList() throws {
    let m = try oo2AtTheMonitor()
    let wide = Breakpoints(wide: true)
    let high = try wide.add("123456", in: m).get() // above $FFFFF: the OO-1's card could never match it
    #expect(high.physical == 0x12_3456 && high.description == "123456")
    #expect(try wide.add("FF:0790", in: m).get().physical == 0xFF_0790)
    if case .failure(let why) = wide.add("NOSUCHLABEL", in: m) {
        #expect(why.description.contains("24-bit"))
    } else {
        Issue.record("a label that isn't there was taken")
    }
    // Saved and loaded as the app keeps them: the OO-2's list on its own, the OO-1's 20-bit ones on theirs.
    let oo1 = try bootedWithLabels()
    let narrow = Breakpoints()
    let echo = try narrow.add("ECHO", in: oo1).get()
    let saved = try JSONDecoder().decode([Breakpoint].self, from: JSONEncoder().encode(wide.list + narrow.list))
    #expect(Breakpoints(saved: saved, wide: true).list == wide.list)
    #expect(Breakpoints(saved: saved).list == [echo])
}
