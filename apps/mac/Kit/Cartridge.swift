// Cartridge.swift — OOEKit: Apple II mode's ROMs, told apart as the web page tells them (apps/web/ui/src/ui/
// cartridge.ts). The app carries no Apple ROM: they are the owner's, from files they pick (or the catalog's
// stand-in), kept by the app for next time and never sent anywhere.
//
// Files are told apart by size and contents, not names (dumps come named every way): 16 KB is the whole
// $C000-$FFFF; two 8 KB halves are CD and EF, EF being the one with the IIe's ID byte ($FBB3 = $06) and a reset
// vector into ROM; 4 KB (or a third 8 KB) is the character ROM. The Disk II card's two PROMs are 256 bytes each:
// the boot ROM has a disk controller's signature ($20 $00 $03 $3C at bytes 1, 3, 5 and 7), the other is the
// sequencer. Picked without a IIe ROM, they join the cartridge already in.

import Foundation

public struct RomFile: Sendable {
    public var name: String
    public var bytes: Data
    public init(name: String, bytes: Data) {
        self.name = name
        self.bytes = bytes
    }
}

public struct Cartridge: Equatable, Sendable {
    /// 16 KB, as it sits at $C000-$FFFF.
    public var rom: Data
    /// The character ROM, 4 or 8 KB; nil: the BIOS makes one from the VGA font.
    public var chars: Data?
    /// The Disk II's boot ROM (341-0027) and sequencer (341-0028), 256 bytes each.
    public var diskBoot: Data?
    public var diskSequencer: Data?

    public init(rom: Data, chars: Data? = nil, diskBoot: Data? = nil, diskSequencer: Data? = nil) {
        self.rom = rom
        self.chars = chars
        self.diskBoot = diskBoot
        self.diskSequencer = diskSequencer
    }

    /// What booting from the drive still needs, or "".
    public var bootNeeds: String {
        switch (diskBoot, diskSequencer) {
        case (nil, nil): return "the Disk II PROMs"
        case (nil, _): return "the Disk II boot ROM (341-0027)"
        case (_, nil): return "the Disk II sequencer (341-0028)"
        default: return ""
        }
    }
}

public enum Cartridges {
    static let k = 1024
    static let id = 0xFBB3 - 0xC000

    static func isEf(_ b: Data) -> Bool { b[b.startIndex + 0x1BB3] == 0x06 && b[b.startIndex + 0x1FFD] >= 0xC0 }

    static func isBootRom(_ b: Data) -> Bool {
        let s = b.startIndex
        return b[s + 1] == 0x20 && b[s + 3] == 0x00 && b[s + 5] == 0x03 && b[s + 7] == 0x3C
    }

    /// The largest file that can be one of the cartridge's ROMs.
    public static let maxRomFile = 16 * 1024

    static func noRom(_ name: String, _ n: Int) -> String {
        "\(name): \(n) bytes is no IIe ROM (want 16 KB, two 8 KB halves, a 4 KB character ROM, and the Disk II's two 256-byte PROMs)"
    }

