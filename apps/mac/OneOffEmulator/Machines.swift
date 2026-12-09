// Machines.swift — which machine the window runs: the OO-2 0.12 kit (the default at launch, the owner, 2026-12-09),
// the OO-1 1.0 kit, or a machine file the owner opens (File ▸ OO-1 1.0 Kit, OO-2 0.12 Kit, Open Machine File…).
// The app starts on the OO-2 every time: which machine ran last isn't kept.
//
// The app carries two kits in its bundle, each a folder of its machine file, its BIOS and the BIOS's labels
// (bios.rom.lbl): oo1/1.0 as 1.0, and oo2/0.12 as 0.12. The OO-2 opens with its OODOS card (Emulator's
// OODOS card, OOEKit's OO2Card). A machine file of the owner's is opened as it is, its images beside it, and its
// labels too if a .lbl of its name, or the kits' bios.rom.lbl, is there.
//
// Opening another machine is a new Session through the C API's ooe_open(): what was in the slot and the drives
// comes out first, written back to its files (and asked about where it can't be, as eject asks), and the terminal
// starts afresh. The window's title says which machine runs. For the UI tests, OOE_MACHINE picks the one to start
// with: "oo1", "oo2" (as with none), or a machine file's path.

import AppKit
import OOEKit
import UniformTypeIdentifiers

/// A machine the app can open: its file, and the ROM and labels to open it with (nil: the file's own, none).
struct MachineChoice: Equatable {
    var title: String
    var file: URL
    var rom: URL?
    var symbols: URL?

    /// The kits the app carries, as the File menu names them.
    static let oo1Kit = "oo1/1.0", oo2Kit = "oo2/0.12"
    static func menuTitle(_ kit: String) -> String {
        let parts = kit.split(separator: "/")
        return "\(parts.first?.uppercased().replacingOccurrences(of: "OO", with: "OO-") ?? kit) \(parts.last ?? "") Kit"
    }

    /// The OO-1 1.0 kit, in the bundle as the folder 1.0.
    static var oo1: MachineChoice? {
        guard let kit = Bundle.main.url(forResource: "backplane", withExtension: "machine", subdirectory: "1.0") else { return nil }
        let labels = kit.deletingLastPathComponent().appendingPathComponent("bios.rom.lbl")
        return MachineChoice(title: "OO-1", file: kit, symbols: FileManager.default.fileExists(atPath: labels.path) ? labels : nil)
    }

    /// The OO-2 0.12 kit, in the bundle as the folder 0.12; its OODOS card goes in when it opens.
    static var oo2: MachineChoice? {
        let folder = String(oo2Kit.split(separator: "/").last ?? "")
        guard let kit = Bundle.main.url(forResource: "oo-2", withExtension: "machine", subdirectory: folder) else { return nil }
        var choice = file(kit)
        choice.title = "OO-2"
        return choice
    }

    /// The OO-2's: it gets the OODOS card.
    var isOO2: Bool { self == .oo2 }

    /// A machine file of the owner's: its images beside it, its labels if a .lbl of its name, or a kit's
    /// bios.rom.lbl, is there.
    static func file(_ url: URL) -> MachineChoice {
        let folder = url.deletingLastPathComponent()
        let labels = [url.deletingPathExtension().appendingPathExtension("lbl"), folder.appendingPathComponent("bios.rom.lbl")]
        return MachineChoice(title: url.deletingPathExtension().lastPathComponent, file: url,
                             symbols: labels.first { FileManager.default.fileExists(atPath: $0.path) })
    }

    /// The one to start with: OOE_MACHINE's, else the OO-2.
    static var starting: MachineChoice? {
        switch ProcessInfo.processInfo.environment["OOE_MACHINE"] ?? "" {
        case "", "oo2": return oo2
        case "oo1": return oo1
        case let path: return file(URL(fileURLWithPath: path))
        }
    }
}

extension Emulator {
    static let machineTypes: [UTType] = [UTType(filenameExtension: "machine") ?? .data, .data]

    /// The File menu's choice: what is in the slot and the drives out first (written back, or asked about).
    func switchMachine(to choice: MachineChoice?) {
        guard let choice else {
            failure = "That machine isn't in the app."
            return
        }
        guard choice != self.choice || !machine.isOpen else { return }
        guard saveSd(doing: "\(choice.title) wasn't opened:") else { return }
        for d in 0..<2 where disks[d] != nil {
            guard releaseDisk(d, doing: "\(choice.title) isn't opened") else { return }
        }
        open(choice)
    }

    /// Open Machine File…'s file.
    func openMachineFile(_ url: URL) {
        switchMachine(to: .file(url))
    }
}
