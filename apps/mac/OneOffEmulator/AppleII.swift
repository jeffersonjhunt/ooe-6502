// AppleII.swift — Apple II mode's ROMs and the Disk II's drives, as the web page offers them (apps/web/ui/src/ui/
// apple-bar.ts, cartridge.ts, disk-bar.ts).
//
// The app carries no Apple ROM. The owner picks theirs (Apple II ▸ Load IIe ROMs…: any of the 16 KB ROM or its
// two 8 KB halves, the character ROM, and the Disk II's two 256-byte PROMs, told apart by OOEKit's Cartridges),
// or takes the catalog's stand-in. They go to ROM A's image 0 and set 0 through the C API (a power cycle, as on
// the page), and are kept in the app's support folder for next time; nothing is sent anywhere. Eject takes them
// out. Start Apple IIe is what the owner would do at the machine: START, then C806R at the Woz Monitor; Reset
// and Reboot are typed on the USB keyboard (Control-Delete, and with Open Apple), as the keys do it.
//
// The drives take .woz, .dsk, .do and .po images, from a file or the catalog (kept in the support folder's Disks/,
// as its cards are in Cards/), each with its write-protect notch, Save Disk As… and Eject. A changed disk is written
// back to its own file (OOEKit's DiskFile), as an SD card is: when it comes out, when the power goes off, when the
// app quits, and once it has been quiet with its drive stopped. A sector image is written as sectors in its own
// order; when the disk no longer reads as plain sectors (DiskFile says why) it can't go back into that file, and
// eject and quit ask, offering Save Disk As… (WOZ), after which the disk's changes go to the new file. A disk boots
// nothing by going in, as on a real IIe.
//
// For the UI tests: OOE_SUPPORT_DIR puts the support folder elsewhere, OOE_APPLE_ROMS names ROM files to load at
// the start (colon-separated), OOE_DISK1 a disk for drive 1, and OOE_DISK_AUTOSAVE the quiet seconds before a
// disk is written back (0: only on eject, power off and quit).

import AppKit
import OOEKit
import QuartzCore
import UniformTypeIdentifiers

/// A drive as the menus show it.
struct DriveState: Equatable {
    var name: String?
    var info: DiskInfo?
    /// Its motor runs: the light.
    var spinning = false
}

extension Emulator {
    /// Where the app keeps what it is given: the cartridge, and the catalog's cards.
    static var supportFolder: URL {
        if let dir = ProcessInfo.processInfo.environment["OOE_SUPPORT_DIR"], !dir.isEmpty {
            return URL(fileURLWithPath: dir, isDirectory: true)
        }
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first
            ?? FileManager.default.temporaryDirectory
        return base.appendingPathComponent("One Off Emulator", isDirectory: true)
    }

    static var cartridgeFolder: URL { supportFolder.appendingPathComponent("Apple II", isDirectory: true) }

    /// A disk image is a few hundred KB, a few MB as a WOZ: bigger is a wrong file.
    static let maxDisk = 16 * 1024 * 1024
    static let diskTypes: [UTType] = ["woz", "dsk", "do", "po"].compactMap { UTType(filenameExtension: $0) } + [.data]

    /// The machine has Apple II mode (the OO-1's north bridge), and a Disk II card. The OO-2's bridge has the mode
    /// too, and the kit a Disk II, but the app offers neither there yet (docs/plans/oo2-mac.md, deferred): its Apple
    /// II menu is disabled.
    var hasApple: Bool { machine.isOpen && !is65816 && machine.appleSwitches != nil }
    var hasDiskII: Bool { machine.isOpen && !is65816 && machine.diskStatus != nil }

    // MARK: the cartridge

    /// At the start: the cartridge kept from last time, or OOE_APPLE_ROMS's files; and OOE_DISK1's disk.
    func loadKeptCartridge() {
        let env = ProcessInfo.processInfo.environment
        if let roms = env["OOE_APPLE_ROMS"], !roms.isEmpty {
            loadRoms(roms.split(separator: ":").map { URL(fileURLWithPath: String($0)) })
        } else if let kept = Cartridges.load(from: Self.cartridgeFolder) {
            plug(kept)
        }
        if let disk = env["OOE_DISK1"], !disk.isEmpty {
            insertDisk(0, from: URL(fileURLWithPath: disk))
        }
    }

