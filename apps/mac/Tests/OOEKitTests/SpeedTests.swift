// SpeedTests.swift — the speeds each machine offers (C API 0.6.0's ooe_speeds(); the owner, 2026-12-07): both kits
// have no `speeds` line and offer the default, 1.02 MHz, Native and Max; a machine file's own line is its list; a
// pick the machine doesn't offer falls back to Native.

import Foundation
import Testing

@testable import OOEKit

private let fallback: [Speed] = [.clock(1_020_484), .native, .max]

@Test func bothKitsOfferTheDefaultSpeeds() throws {
    for file in [kitMachine, oo2Machine] {
        let m = Machine()
        try m.open(machine: file)
        #expect(m.speeds == fallback)
    }
    #expect(fallback.map(\.title) == ["1.02 MHz", "Native", "Max"])
    #expect(Machine().speeds.isEmpty) // none open
}

@Test func aMachineFilesSpeedsLineIsItsList() throws {
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("ooe-speeds-\(UUID().uuidString)")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: dir) }
    let file = dir.appendingPathComponent("speeds.machine")
    try ("cpu w65c02s\nclock cpu hz=2000000\nspeeds max native 1000000\nram 0000-FFFF\n"
        + "acia6551 8000-8003 name=terminal\n").write(to: file, atomically: true, encoding: .utf8)
    let m = Machine()
    try m.open(machine: file)
    #expect(m.speeds == [.max, .native, .clock(1_000_000)])
    #expect(m.nativeHz == 2_000_000)
}

@Test func aPickNotOfferedFallsBackToNative() {
    #expect(Speed.pick(.max, from: fallback) == .max)
    #expect(Speed.pick(.clock(1_020_484), from: fallback) == .clock(1_020_484))
    #expect(Speed.pick(.clock(1_789_773), from: fallback) == .native) // 1.0's 1.79 MHz
    #expect(Speed.pick(.clock(3_579_545), from: fallback) == .native) // and 3.58
    #expect(Speed.pick(.max, from: [.native]) == .native)
}
