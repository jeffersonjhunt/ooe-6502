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
// The drives take .woz, .dsk, .do and .po images, from a file or the catalog; each has its write-protect notch,
// Save Disk As… (in the format it came in, or WOZ when it no longer fits one) and Eject, which asks before a
// changed disk is lost, as does quitting. A disk boots nothing by going in, as on a real IIe.
//
// For the UI tests: OO1_SUPPORT_DIR puts the support folder elsewhere, OO1_APPLE_ROMS names ROM files to load at
// the start (colon-separated), and OO1_DISK1 a disk for drive 1.

import AppKit
import OOEKit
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
        if let dir = ProcessInfo.processInfo.environment["OO1_SUPPORT_DIR"], !dir.isEmpty {
            return URL(fileURLWithPath: dir, isDirectory: true)
        }
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first
            ?? FileManager.default.temporaryDirectory
        return base.appendingPathComponent("OO-1", isDirectory: true)
    }

    static var cartridgeFolder: URL { supportFolder.appendingPathComponent("Apple II", isDirectory: true) }

    /// A disk image is a few hundred KB, a few MB as a WOZ: bigger is a wrong file.
    static let maxDisk = 16 * 1024 * 1024
    static let diskTypes: [UTType] = ["woz", "dsk", "do", "po"].compactMap { UTType(filenameExtension: $0) } + [.data]

    // MARK: the cartridge

    /// At the start: the cartridge kept from last time, or OO1_APPLE_ROMS's files; and OO1_DISK1's disk.
    func loadKeptCartridge() {
        let env = ProcessInfo.processInfo.environment
        if let roms = env["OO1_APPLE_ROMS"], !roms.isEmpty {
            loadRoms(roms.split(separator: ":").map { URL(fileURLWithPath: String($0)) })
        } else if let kept = Cartridges.load(from: Self.cartridgeFolder) {
            plug(kept)
        }
        if let disk = env["OO1_DISK1"], !disk.isEmpty {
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

    func insertDisk(_ drive: Int, from url: URL) {
        let size = (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
        guard size <= Self.maxDisk else {
            failure = "\(url.lastPathComponent): \(Catalog.fileSize(size)) is too big for a 5.25-inch disk's image"
            return
        }
        do {
            try insertDisk(drive, try Data(contentsOf: url), name: url.lastPathComponent, protect: false)
        } catch {
            failure = "Cannot use \(url.lastPathComponent) as a disk: \(error)"
        }
    }

    /// A disk's bytes into a drive, the old one going first (asked about if changed).
    func insertDisk(_ drive: Int, _ bytes: Data, name: String, protect: Bool) throws {
        guard confirmDiskLoss(drive) else { return }
        try machine.insertDisk(drive, bytes, name: name)
        if protect { machine.setDiskWriteProtect(drive, true) }
        drives[drive].name = name
        updateApple()
    }

    func ejectDisk(_ drive: Int) {
        guard confirmDiskLoss(drive) else { return }
        machine.ejectDisk(drive)
        drives[drive].name = nil
        updateApple()
    }

    func setDiskProtect(_ drive: Int, _ on: Bool) {
        machine.setDiskWriteProtect(drive, on)
        updateApple()
    }

    /// The disk to a file the owner names: its own format while it fits, else WOZ.
    func saveDiskAs(_ drive: Int) {
        guard let info = machine.diskInfo(drive) else { return }
        var format = info.format.saveFormat
        var data: Data
        do {
            data = try machine.saveDisk(drive, format: format)
        } catch {
            format = "woz" // a sector image that no longer fits one (a copy-protected write): WOZ keeps it
            do {
                data = try machine.saveDisk(drive, format: format)
            } catch {
                failure = "The disk couldn't be saved: \(error)"
                return
            }
        }
        let panel = NSSavePanel()
        let stem = (drives[drive].name ?? "disk").replacingOccurrences(of: #"\.(woz|dsk|do|po)$"#, with: "", options: [.regularExpression, .caseInsensitive])
        panel.nameFieldStringValue = "\(stem.isEmpty ? "disk" : stem).\(format)"
        panel.allowedContentTypes = [UTType(filenameExtension: format) ?? .data]
        guard panel.runModal() == .OK, let url = panel.url else { return }
        do {
            try data.write(to: url, options: .atomic)
        } catch {
            failure = "The disk couldn't be written to \(url.lastPathComponent): \(error.localizedDescription)"
        }
    }

    /// A changed disk in `drive` is lost by what comes next: ask. @return true to go ahead
    private func confirmDiskLoss(_ drive: Int) -> Bool {
        guard let info = machine.diskInfo(drive), info.changed else { return true }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "The disk in drive \(drive + 1) was changed"
        alert.informativeText = "\(drives[drive].name ?? "It") has changes that aren't saved anywhere. Save it first with Save Disk As…, or let them go."
        alert.addButton(withTitle: "Cancel")
        alert.addButton(withTitle: "Lose the Changes")
        return alert.runModal() == .alertSecondButtonReturn
    }

    /// Changed disks the app would lose by quitting: their names.
    var unsavedDisks: [String] {
        (0..<2).compactMap { d in machine.diskInfo(d)?.changed == true ? (drives[d].name ?? "drive \(d + 1)") : nil }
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