    /// Files the owner picked, as a cartridge (with the parts already in that they don't replace).
    func loadRoms(_ urls: [URL]) {
        var files: [RomFile] = []
        for url in urls {
            let size = (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
            guard size <= Cartridges.maxRomFile, let bytes = try? Data(contentsOf: url) else {
                failure = "\(url.lastPathComponent): \(size) bytes is no IIe ROM (want 16 KB, two 8 KB halves, a 4 KB character ROM, and the Disk II's two 256-byte PROMs)"
                return
            }
            files.append(RomFile(name: url.lastPathComponent, bytes: bytes))
        }
        switch Cartridges.sort(files, current: cartridge) {
        case .success(let c): plug(c)
        case .failure(let why): failure = why.description
        }
    }

    /// One part from the catalog.
    func loadRom(_ part: Cartridges.Part, _ file: RomFile) throws {
        switch Cartridges.take(part, file, current: cartridge) {
        case .success(let c): plug(c)
        case .failure(let why): throw why
        }
    }

    /// Plug a cartridge in (a power cycle), kept for next time.
    private func plug(_ c: Cartridge) {
        guard machine.isOpen else { return }
        do {
            let files = try Cartridges.keep(c, in: Self.cartridgeFolder)
            try machine.loadCartridge(rom: files.rom, chars: files.chars, boot: files.boot, sequencer: files.sequencer)
            cartridge = c
            afterCartridge()
        } catch {
            failure = "The Apple IIe ROM didn't go in: \(error)"
        }
    }

    /// Take the cartridge out (a power cycle), and forget it.
    func ejectRoms() {
        guard machine.isOpen else { return }
        do {
            try machine.loadCartridge(rom: nil, chars: nil, boot: nil, sequencer: nil)
        } catch {
            failure = "The Apple IIe ROM didn't come out: \(error)"
            return
        }
        Cartridges.forget(in: Self.cartridgeFolder)
        cartridge = nil
        afterCartridge()
    }

    private func afterCartridge() {
        videoSeen = .max
        keyboard.releaseAll()
        breakpoints.write(machine)
        machine.setRtc()
    }

    /// START, then C806R at the Woz Monitor.
    func startApple() {
        guard powered else { return }
        keyboard.releaseAll()
        machine.start()
        machine.send("C806R\r")
    }

    /// The IIe's Reset (Control-Delete) or Reboot (with Open Apple), typed on the USB keyboard.
    func appleReset(reboot: Bool) {
        guard powered else { return }
        let mods: [UInt8] = reboot ? [0xE0, 0xE3] : [0xE0]
        for k in mods { machine.usbKey(k, down: true) }
        machine.usbKey(0x4C, down: true)
        machine.usbKey(0x4C, down: false)
        for k in mods.reversed() { machine.usbKey(k, down: false) }
    }

    /// Each frame: Apple II mode and the drives, published only when they change.
    func updateApple() {
        let apple = machine.appleMode
        if apple != appleMode { appleMode = apple }
        let status = machine.diskStatus
        var next = drives
        for d in 0..<2 {
            next[d].info = machine.diskInfo(d)
            if next[d].info == nil { next[d].name = nil }
            // Bit 0 the motor, bit 2 drive 2 selected.
            next[d].spinning = next[d].info != nil && (status.map { $0 & 1 != 0 && (($0 >> 2) & 1) == Int32(d) } ?? false)
        }
        if next != drives { drives = next }
    }

    // MARK: the drives

    /// Seconds a changed disk waits, quiet with its drive stopped, before it is written back: 2, or
    /// OOE_DISK_AUTOSAVE's (0: only on eject, power off and quit).
    static let diskAutosaveQuiet = ProcessInfo.processInfo.environment["OOE_DISK_AUTOSAVE"].flatMap(Double.init) ?? 2

    func insertDisk(_ drive: Int, from url: URL, protect: Bool = false) {
        let size = (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
        guard size <= Self.maxDisk else {
            failure = "\(url.lastPathComponent): \(Catalog.fileSize(size)) is too big for a 5.25-inch disk's image"
            return
        }
        guard releaseDisk(drive, doing: "\(url.lastPathComponent) wasn't put in") else { return }
        do {
            disks[drive] = try DiskFile(url: url, drive: drive, in: machine, protect: protect, quiet: Self.diskAutosaveQuiet,
                                        now: CACurrentMediaTime())
            drives[drive].name = url.lastPathComponent
            diskAutosaveFailed[drive] = false
        } catch {
            disks[drive] = nil
            drives[drive].name = nil
            failure = "Cannot use \(url.lastPathComponent) as a disk: \(error)"
        }
        updateApple()
    }

    /// A catalog disk: kept in the support folder (Disks/), so its changes are written back there, as a card's are.
    /// @return the file, or nil if the owner said no
    func keepCatalogDisk(_ data: Data, name: String) throws -> URL? {
        let folder = Self.supportFolder.appendingPathComponent("Disks", isDirectory: true)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let url = folder.appendingPathComponent(name)
        if FileManager.default.fileExists(atPath: url.path) {
            let alert = NSAlert()
            alert.messageText = "\(name) is already here"
            alert.informativeText = "A copy from the catalog is in \(folder.path), with any changes the machine made to it. Use that copy, or replace it with a fresh one?"
            alert.addButton(withTitle: "Use My Copy")
            alert.addButton(withTitle: "Replace It")
            alert.addButton(withTitle: "Cancel")
            switch alert.runModal() {
            case .alertFirstButtonReturn: break
            case .alertSecondButtonReturn: try data.write(to: url, options: .atomic)
            default: return nil
            }
        } else {
            try data.write(to: url, options: .atomic)
        }
        return url
    }

    func ejectDisk(_ drive: Int) {
        guard releaseDisk(drive, doing: "The disk is still in") else { return }
        machine.ejectDisk(drive)
        disks[drive] = nil
        drives[drive].name = nil
        updateApple()
    }

    func setDiskProtect(_ drive: Int, _ on: Bool) {
        guard !(disks[drive]?.readOnly ?? false) else { return }
        machine.setDiskWriteProtect(drive, on)
        updateApple()
    }

    /// The disk to a file the owner names: its own format while it fits, else WOZ. The disk then belongs to that
    /// file: its changes go there. @return whether it was written
    @discardableResult
    func saveDiskAs(_ drive: Int) -> Bool {
        guard let info = machine.diskInfo(drive) else { return false }
        var format = disks[drive]?.format ?? info.format.saveFormat
        var data: Data
        do {
            data = try machine.saveDisk(drive, format: format)
        } catch {
            format = "woz" // a sector image that no longer fits one (a copy-protected write): WOZ keeps it
            do {
                data = try machine.saveDisk(drive, format: format)
            } catch {
                failure = "The disk couldn't be saved: \(error)"
                return false
            }
        }
        let panel = NSSavePanel()
        let stem = (drives[drive].name ?? "disk").replacingOccurrences(of: #"\.(woz|dsk|do|po)$"#, with: "", options: [.regularExpression, .caseInsensitive])
        panel.nameFieldStringValue = "\(stem.isEmpty ? "disk" : stem).\(format)"
        panel.allowedContentTypes = [UTType(filenameExtension: format) ?? .data]
        guard panel.runModal() == .OK, let url = panel.url else { return false }
        do {
            try data.write(to: url, options: .atomic)
        } catch {
            failure = "The disk couldn't be written to \(url.lastPathComponent): \(error.localizedDescription)"
            return false
        }
        disks[drive]?.adopt(url: url, format: format, in: machine)
        drives[drive].name = url.lastPathComponent
        diskAutosaveFailed[drive] = false
        return true
    }

    /// Write a changed disk back to its file. On a failure the alert says what (`doing` first) and why.
    /// @return why it couldn't, or nil
    func saveDisk(_ drive: Int) -> String? {
        guard let disk = disks[drive] else { return nil }
        do {
            try disk.save(machine)
            diskAutosaveFailed[drive] = false
            return nil
        } catch {
            return "\(error)"
        }
    }

    /// The disk in `drive` is about to come out (eject, another disk, another machine): written back first; if it
    /// can't be, ask (Save Disk As… or lose the changes). @return true to go ahead
    func releaseDisk(_ drive: Int, doing: String) -> Bool {
        guard let why = saveDisk(drive) else { return true }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "The disk in drive \(drive + 1) has changes that aren't saved"
        alert.informativeText = "\(why).\n\n\(doing) unless you save it elsewhere or let the changes go."
        alert.addButton(withTitle: "Cancel")
        alert.addButton(withTitle: "Save Disk As…")
        alert.addButton(withTitle: "Lose the Changes")
        switch alert.runModal() {
        case .alertSecondButtonReturn: return saveDiskAs(drive) && saveDisk(drive) == nil
        case .alertThirdButtonReturn: return true
        default: return false
        }
    }

    /// Each frame while the machine runs: a changed disk, quiet with its drive stopped, written back.
    func tickDisks(now: Double) {
        for d in 0..<2 {
            guard let disk = disks[d], !diskAutosaveFailed[d] else { continue }
            do {
                try disk.tick(machine, now: now, spinning: drives[d].spinning)
            } catch DiskFileError.notSectors {
                // Not tried again until the disk changes once more; eject and quit say so.
            } catch {
                diskAutosaveFailed[d] = true
                failure = "Couldn't write drive \(d + 1)'s changes to \(disk.name): \(error.localizedDescription)."
                    + " They are kept: eject the disk, or turn the power off, to try again."
            }
        }
    }

    /// The power going off, or the app quitting: every disk written back. @return why each that couldn't wasn't
    func saveDisks() -> [String] {
        (0..<2).compactMap { saveDisk($0) }
    }

    /// The window's subtitle's part: "Apple II" in the mode, the drives' disks.
    var appleSubtitle: [String] {
        var parts: [String] = []
        if appleMode { parts.append("Apple II") }
        for d in 0..<2 {
            if let name = drives[d].name { parts.append("D\(d + 1): \(name)" + (drives[d].spinning ? " ●" : "")) }
        }
        return parts
    }
}
