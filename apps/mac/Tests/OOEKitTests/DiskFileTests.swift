// DiskFileTests.swift — an Apple II disk image file in a Disk II drive, the machine's writes going back to it in
// its own format (OOEKit's DiskFile).
//
// No Apple PROM is needed: the Disk II card's native-mode switches ($C600-$C60F) are read at the kit's monitor,
// and with Q7 on and the motor running the drive writes whatever the sequencer gives it, every cell, which without
// a sequencer is a run of zero bits. On a half track (phase 1 alone pulls the head to quarter track 2, where a
// sector image has no track) that writes a new track beside the disk's 35, and the disk still reads as plain
// sectors; on track 0 for a whole turn it wipes the track, and the disk no longer does.

import Foundation
import Testing

@testable import OOEKit

/// A monitor line typed on COM1, run until its answer ("C609: ..."), and the drive's switch it read thrown.
func examine(_ m: Machine, _ addr: String) {
    m.send(addr + "\r")
    #expect(run(m, until: addr + ": ", frames: 60).contains(addr + ": "))
}

/// The machine's time run on, in 60 Hz frames.
func runFrames(_ m: Machine, _ frames: Int) {
    for _ in 0..<frames {
        m.run(cycles: UInt64(m.nativeHz / 60))
        _ = m.takeOutputText()
    }
}

/// Drive 1's head to quarter track `quarter` (0 or 2) with the motor on, Q7 on for `frames` frames (nil: until the
/// drive has written some bits, so the disk has changed; 60 frames at most), then all off.
func writeZeros(_ m: Machine, onHalfTrack: Bool, frames: Int? = nil) {
    examine(m, "C609") // the motor on
    if onHalfTrack { examine(m, "C603") } // phase 1 on: the head to quarter track 2
    let writes = m.diskWrites(0)
    examine(m, "C60F") // Q7 on: writing
    if let frames {
        runFrames(m, frames)
    } else {
        // The card brought up to the machine's time each frame (its status read, as the app's frame loop reads it),
        // so its writes are counted.
        for _ in 0..<60 where m.diskWrites(0) == writes {
            runFrames(m, 1)
            _ = m.diskStatus
        }
        #expect(m.diskWrites(0) != writes, "the drive wrote nothing")
    }
    examine(m, "C60E") // Q7 off
    if onHalfTrack { examine(m, "C602") }
    examine(m, "C608") // the motor off (it runs on a second)
}

/// A file in a folder of its own.
func scratchFile(_ name: String, _ data: Data) throws -> URL {
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("ooe-disk-\(UUID().uuidString)")
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    let url = dir.appendingPathComponent(name)
    try data.write(to: url)
    return url
}

/// A DOS-order image whose sectors aren't all one byte: each sector's bytes its track and sector.
let sectorImage: Data = {
    var d = Data(count: 143_360)
    for i in 0..<d.count { d[i] = UInt8(truncatingIfNeeded: i / 256 * 7 + i % 251) }
    return d
}()

@Test func aSectorImageIsWrittenBackAsSectors() throws {
    let url = try scratchFile("data.dsk", sectorImage)
    defer { try? FileManager.default.removeItem(at: url.deletingLastPathComponent()) }
    let m = Machine()
    try m.open(machine: kitMachine)
    let disk = try DiskFile(url: url, drive: 0, in: m)
    #expect(disk.format == "dsk" && !disk.readOnly && !disk.changed(m))
    _ = atTheMonitor(m)
    writeZeros(m, onHalfTrack: true)
    #expect(disk.changed(m))
    // The file made other than the disk first, so what is in it after the save says it was written (its content,
    // never its date).
    try Data(repeating: 0xE5, count: sectorImage.count).write(to: url)
    #expect(try disk.save(m))
    #expect(!disk.changed(m))
    // The 35 tracks read back as they went in: the file is its sectors again.
    #expect(try Data(contentsOf: url) == sectorImage)
    #expect(!(try disk.save(m))) // nothing more to write
}

