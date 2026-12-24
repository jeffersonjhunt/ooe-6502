// BridgeTests.swift — the bridge, Swift to the core through the C API, as the app drives it: the OO-1 1.0
// kit's machine boots to the BIOS's greeting, a key typed on the USB keyboard reaches the monitor, and the
// sound card's samples come at the rate asked. (test_capi holds the C side of the same on Linux.)

import Foundation
import Testing

@testable import OOEKit

/// The kit's machine file, in the repository (the app carries a copy in its bundle).
let kitMachine = URL(fileURLWithPath: #filePath)
    .deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()
    .deletingLastPathComponent().deletingLastPathComponent()
    .appendingPathComponent("oo1/1.0/backplane.machine")

let greeting = "\rBACKPLANE BIOS 0.26\r\\\r"

/// The kit opened and run in 60 Hz frames at its own clock until the serial text holds `want`.
func run(_ m: Machine, until want: String, frames: Int = 120) -> String {
    var out = ""
    for _ in 0..<frames {
        m.run(cycles: UInt64(m.nativeHz / 60))
        out += m.takeOutputText()
        if out.contains(want) { break }
    }
    return out
}

func booted() throws -> Machine {
    let m = Machine()
    try m.open(machine: kitMachine)
    #expect(run(m, until: greeting).contains(greeting))
    return m
}

@Test func theVersionIsReported() {
    #expect(Machine.libraryVersion == Machine.headerVersion)
}

@Test func theKitBootsToTheBiosGreeting() throws {
    let m = Machine()
    try m.open(machine: kitMachine)
    #expect(m.isOpen && m.hasVideo && m.hasUsb && m.hasSd)
    #expect(run(m, until: greeting, frames: 30).contains(greeting))
}

@Test func aKeyTypedOnTheUsbKeyboardTakesEffect() throws {
    let m = try booted()
    let keyboard = UsbKeyboard { m.usbKey($0, down: $1) }
    // C680.C684 Return, by the Mac's key codes: the monitor dumps the north bridge's first registers.
    let keys: [UInt16] = [0x08, 0x16, 0x1C, 0x1D, 0x2F, 0x08, 0x16, 0x1C, 0x15, 0x24]
    for key in keys {
        #expect(keyboard.down(keyCode: key, modifiers: []))
        #expect(keyboard.up(keyCode: key))
    }
    #expect(m.usbQueued > 0)
    #expect(run(m, until: "C680: 00 01 02 7F 7F").contains("C680: 00 01 02 7F 7F"))
}

@Test func commandShortcutsStayTheApps() {
    var sent: [(UInt8, Bool)] = []
    let keyboard = UsbKeyboard { sent.append(($0, $1)) }
    #expect(!keyboard.down(keyCode: 0x0C, modifiers: .command)) // Command-Q
    #expect(sent.isEmpty)
    #expect(keyboard.down(keyCode: 0x00, modifiers: .shift))    // Shift-A: Shift first, then A
    #expect(sent.map(\.0) == [0xE1, 0x04])
}

@Test func theSoundCardsSamplesComeAtTheRateAsked() throws {
    let m = try booted()
    #expect(m.takeAudio().isEmpty) // not asked for: none
    m.setAudioRate(48_000)
    for _ in 0..<15 { m.run(cycles: UInt64(m.nativeHz / 60)) } // a quarter second
    let samples = m.takeAudio()
    #expect((2 * 11_900...2 * 12_100).contains(samples.count))
    let queue = SampleQueue(rate: 48_000)
    queue.push(samples)
    #expect(queue.queued == samples.count / 2)
}

@Test func theVideoCardsFrameIsThere() throws {
    let m = try booted()
    // Until a frame the card finished since the greeting is lit (a second of the machine's time at most).
    let from = m.videoFrames
    var lit: Bool? = false
    for _ in 0..<60 where lit != true {
        m.run(cycles: UInt64(m.nativeHz / 60))
        guard m.videoFrames > from else { continue }
        lit = m.withVideoFrame { px in stride(from: 0, to: px.count, by: 4).contains { px[$0] | px[$0 + 1] | px[$0 + 2] != 0 } }
    }
    #expect(lit == true)
}
