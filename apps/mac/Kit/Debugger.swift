// Debugger.swift — OOEKit: the debugger's model, as the web page's (apps/web/ui/src/debugger/): breakpoints on the
// Console card's comparator, the panel's Run, Halt and Step, and the disassembly the C API gives.
//
// Breakpoints are the hardware's (breakpoints.ts): one comparator on the Console card (BPADDR, BPCTRL), so the
// list may hold many but at most one is armed, and arming is writing the card's registers, as the ESP32 would on
// the board. A breakpoint is a physical address: five hex digits are taken as one ("FC951"); anything else is a
// CPU address or a label ("ECHO", "C951"), turned into a physical address through the windows as they are when
// it is added. BPADDR is 20 bits and matches only with A20-A23 0, so an address above $FFFFF is refused, and so
// is bank 8 while the north bridge sends it to the video aperture (MAP's AP8), where no cycle reaches the bus.
// The card forgets at power off: the app writes the armed one again at power on.
//
// On the OO-2 (`wide`: a 65816 and the Console card's revision 2) BPADDR is 24 bits and so are the CPU's addresses:
// a breakpoint is a label or a 24-bit CPU address ("putc", "FF0790", "FF:790"), and BPADDR is that address, since the
// OO-2's bridge puts the CPU's A0-A23 on the backplane as they are, for RAM, the aperture, the I/O blocks and the ROM
// alike (Oo2Bridge::route_long(), Decoder::lines_long(): only Apple II mode, which the app doesn't run on the OO-2,
// maps them). Nothing is refused for its address: there is no bank 8 rule and nothing past BPADDR's reach.
//
// Run, Halt and Step are the panel's (panel-state.ts): Run is the HALT switch to ENABLE and then CONT; Halt is
// the switch down; Step is the switch down (if it wasn't) with S INST, then CONT. The machine takes CONT in its
// next run, so a step shows at the next frame.

import Foundation

/// The Console card's registers on its SPI header (hw/design.md, "Console registers"; the page's CARD).
public enum ConsoleCard {
    public static let bpaddr: UInt8 = 0x08
    public static let bpctrl: UInt8 = 0x0B
    public static let status: UInt8 = 0x0C
    public static let laddr: UInt8 = 0x10
    public static let ldata: UInt8 = 0x13
    public static let lstat: UInt8 = 0x14
    /// STATUS: a breakpoint fired (cleared by writing a 1 to it).
    public static let statusHit: UInt8 = 0x02
}

/// BPCTRL's bits.
public enum BpCtrl {
    public static let enable: UInt8 = 0x01, fetch: UInt8 = 0x02, read: UInt8 = 0x04, write: UInt8 = 0x08, nmi: UInt8 = 0x10
}

public struct Breakpoint: Codable, Equatable, Identifiable, Sendable {
    public var id: Int
    /// What was typed.
    public var text: String
    /// The CPU address it resolved to; nil if typed as physical, and on the OO-2 (`cpuLong`).
    public var cpu: UInt16?
    /// The OO-2's: the 24-bit CPU address it resolved to, which is also its `physical`.
    public var cpuLong: UInt32?
    public var physical: UInt32
    public var fetch = true, read = false, write = false
    /// Pull /NMI instead of halting.
    public var nmi = false

    public var bpctrl: UInt8 {
        BpCtrl.enable | (fetch ? BpCtrl.fetch : 0) | (read ? BpCtrl.read : 0) | (write ? BpCtrl.write : 0) | (nmi ? BpCtrl.nmi : 0)
    }

