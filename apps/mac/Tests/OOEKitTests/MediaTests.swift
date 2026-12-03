// MediaTests.swift — the catalog's index read as the page reads it, its downloads checked and unzipped; Apple II
// mode's ROMs told apart by size and contents; and the joysticks' keys and controllers. No network: the
// index is a sample of the site's shape.

import Foundation
import Testing

@testable import OOEKit

let sampleIndex = """
{"version": 1, "items": [
  {"file": "oodos-1.0-card.img.gz", "size": 264916, "gzip": true, "unzipped_size": 33554432,
   "sha256": "6980622F50576A3409306339AEBCEC18B959A5303C4F566DAB1BDD02C61FECEF", "title": "OODOS 1.0 card",
   "description": "The system", "details": {"Size": "32 MB"}, "credit": "OOE", "draft": false},
  {"file": "draft.img", "size": 512, "sha256": "\(String(repeating: "ab", count: 32))", "title": "A draft", "draft": true},
  {"file": "../escape.img", "size": 512, "sha256": "\(String(repeating: "ab", count: 32))", "title": "Bad"},
  {"file": "untitled.img", "size": 512, "sha256": "\(String(repeating: "ab", count: 32))"},
  {"file": "protected.img", "size": 1024, "sha256": "\(String(repeating: "cd", count: 32))", "title": "Kept", "protect": true}
], "skipped": []}
"""

@Test func theCatalogsIndexIsReadAsThePageReadsIt() throws {
    let items = try Catalog.parseIndex(Data(sampleIndex.utf8), folder: .sd).get()
    #expect(items.map(\.file) == ["oodos-1.0-card.img.gz", "protected.img"])
    let card = items[0]
    #expect(card.sha256 == card.sha256.lowercased() && card.gzip && card.unzipped == 33_554_432)
    #expect(card.slotName == "oodos-1.0-card.img")
    #expect(card.sizeText == "259 KB → 32 MB")
    #expect(card.details.first?.0 == "Size")
    #expect(items[1].protect)
    #expect(try Catalog.parseIndex(Data(sampleIndex.utf8), folder: .sd, drafts: true).get().count == 3)
    #expect(throws: CatalogError.self) { try Catalog.parseIndex(Data(#"{"version": 2, "items": []}"#.utf8), folder: .sd).get() }
    #expect(Catalog.indexURL(.disks).absoluteString == "https://assets.oneoffendeavors.com/oo-1/catalogs/disks/index.json")
}

@Test func aRomsEntryNamesItsRow() throws {
    let index = #"{"version": 1, "items": [{"file": "a.rom", "size": 16384, "sha256": "\#(String(repeating: "0", count: 64))", "title": "A", "slot": "iie-rom"}, {"file": "b.rom", "size": 256, "sha256": "\#(String(repeating: "1", count: 64))", "title": "B"}]}"#
    let items = try Catalog.parseIndex(Data(index.utf8), folder: .roms).get()
    #expect(items.map(\.slot) == [.iieRom])
    #expect(Catalog.items(items, for: .disk2Boot).isEmpty)
}

/// "OO-1 " forty times, gzipped with a name in its header.
let sampleGzip = Data([
    0x1F, 0x8B, 0x08, 0x08, 0x00, 0x00, 0x00, 0x00, 0x02, 0xFF, 0x74, 0x2E, 0x74, 0x78, 0x74, 0x00, 0xF3, 0xF7,
    0xD7, 0x35, 0x54, 0xF0, 0x1F, 0xFA, 0x04, 0x00, 0xAE, 0xC7, 0xCD, 0xA7, 0xC8, 0x00, 0x00, 0x00,
])

@Test func aDownloadIsCheckedThenUnzipped() throws {
    let want = Data(String(repeating: "OO-1 ", count: 40).utf8)
    #expect(try Catalog.ungzip(sampleGzip) == want)
    #expect(try Catalog.ungzip(want) == want) // not gzip: as it is
    var item = try Catalog.parseIndex(Data(sampleIndex.utf8), folder: .sd).get()[0]
    item.sha256 = Catalog.sha256(sampleGzip)
    #expect(try Catalog.finish(sampleGzip, for: item) == want)
    var broken = sampleGzip
    broken[20] ^= 0xFF
    #expect(throws: CatalogError.self) { try Catalog.finish(broken, for: item) }
    #expect(throws: CatalogError.self) { try Catalog.ungzip(sampleGzip.prefix(20)) }
}

