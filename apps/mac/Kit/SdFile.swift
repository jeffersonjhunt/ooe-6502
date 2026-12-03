// SdFile.swift — OOEKit: an SD card image file in the machine's slot, its changes written back to it.
//
// The core holds the card in memory (ooe_insert_sd) and marks it changed when the machine writes to it
// (ooe_sd_info's bit 0); ooe_sd_save hands back a copy and counts it as saved. The web page can only offer that
// copy as a download (Save) and asks before a changed card is lost. The Mac app has the file, so it writes the
// copy back over it:
//
// - when the card comes out (eject), when the power goes off, and when the app quits: the moments the page asks
//   about, so nothing is lost where the page would have asked;
// - and while the machine runs, once the card has been changed and then left alone for `quiet` seconds (no
//   command started), so a crash or a forced quit loses at most the last burst of writes, and a burst (OODOS
//   writing a file) isn't written out half-way through and again each time.
//
// A file this Mac won't let us write (read-only, or in a read-only folder) goes in write-protected, as the card's
// switch, so the machine can't change what can't be kept; the switch can still be set on any card. A failed
// write throws, the card stays changed, and the next save tries again. The whole image is written each time,
// atomically (a new file renamed over the old), so a crash mid-write leaves the old image, not half of each.
//
// `.sparse` images (the test suites' sector dumps, test/host/sd) aren't cards: the core loads raw images only,
// as the page does.

import Foundation

public final class SdFile {
    public let url: URL
    /// The file can't be written: it went in write-protected.
    public let readOnly: Bool
    /// Seconds without a command after a change before it is written back.
    public let quiet: Double

    private var lastCommands: UInt64 = 0
    /// A save that failed: ooe_sd_save counted the card saved, but the file hasn't got it.
    private var unsaved = false
    private var lastActivity: Double = 0

    public var name: String { url.lastPathComponent }

    /// Read `url` and put it in `machine`'s slot (the card already there goes; save it first).
    public init(url: URL, in machine: Machine, quiet: Double = 2, now: Double = 0) throws {
        let data = try Data(contentsOf: url)
        self.url = url
        self.quiet = quiet
        readOnly = !FileManager.default.isWritableFile(atPath: url.path)
            || !FileManager.default.isWritableFile(atPath: url.deletingLastPathComponent().path)
        try machine.insertSd(data, name: url.lastPathComponent)
        if readOnly { machine.setSdWriteProtect(true) }
        lastCommands = machine.sdCommands
        lastActivity = now
    }

    /// The machine has written to the card since it went in or was last saved.
    public func changed(_ machine: Machine) -> Bool { unsaved || (machine.sdInfo?.changed ?? false) }

    /// Write the card back to the file if it changed. @return whether it wrote
    @discardableResult
    public func save(_ machine: Machine) throws -> Bool {
        guard changed(machine) else { return false }
        if readOnly { throw MachineError.failed("\(name) can't be written: the file or its folder is read-only") }
        guard let data = machine.sdSave() else { return false }
        do {
            try data.write(to: url, options: .atomic)
        } catch {
            unsaved = true
            throw error
        }
        unsaved = false
        return true
    }

    /// Called each frame while the machine runs: saves a changed card once it has been quiet `quiet` seconds.
    /// @return whether it wrote
    @discardableResult
    public func tick(_ machine: Machine, now: Double) throws -> Bool {
        let commands = machine.sdCommands
        if commands != lastCommands {
            lastCommands = commands
            lastActivity = now
            return false
        }
        guard now - lastActivity >= quiet, changed(machine), !readOnly else { return false }
        lastActivity = now // a failure tries again a quiet spell later, not every frame
        return try save(machine)
    }
}
