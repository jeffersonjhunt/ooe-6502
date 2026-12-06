// Machines.swift — which machine the window runs: the OO-1 1.0 kit (the default, as ever), the OO-2 0.11 kit, or a
// machine file the owner opens (File ▸ OO-1 1.0 Kit, OO-2, Open Machine File…).
//
// The app carries two kits in its bundle, each a folder of its machine file, its BIOS and the BIOS's labels
// (bios.rom.lbl): oo1/1.0 as 1.0, and oo2/0.11 as oo2-0.11. The OO-2 opens with its OODOS card (Emulator's
// OODOS card, OOEKit's OO2Card). A machine file of the owner's is opened as it is, its images beside it, and its
// labels too if a .lbl of its name, or the kits' bios.rom.lbl, is there.
//
// Opening another machine is a new Session through the C API's ooe_open(): what was in the slot and the drives
// comes out first, written back to its files (and asked about where it can't be, as eject asks), and the terminal
// starts afresh. The window's title says which machine runs. For the UI tests, OOE_MACHINE picks the one to start
// with: "oo2", or a machine file's path.

import AppKit
import OOEKit
import UniformTypeIdentifiers

/// A machine the app can open: its file, and the ROM and labels to open it with (nil: the file's own, none).
struct MachineChoice: Equatable {
    var title: String
    var file: URL
    var rom: URL?
    var symbols: URL?

    /// The OO-1 1.0 kit, in the bundle as the folder 1.0.
    static var oo1: MachineChoice? {
        guard let kit = Bundle.main.url(forResource: "backplane", withExtension: "machine", subdirectory: "1.0") else { return nil }
        let labels = kit.deletingLastPathComponent().appendingPathComponent("bios.rom.lbl")
        return MachineChoice(title: "OO-1", file: kit, symbols: FileManager.default.fileExists(atPath: labels.path) ? labels : nil)
    }

    /// The OO-2 0.11 kit, in the bundle as the folder oo2-0.11; its OODOS card goes in when it opens.
    static var oo2: MachineChoice? {
        guard let kit = Bundle.main.url(forResource: "oo-2", withExtension: "machine", subdirectory: "oo2-0.11") else { return nil }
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

    /// The one to start with: OOE_MACHINE's, else the kit.
    static var starting: MachineChoice? {
        switch ProcessInfo.processInfo.environment["OOE_MACHINE"] ?? "" {
        case "": return oo1
        case "oo2": return oo2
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
