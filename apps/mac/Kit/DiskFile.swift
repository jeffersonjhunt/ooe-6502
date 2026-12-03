// DiskFile.swift — OOEKit: an Apple II disk image file in a Disk II drive, its changes written back to it, as an SD
// card's are (SdFile.swift).
//
// The core holds the disk as each track's bits (disk_image.h), whatever the file was, and counts the machine's
// writes (ooe_disk_writes). ooe_save_disk turns it back into a file: "woz" always works; "dsk" and "po" read every
// track back as 16 plain sectors, in DOS or ProDOS order, and refuse a disk where they can't (copy protection, a
// program's own format, a track written over with no sectors in it). So the file is written in its own format:
//
// - a .woz as WOZ (the core writes WOZ 2, so a WOZ 1 file becomes WOZ 2 at its first save);
// - a sector image (.dsk, .do, .po) as sectors, in the order the core read it in, which is the file's own (the
//   core decides it from the contents, so a ProDOS-order .dsk stays ProDOS-order);
// - and when a sector image's disk no longer reads as plain sectors, it isn't written at all: the core has no
//   other way to keep it as sectors, and a sector file can't hold it. save() throws `.notSectors` with the core's
//   reason, the disk stays changed, and the app offers Save Disk As… (WOZ), after which the disk belongs to that
//   file (adopt(url:format:)) and its changes go there.
//
// The moments are the SD card's: when the disk comes out (eject, or another goes in), when the power goes off,
// when the app quits, and while the machine runs, once the disk has had no write for `quiet` seconds and its drive
// has stopped (a write mid-way through a track is never saved half done). A file this Mac won't let us write goes
// in write-protected, as the disk's notch. The whole image is written each time, atomically.

import Foundation

public enum DiskFileError: Error, Equatable, CustomStringConvertible {
    /// The file can't be written (read-only, or in a read-only folder).
    case readOnly(String)
    /// The disk no longer reads as plain 16-sector tracks, so it can't go back into its sector image: the name,
    /// the file's format, and the core's reason.
    case notSectors(String, String, String)

    public var description: String {
        switch self {
        case .readOnly(let name): return "\(name) can't be written: the file or its folder is read-only"
        case .notSectors(let name, let format, let why):
            return "\(name) no longer reads as plain sectors (\(why)), so it can't be written back as a .\(format): "
                + "Save Disk As… keeps it as a .woz"
        }
    }
}

public final class DiskFile {
    /// The file the disk's changes go to.
    public private(set) var url: URL
    /// The drive it is in (0 or 1).
    public let drive: Int
    /// The file can't be written: it went in write-protected.
    public private(set) var readOnly: Bool
    /// What the file is written as: "woz", "dsk" (DOS order) or "po" (ProDOS order).
    public private(set) var format: String
    /// Seconds without a write, the drive stopped, before a change is written back (0: only when asked).
    public let quiet: Double

    /// The machine's writes to the disk when the file last had them.
    private var savedWrites: UInt64
    private var lastWrites: UInt64
    private var lastActivity: Double
    /// The writes count at a save that couldn't be made in the file's format: not tried again until it moves.
    private var failedAt: UInt64?

    public var name: String { url.lastPathComponent }

    /// Read `url` and put it in `drive` (the disk already there goes; save it first). `protect` sets the notch.
    public init(url: URL, drive: Int, in machine: Machine, protect: Bool = false, quiet: Double = 2, now: Double = 0) throws {
        let data = try Data(contentsOf: url)
        self.url = url
        self.drive = drive & 1
        self.quiet = quiet
        readOnly = !Self.writable(url)
        try machine.insertDisk(self.drive, data, name: url.lastPathComponent)
        if readOnly || protect { machine.setDiskWriteProtect(self.drive, true) }
        format = machine.diskInfo(self.drive)?.format.saveFormat ?? "woz"
        savedWrites = machine.diskWrites(self.drive)
        lastWrites = savedWrites
        lastActivity = now
    }

    private static func writable(_ url: URL) -> Bool {
        FileManager.default.isWritableFile(atPath: url.path)
            && FileManager.default.isWritableFile(atPath: url.deletingLastPathComponent().path)
    }

    /// The machine wrote to the disk since its file last had it.
    public func changed(_ machine: Machine) -> Bool { machine.diskWrites(drive) != savedWrites }

    /// The disk can't go back into its file's format as it is now (the last try said why); nil if it can.
    public private(set) var notSectors: String?

    /// Write the disk back to its file in the file's format if it changed. @return whether it wrote
    @discardableResult
    public func save(_ machine: Machine) throws -> Bool {
        guard changed(machine) else { return false }
        if readOnly { throw DiskFileError.readOnly(name) }
        let writes = machine.diskWrites(drive)
        let data: Data
        do {
            data = try machine.saveDisk(drive, format: format)
        } catch {
            failedAt = writes
            notSectors = "\(error)"
            throw DiskFileError.notSectors(name, format, "\(error)")
        }
        failedAt = nil
        notSectors = nil
        try data.write(to: url, options: .atomic)
        savedWrites = writes
        return true
    }

    /// The disk now belongs to `url`, in `format`, which has just been written with it as it is (Save Disk As…).
    public func adopt(url: URL, format: String, in machine: Machine) {
        self.url = url
        self.format = format
        readOnly = !Self.writable(url)
        savedWrites = machine.diskWrites(drive)
        lastWrites = savedWrites
        failedAt = nil
        notSectors = nil
    }

    /// Called each frame while the machine runs: saves a changed disk once it has been quiet `quiet` seconds with
    /// its drive stopped. @return whether it wrote
    @discardableResult
    public func tick(_ machine: Machine, now: Double, spinning: Bool) throws -> Bool {
        let writes = machine.diskWrites(drive)
        if writes != lastWrites || spinning {
            lastWrites = writes
            lastActivity = now
            return false
        }
        guard quiet > 0, now - lastActivity >= quiet, changed(machine), !readOnly, failedAt != writes else { return false }
        lastActivity = now
        return try save(machine)
    }
}