    /// The files someone picked, as a cartridge; or why not. `current`: the one in now, which PROMs alone join.
    public static func sort(_ files: [RomFile], current: Cartridge? = nil) -> Result<Cartridge, CatalogError> {
        var rom: Data?, chars: Data?, boot: Data?, sequencer: Data?
        var halves: [RomFile] = []
        for f in files {
            let n = f.bytes.count
            switch n {
            case 256:
                if isBootRom(f.bytes) {
                    if boot != nil { return .failure(.init("\(f.name): two Disk II boot ROMs; pick one")) }
                    boot = f.bytes
                } else {
                    if sequencer != nil { return .failure(.init("\(f.name): two 256-byte PROMs that are not boot ROMs; pick one sequencer")) }
                    sequencer = f.bytes
                }
            case 16 * k:
                if rom != nil { return .failure(.init("\(f.name): two 16 KB ROMs; pick one")) }
                rom = f.bytes
            case 4 * k:
                if chars != nil { return .failure(.init("\(f.name): two character ROMs; pick one")) }
                chars = f.bytes
            case 8 * k:
                halves.append(f)
            default:
                return .failure(.init(noRom(f.name, n)))
            }
        }
        if rom == nil, let ef = halves.firstIndex(where: { isEf($0.bytes) }) {
            guard let cd = halves.indices.first(where: { $0 != ef }) else {
                return .failure(.init("\(halves[ef].name): the $E000-$FFFF half; pick the $C000-$DFFF half with it"))
            }
            rom = halves[cd].bytes + halves[ef].bytes
            halves = halves.enumerated().filter { $0.offset != cd && $0.offset != ef }.map(\.element)
        }
        for f in halves {
            if chars != nil { return .failure(.init("\(f.name): one 8 KB file too many")) }
            chars = f.bytes // an 8 KB character ROM (the US/German 341-0161)
        }
        if rom == nil, chars == nil, var c = current, boot != nil || sequencer != nil {
            c.diskBoot = boot ?? c.diskBoot
            c.diskSequencer = sequencer ?? c.diskSequencer
            return .success(c)
        }
        guard let rom else { return .failure(.init("No IIe ROM among these: want 16 KB ($C000-$FFFF) or the CD and EF halves")) }
        let idByte = rom[rom.startIndex + id]
        guard idByte == 0x06 else { return .failure(.init("Not an Apple IIe ROM: $FBB3 is $\(hex(idByte, 2)), a IIe's is $06")) }
        // Parts the pick didn't bring stay as they were.
        return .success(Cartridge(rom: rom, chars: chars ?? current?.chars, diskBoot: boot ?? current?.diskBoot,
                                  diskSequencer: sequencer ?? current?.diskSequencer))
    }

    public enum Part: Sendable { case rom, chars, diskBoot, diskSequencer }

    /// The cartridge with one file in as `part` (the catalog's rows); or why not.
    public static func take(_ part: Part, _ f: RomFile, current: Cartridge?) -> Result<Cartridge, CatalogError> {
        if part == .rom { return sort([f], current: current) }
        guard var c = current else { return .failure(.init("Load the Apple IIe ROM first: the other parts go in with it")) }
        let n = f.bytes.count
        switch part {
        case .chars:
            guard n == 4 * k || n == 8 * k else { return .failure(.init("\(f.name): \(n) bytes is no character ROM (want 4 or 8 KB)")) }
            c.chars = f.bytes
        case .diskBoot, .diskSequencer:
            guard n == 256 else { return .failure(.init("\(f.name): \(n) bytes is no Disk II PROM (want 256)")) }
            if part == .diskBoot {
                guard isBootRom(f.bytes) else { return .failure(.init("\(f.name): not a Disk II boot ROM (no disk controller's signature): the sequencer?")) }
                c.diskBoot = f.bytes
            } else {
                guard !isBootRom(f.bytes) else { return .failure(.init("\(f.name): that's the Disk II boot ROM (341-0027), not the sequencer")) }
                c.diskSequencer = f.bytes
            }
        case .rom:
            break
        }
        return .success(c)
    }

    /// The cartridge kept in `folder` as four files (rom, chars, boot, sequencer), or nil.
    public static func load(from folder: URL) -> Cartridge? {
        let read = { (n: String) in try? Data(contentsOf: folder.appendingPathComponent(n)) }
        guard let rom = read("iie.rom"), rom.count == 16 * k else { return nil }
        return Cartridge(rom: rom, chars: read("iie-chars.rom"), diskBoot: read("disk2-boot.rom"), diskSequencer: read("disk2-seq.rom"))
    }

    /// Kept in `folder` for next time: its files' URLs, as the C API takes them (nil for a part it lacks).
    @discardableResult
    public static func keep(_ c: Cartridge, in folder: URL) throws -> (rom: URL, chars: URL?, boot: URL?, sequencer: URL?) {
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        func put(_ d: Data?, _ n: String) throws -> URL? {
            let url = folder.appendingPathComponent(n)
            guard let d else {
                try? FileManager.default.removeItem(at: url)
                return nil
            }
            try d.write(to: url, options: .atomic)
            return url
        }
        let rom = try put(c.rom, "iie.rom")!
        return (rom, try put(c.chars, "iie-chars.rom"), try put(c.diskBoot, "disk2-boot.rom"), try put(c.diskSequencer, "disk2-seq.rom"))
    }

    public static func forget(in folder: URL) {
        for n in ["iie.rom", "iie-chars.rom", "disk2-boot.rom", "disk2-seq.rom"] {
            try? FileManager.default.removeItem(at: folder.appendingPathComponent(n))
        }
    }
}