@Test func aDiskThatNoLongerReadsAsSectorsIsntWrittenOverItsSectorImage() throws {
    let url = try scratchFile("data.dsk", sectorImage)
    defer { try? FileManager.default.removeItem(at: url.deletingLastPathComponent()) }
    let m = Machine()
    try m.open(machine: kitMachine)
    let disk = try DiskFile(url: url, drive: 0, in: m)
    _ = atTheMonitor(m)
    writeZeros(m, onHalfTrack: false, frames: 30) // half a second: more than a turn of track 0
    #expect(disk.changed(m))
    #expect(throws: DiskFileError.self) { try disk.save(m) }
    #expect(disk.changed(m) && disk.notSectors != nil)
    #expect(try Data(contentsOf: url) == sectorImage) // the file as it was
    // The quiet spell doesn't try again until the disk changes once more.
    #expect(!(try disk.tick(m, now: 100, spinning: false)))
    #expect(!(try disk.tick(m, now: 200, spinning: false)))
    // Save Disk As… keeps it as WOZ; the disk then belongs to that file.
    let woz = url.deletingLastPathComponent().appendingPathComponent("data.woz")
    try m.saveDisk(0, format: "woz").write(to: woz)
    disk.adopt(url: woz, format: "woz", in: m)
    #expect(!disk.changed(m) && disk.name == "data.woz")
}

@Test func aWozIsWrittenBackAsWoz() throws {
    // A WOZ of the sector image, as Save Disk As… makes one: quarter track 2 unmapped in its TMAP.
    let m = Machine()
    try m.open(machine: kitMachine)
    let dsk = try scratchFile("data.dsk", sectorImage)
    defer { try? FileManager.default.removeItem(at: dsk.deletingLastPathComponent()) }
    try m.insertDisk(0, sectorImage, name: "data.dsk")
    let woz = dsk.deletingLastPathComponent().appendingPathComponent("data.woz")
    let original = try m.saveDisk(0, format: "woz")
    try original.write(to: woz)
    #expect(original.prefix(4) == Data("WOZ2".utf8) && original[88 + 2] == 0xFF)
    m.ejectDisk(0)

    let disk = try DiskFile(url: woz, drive: 0, in: m)
    #expect(disk.format == "woz")
    _ = atTheMonitor(m)
    writeZeros(m, onHalfTrack: true)
    #expect(try disk.save(m))
    let saved = try Data(contentsOf: woz)
    #expect(saved.prefix(4) == Data("WOZ2".utf8))
    #expect(saved[88 + 2] != 0xFF) // the half track the machine wrote, in the TMAP now
}

@Test func aQuietDiskIsSavedByTheTickOnceItsDriveStops() throws {
    let url = try scratchFile("data.dsk", sectorImage)
    defer { try? FileManager.default.removeItem(at: url.deletingLastPathComponent()) }
    let m = Machine()
    try m.open(machine: kitMachine)
    let disk = try DiskFile(url: url, drive: 0, in: m, quiet: 2, now: 0)
    #expect(!(try disk.tick(m, now: 10, spinning: false))) // unchanged: nothing to write
    _ = atTheMonitor(m)
    writeZeros(m, onHalfTrack: true)
    #expect(!(try disk.tick(m, now: 20, spinning: false))) // writes since the last look: wait
    #expect(!(try disk.tick(m, now: 25, spinning: true)))  // the drive still turning: wait
    #expect(!(try disk.tick(m, now: 26, spinning: false)))
    #expect(try disk.tick(m, now: 28.5, spinning: false))  // quiet two seconds, stopped: written
    #expect(!disk.changed(m))
}

@Test func aDiskFileThatCantBeWrittenGoesInWriteProtected() throws {
    let url = try scratchFile("data.dsk", sectorImage)
    defer {
        try? FileManager.default.setAttributes([.posixPermissions: 0o644], ofItemAtPath: url.path)
        try? FileManager.default.removeItem(at: url.deletingLastPathComponent())
    }
    try FileManager.default.setAttributes([.posixPermissions: 0o444], ofItemAtPath: url.path)
    let m = Machine()
    try m.open(machine: kitMachine)
    let disk = try DiskFile(url: url, drive: 0, in: m)
    #expect(disk.readOnly)
    #expect(m.diskInfo(0)?.writeProtected == true)
}