    /// "ECHO $CE05 → FCE05", "C951 → FC951", or "FC951"; the OO-2's "putc $FF0790" or "FF0790".
    public var description: String {
        if let cpuLong {
            let isHex = text.range(of: #"^\$?[0-9A-Fa-f]{1,6}$|^\$?[0-9A-Fa-f]{1,2}:[0-9A-Fa-f]{1,4}$"#, options: .regularExpression) != nil
            return isHex ? hex(cpuLong, 6) : "\(text) $\(hex(cpuLong, 6))"
        }
        guard let cpu else { return hex(physical, 5) }
        let isHex = text.range(of: #"^\$?[0-9A-Fa-f]{1,4}$"#, options: .regularExpression) != nil
        return (isHex ? "" : "\(text) $") + "\(hex(cpu, 4)) → \(hex(physical, 5))"
    }
}

/// What the card latched when a breakpoint fired.
public struct BreakpointHit: Equatable, Sendable {
    public var physical: UInt32
    public var data: UInt8
    /// LSTAT: bit 0 SYNC, bit 1 RWB (a read), bit 2 VPB.
    public var stat: UInt8
}

/// Upper-case hex of `width` digits.
public func hex<T: BinaryInteger>(_ v: T, _ width: Int) -> String {
    let s = String(v, radix: 16, uppercase: true)
    return s.count >= width ? s : String(repeating: "0", count: width - s.count) + s
}

/// The panel's breakpoints: a list, one armed.
public final class Breakpoints {
    /// BPADDR's reach on the OO-1's card (revision 1), and on the OO-2's (revision 2).
    public static let bpaddrMax: UInt32 = 0xFFFFF, bpaddrMaxWide: UInt32 = 0xFF_FFFF
    public private(set) var list: [Breakpoint]
    public private(set) var armed: Int?
    /// The OO-2's: 24-bit CPU addresses and BPADDR.
    public let wide: Bool
    private var next: Int

    /// `saved` as kept for this kind of machine: a saved one of the other kind (a 24-bit one on the OO-1's list,
    /// a 20-bit one on the OO-2's) isn't taken.
    public init(saved: [Breakpoint] = [], wide: Bool = false) {
        self.wide = wide
        list = saved.filter { wide ? $0.cpuLong != nil && $0.physical <= Self.bpaddrMaxWide : $0.cpuLong == nil && $0.physical <= Self.bpaddrMax }
        next = (list.map(\.id).max() ?? 0) + 1
    }

    /// Whether bank 8 goes to the video aperture now: the north bridge there (NB_ID, $C6FF, not $FF) with
    /// MAP's AP8 ($C6A5 bit 0) set.
    public static func bank8Aperture(_ m: Machine) -> Bool {
        m.peekIo(0x6FF) != 0xFF && m.peekIo(0x6A5) & 1 != 0
    }

    /// Add one. @return the breakpoint, or why not
    public func add(_ typed: String, in m: Machine, fetch: Bool = true, read: Bool = false, write: Bool = false) -> Result<Breakpoint, BreakpointError> {
        let t = typed.trimmingCharacters(in: .whitespaces)
        guard !t.isEmpty else { return .failure(.init("type an address or a label")) }
        if wide {
            guard let a = m.resolveLong(t) else { return .failure(.init("\(t): not a label or a 24-bit hex address")) }
            var b = Breakpoint(id: next, text: t, cpu: nil, cpuLong: a, physical: a, fetch: fetch, read: read, write: write)
            if !b.fetch && !b.read && !b.write { b.fetch = true }
            next += 1
            list.append(b)
            return .success(b)
        }
        var cpu: UInt16?
        let physical: UInt32
        if t.range(of: #"^\$?[0-9A-Fa-f]{5}$"#, options: .regularExpression) != nil {
            physical = UInt32(t.replacingOccurrences(of: "$", with: ""), radix: 16) ?? 0
        } else {
            guard let a = m.resolve(t) else { return .failure(.init("\(t): not a label or a hex address")) }
            cpu = a
            physical = m.physical(a)
        }
        if physical > Self.bpaddrMax {
            return .failure(.init("\(t): $\(hex(cpu ?? 0, 4)) is \(hex(physical, 6)), above FFFFF: the Console card's breakpoint is 20 bits and never matches the flash or the video aperture"))
        }
        if physical >> 16 == 8 && Self.bank8Aperture(m) {
            return .failure(.init("\(t): bank 8 is the video aperture while AP8 (MAP, $C6A5 bit 0) is set, so \(hex(physical, 5)) never reaches the bus: this breakpoint could never fire"))
        }
        var b = Breakpoint(id: next, text: t, cpu: cpu, physical: physical, fetch: fetch, read: read, write: write)
        if !b.fetch && !b.read && !b.write { b.fetch = true }
        next += 1
        list.append(b)
        return .success(b)
    }

    public func remove(_ id: Int, in m: Machine) {
        if armed == id { arm(nil, in: m) }
        list.removeAll { $0.id == id }
    }

    /// Arm one (nil: none), written to the card.
    public func arm(_ id: Int?, in m: Machine) {
        armed = list.contains { $0.id == id } ? id : nil
        write(m)
    }

    public func set(_ id: Int, fetch: Bool? = nil, read: Bool? = nil, write: Bool? = nil, nmi: Bool? = nil, in m: Machine) {
        guard let i = list.firstIndex(where: { $0.id == id }) else { return }
        if let fetch { list[i].fetch = fetch }
        if let read { list[i].read = read }
        if let write { list[i].write = write }
        if let nmi { list[i].nmi = nmi }
        if !list[i].fetch && !list[i].read && !list[i].write { list[i].fetch = true } // one that matches nothing is none
        if id == armed { self.write(m) }
    }

    /// The armed one (or none) to the card: after arming, and after the power comes on. On the OO-2 a fetch one is
    /// the emulator's own breakpoint too (C API 0.14.0, ooe-6502 issue 127): on kit oo2/0.16's north bridge revision 6
    /// the card's compare never sees a fetch from the CPU card's RAM or flash (only MONSEL's copies, MONSEL 0 at
    /// reset, as on the real card), so the emulator's halts the card there as the compare would; the card's compare
    /// stays for what the backplane carries (I/O, reads and writes).
    public func write(_ m: Machine) {
        m.cardWrite(ConsoleCard.bpctrl, 0) // never armed on a half-written address
        m.clearBreakpoints()
        guard let b = list.first(where: { $0.id == armed }) else { return }
        for i in 0..<3 { m.cardWrite(ConsoleCard.bpaddr + UInt8(i), UInt8(truncatingIfNeeded: b.physical >> (8 * UInt32(i)))) }
        m.cardWrite(ConsoleCard.bpctrl, b.bpctrl)
        if wide, b.fetch, !b.nmi, let pc = b.cpuLong { m.addBreakpoint(pc) }
    }

    /// STATUS says one fired: the cycle it latched; nil if not.
    public static func hit(_ m: Machine) -> BreakpointHit? {
        guard m.cardRead(ConsoleCard.status) & ConsoleCard.statusHit != 0 else { return nil }
        let r = { (o: UInt8) in UInt32(m.cardRead(o)) }
        let physical = r(ConsoleCard.laddr) | r(ConsoleCard.laddr + 1) << 8 | r(ConsoleCard.laddr + 2) << 16
        return BreakpointHit(physical: physical, data: m.cardRead(ConsoleCard.ldata), stat: m.cardRead(ConsoleCard.lstat))
    }

    /// The hit bit stays until a 1 is written to it.
    public static func clearHit(_ m: Machine) { m.cardWrite(ConsoleCard.status, ConsoleCard.statusHit) }
}

public struct BreakpointError: Error, Equatable, CustomStringConvertible {
    public let description: String
    init(_ why: String) { description = why }
}

/// The panel's Run, Halt and Step, as the page's toolbar drives them.
public enum PanelControl {
    public static func run(_ m: Machine) {
        m.setPanel(halt: false, busCycle: false)
        m.press(.cont)
    }

    public static func halt(_ m: Machine) { m.setPanel(halt: true, busCycle: false) }

    /// One instruction: HALT down with S INST, then CONT (taken at the next run).
    public static func step(_ m: Machine) {
        m.setPanel(halt: true, busCycle: false)
        m.press(.cont)
    }
}

/// One line of the disassembly.
public struct DisassemblyLine: Equatable, Identifiable, Sendable {
    public var addr: UInt16
    public var bytes: [UInt8]
    public var text: String
    public var label: String?
    public var id: UInt16 { addr }
}

extension Machine {
    /// `count` instructions from `addr` on.
    public func disassembly(from addr: UInt16, count: Int) -> [DisassemblyLine] {
        var lines: [DisassemblyLine] = []
        var pc = addr
        for _ in 0..<count {
            guard let d = disassemble(pc) else { break }
            let bytes = (0..<d.length).map { peek(pc &+ UInt16($0)) }
            lines.append(DisassemblyLine(addr: pc, bytes: bytes, text: d.text, label: symbol(at: pc)))
            pc &+= UInt16(d.length)
        }
        return lines
    }

    /// 16 bytes a row from `addr` (CPU addresses, with no bus cycle).
    public func memoryRows(from addr: UInt16, rows: Int) -> [(addr: UInt16, bytes: [UInt8])] {
        (0..<rows).map { r in
            let a = addr &+ UInt16(truncatingIfNeeded: r * 16)
            return (a, (0..<16).map { peek(a &+ UInt16($0)) })
        }
    }
}

/// One line of a 65816's disassembly: its address is A0-A23.
public struct DisassemblyLine816: Equatable, Identifiable, Sendable {
    public var addr: UInt32
    public var bytes: [UInt8]
    public var text: String
    public var label: String?
    public var id: UInt32 { addr }
}

extension Machine {
    /// `count` 65816 instructions from `addr` (A0-A23) on, an immediate operand's width as `m8` and `x8` say at the
    /// first (the CPU's own, for a listing from the PC) and as a REP or SEP on the way changes them (in native
    /// mode, `emulation` false). The bytes wrap within the bank, as the CPU fetches them.
    public func disassemblyLong(from addr: UInt32, count: Int, m8: Bool, x8: Bool, emulation: Bool = false) -> [DisassemblyLine816] {
        var lines: [DisassemblyLine816] = []
        var pc = addr & 0xFF_FFFF
        var m8 = m8, x8 = x8
        let next = { (a: UInt32, n: UInt32) in (a & 0xFF_0000) | ((a &+ n) & 0xFFFF) }
        for _ in 0..<count {
            guard let d = disassembleLong(pc, m8: m8, x8: x8) else { break }
            let bytes = (0..<UInt32(d.length)).map { peekLong(next(pc, $0)) }
            lines.append(DisassemblyLine816(addr: pc, bytes: bytes, text: d.text, label: symbol(atLong: pc)))
            if !emulation, bytes.count == 2, bytes[0] == 0xC2 || bytes[0] == 0xE2 { // REP, SEP
                let set = bytes[0] == 0xE2
                if bytes[1] & 0x20 != 0 { m8 = set }
                if bytes[1] & 0x10 != 0 { x8 = set }
            }
            pc = next(pc, UInt32(d.length))
        }
        return lines
    }

    /// 16 bytes a row from `addr` (A0-A23, as the CPU reads it now), with no bus cycle.
    public func memoryRowsLong(from addr: UInt32, rows: Int) -> [(addr: UInt32, bytes: [UInt8])] {
        (0..<rows).map { r in
            let a = (addr &+ UInt32(r * 16)) & 0xFF_FFFF
            return (a, (0..<16).map { peekLong((a &+ UInt32($0)) & 0xFF_FFFF) })
        }
    }
}