/// A 16 KB "IIe ROM": the ID byte at $FBB3 and a reset vector into ROM.
func iieRom() -> Data {
    var rom = Data(count: 16 * 1024)
    rom[0xFBB3 - 0xC000] = 0x06
    rom[0x3FFD] = 0xFA
    return rom
}

func bootProm() -> Data {
    var p = Data(count: 256)
    p[1] = 0x20; p[3] = 0x00; p[5] = 0x03; p[7] = 0x3C
    return p
}

@Test func romsAreToldApartBySizeAndContents() throws {
    let rom = iieRom()
    let c = try Cartridges.sort([
        RomFile(name: "cd.bin", bytes: rom.prefix(8192)), RomFile(name: "ef.bin", bytes: rom.suffix(8192)),
        RomFile(name: "chars.bin", bytes: Data(count: 4096)),
        RomFile(name: "p6.bin", bytes: Data(count: 256)), RomFile(name: "boot.bin", bytes: bootProm()),
    ]).get()
    #expect(c.rom == rom && c.chars?.count == 4096 && c.diskBoot == bootProm() && c.diskSequencer == Data(count: 256))
    #expect(c.bootNeeds == "")
    // PROMs alone join the cartridge in; without one they are refused.
    let bare = try Cartridges.sort([RomFile(name: "iie.rom", bytes: rom)]).get()
    #expect(bare.bootNeeds == "the Disk II PROMs")
    let joined = try Cartridges.sort([RomFile(name: "boot.bin", bytes: bootProm())], current: bare).get()
    #expect(joined.diskBoot == bootProm() && joined.rom == rom)
    #expect(throws: CatalogError.self) { try Cartridges.sort([RomFile(name: "boot.bin", bytes: bootProm())]).get() }
    var notIIe = rom
    notIIe[0xFBB3 - 0xC000] = 0xEA
    #expect(throws: CatalogError.self) { try Cartridges.sort([RomFile(name: "ii.rom", bytes: notIIe)]).get() }
    #expect(throws: CatalogError.self) { try Cartridges.take(.diskSequencer, RomFile(name: "b", bytes: bootProm()), current: bare).get() }
}

@Test func aCartridgeIsKeptAndComesBack() throws {
    let dir = FileManager.default.temporaryDirectory.appendingPathComponent("oo1-cart-\(UUID().uuidString)")
    defer { try? FileManager.default.removeItem(at: dir) }
    let c = Cartridge(rom: iieRom(), diskBoot: bootProm())
    let urls = try Cartridges.keep(c, in: dir)
    #expect(urls.chars == nil && urls.boot != nil)
    #expect(Cartridges.load(from: dir) == c)
    Cartridges.forget(in: dir)
    #expect(Cartridges.load(from: dir) == nil)
}

@Test func theJoysticksKeysAreTheirsOnlyWhileOn() {
    var sent: [(Int, StickBits)] = []
    let sticks = Joysticks { sent.append(($0, $1)) }
    #expect(!sticks.keyDown(keyCode: 0x7E, shortcut: false)) // off: the arrow is the keyboard's
    sticks.keysOn = true
    #expect(sticks.keyDown(keyCode: 0x7E, shortcut: false)) // up arrow: joystick 1 up
    #expect(sticks.keyDown(keyCode: 0x7E, shortcut: false)) // a repeat: taken, nothing sent
    #expect(!sticks.keyDown(keyCode: 0x31, shortcut: true)) // Command-Space: a shortcut
    #expect(sticks.shift(isDown: true)) // the left Shift: joystick 2's fire
    #expect(sent.map(\.0) == [0, 1] && sent[0].1 == .up && sent[1].1 == .fire)
    sticks.setPad(0, [.left])
    #expect(sticks.pressed(0) == [.up, .left])
    #expect(sticks.keyUp(keyCode: 0x7E))
    #expect(sticks.pressed(0) == [.left])
    sticks.keysOn = false
    #expect(sticks.pressed(1) == [])
    #expect(Joysticks.padBits(x: 0.9, y: 0.7, up: false, down: false, left: false, right: false, fire: true) == [.right, .up, .fire])
    #expect(Joysticks.describe([.up, .fire]) == "up fire")
}

@Test func theMachinesJoysticksAndMouseTakeWhatTheyAreSent() throws {
    let m = try booted()
    #expect(m.hasJoysticks)
    m.setJoystick(1, [.down, .fire])
    #expect(m.joystick(1) == [.down, .fire])
    #expect(!m.usbMouseAbsolute) // the BIOS leaves it relative
    m.usbMouseTo(x: 10, y: 20)
    m.usbMouseButtons(1)
    m.usbMouseWheel(-1)
}
