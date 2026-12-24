// SdFileTests.swift — an SD card image file in the slot, the machine's writes going back to it (OOEKit's
// SdFile): the kit's BIOS monitor is given a small program on the serial line that writes sector 0 of the card.

import Foundation
import Testing

@testable import OOEKit

/// At $0800: wait for the card, WRITE one sector at LBA 0 of unit 0, 512 bytes of "O" through DATA, wait, RTS.
let writeSector0 = [
    "0800: AD 81 C3 29 C0 C9 40 D0 F7 A9 00 8D 84 C3 8D 86",
    "0810: C3 8D 87 C3 8D 88 C3 8D 89 C3 8D 8B C3 A9 01 8D",
    "0820: 8A C3 A9 30 8D 83 C3 AD 81 C3 29 09 F0 F9 A2 00",
    "0830: A9 4F 8D 8C C3 8D 8C C3 CA D0 F7 AD 81 C3 30 FB",
    "0840: 60",
    "800R",
]

/// The kit booted to its monitor's prompt, after what it says of the card (a blank one has nothing to boot).
func atTheMonitor(_ m: Machine) -> String {
    var out = run(m, until: "BACKPLANE BIOS")
    for _ in 0..<120 where !out.hasSuffix("\\\r") {
        m.run(cycles: UInt64(m.nativeHz / 60))
        out += m.takeOutputText()
    }
    #expect(out.hasSuffix("\\\r"), "\(out)")
    return out
}

/// A blank card of 64 sectors in a folder of its own.
func blankCard() throws -> URL {
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("ooe-sd-\(UUID().uuidString)")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    let url = dir.appendingPathComponent("blank.img")
    try Data(count: 64 * 512).write(to: url)
    return url
}

@Test func theMachinesWritesReachTheFileWhenSaved() throws {
    let url = try blankCard()
    defer { try? FileManager.default.removeItem(at: url.deletingLastPathComponent()) }
    let m = Machine()
    try m.open(machine: kitMachine)
    let card = try SdFile(url: url, in: m)
    #expect(!card.readOnly && !card.changed(m))
    var out = atTheMonitor(m)
    m.send(writeSector0.joined(separator: "\r") + "\r")
    out += run(m, until: "800R", frames: 240)
    for _ in 0..<60 where !card.changed(m) { m.run(cycles: UInt64(m.nativeHz / 60)) }
    #expect(card.changed(m), "\(out)")
    #expect(try Data(contentsOf: url).prefix(512).allSatisfy { $0 == 0 }) // not until it's saved
    #expect(try card.save(m))
    #expect(!card.changed(m))
    let saved = try Data(contentsOf: url)
    #expect(saved.count == 64 * 512)
    #expect(saved.prefix(512).allSatisfy { $0 == 0x4F })
    #expect(saved.dropFirst(512).allSatisfy { $0 == 0 })
}

@Test func aQuietCardIsSavedByTheTickAndABusyOneIsNot() throws {
    let url = try blankCard()
    defer { try? FileManager.default.removeItem(at: url.deletingLastPathComponent()) }
    let m = Machine()
    try m.open(machine: kitMachine)
    let card = try SdFile(url: url, in: m, quiet: 2, now: 0)
    #expect(!(try card.tick(m, now: 10))) // unchanged: nothing to write
    _ = atTheMonitor(m)
    m.send(writeSector0.joined(separator: "\r") + "\r")
    // The program run: the monitor's prompt after "800R", and its write in the card.
    var out = run(m, until: "800R", frames: 240)
    for _ in 0..<120 where !(out.components(separatedBy: "800R").last ?? "").contains("\\") || !card.changed(m) {
        m.run(cycles: UInt64(m.nativeHz / 60))
        out += m.takeOutputText()
    }
    #expect(card.changed(m), "\(out)")
    #expect(!(try card.tick(m, now: 20))) // commands since the last look: busy, wait
    #expect(!(try card.tick(m, now: 21)))
    #expect(try card.tick(m, now: 22.5)) // quiet two seconds: written
    #expect(try Data(contentsOf: url).prefix(512).allSatisfy { $0 == 0x4F })
}

@Test func aFileThatCantBeWrittenGoesInWriteProtected() throws {
    let url = try blankCard()
    defer {
        try? FileManager.default.setAttributes([.posixPermissions: 0o644], ofItemAtPath: url.path)
        try? FileManager.default.removeItem(at: url.deletingLastPathComponent())
    }
    try FileManager.default.setAttributes([.posixPermissions: 0o444], ofItemAtPath: url.path)
    let m = Machine()
    try m.open(machine: kitMachine)
    let card = try SdFile(url: url, in: m)
    #expect(card.readOnly)
    #expect(m.sdInfo?.writeProtected == true)
}
