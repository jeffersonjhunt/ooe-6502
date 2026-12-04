// Machines.swift — which machine the window runs: the OO-1 1.0 kit (the default, as ever), the OO-2 proof machine,
// or a machine file the owner opens (File ▸ OO-1 1.0 Kit, OO-2 Proof Machine, Open Machine File…).
//
// The app carries two in its bundle: the kit (the folder 1.0: backplane.machine, its BIOS and the BIOS's labels)
// and the OO-2 proof machine (machines/oo2-proof's file, with test/host/roms' oo2proof.rom and its labels, which
// replaces the image the file names beside it in the repository: the C API's `rom`). A machine file of the owner's
// is opened as it is, its images beside it, and its labels too if a .lbl of its name, or of its ROM's, is there.
//
// Opening another machine is a new Session through the C API's ooe_open(): what was in the slot and the drives
// comes out first, written back to its files (and asked about where it can't be, as eject asks), and the terminal
// starts afresh. The window's title says which machine runs. For the UI tests, OOE_MACHINE picks the one to start
// with: "oo2-proof", or a machine file's path.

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

    /// The OO-2 proof machine: its file, and the proof ROM and its labels, all three in the bundle's resources.
    static var oo2Proof: MachineChoice? {
        guard let file = Bundle.main.url(forResource: "oo2-proof", withExtension: "machine"),
              let rom = Bundle.main.url(forResource: "oo2proof", withExtension: "rom") else { return nil }
        return MachineChoice(title: "OO-2 proof", file: file, rom: rom,
                             symbols: Bundle.main.url(forResource: "oo2proof", withExtension: "lbl"))
    }

    /// A machine file of the owner's: its images beside it, its labels if a .lbl of its name is there.
    static func file(_ url: URL) -> MachineChoice {
        let lbl = url.deletingPathExtension().appendingPathExtension("lbl")
        return MachineChoice(title: url.deletingPathExtension().lastPathComponent, file: url,
                             symbols: FileManager.default.fileExists(atPath: lbl.path) ? lbl : nil)
    }

    /// The one to start with: OOE_MACHINE's, else the kit.
    static var starting: MachineChoice? {
        switch ProcessInfo.processInfo.environment["OOE_MACHINE"] ?? "" {
        case "": return oo1
        case "oo2-proof": return oo2Proof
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
