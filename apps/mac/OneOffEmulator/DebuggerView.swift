// DebuggerView.swift — the debugger's window (Machine ▸ Debugger, ⇧⌘D): the web page's debugger pane (apps/web/ui/
// src/debugger/) for the OO-1's 6502, with the disassembly and the memory view the page doesn't have yet.
//
// - Run, Halt and Step are the panel's (the Emulator's: the HALT switch and CONT, as the front panel shows them);
//   the state says running, halted (and where a breakpoint stopped it), stopped (STP) or off.
// - CPU: PC A X Y S P, the flags and the cycle count, and the disassembly from the PC (the C API's, ca65's text,
//   with the BIOS's labels), the PC's line marked. The listing holds still while the PC stays in it, so a step
//   moves the mark, not the page; Go shows another address or label instead of following the PC.
// - Memory: 16 rows of 16 bytes from an address or label, as the CPU sees them (through the windows), with no
//   bus cycle.
// - Breakpoints: the Console card's comparator (OOEKit's Breakpoints): a list, kept between runs; one armed.
// - Trace: the bus's latest cycles (cycle, physical, CPU address, data, R/W, SYNC, VPB, an I/O cycle's module),
//   recorded only while this tab shows, so it costs nothing otherwise.
//
// It reads the machine ten times a second while the window is open (the frame loop runs the machine; this only
// looks), and not at all while it is closed.
//
// The OO-2's 65816 (C API 0.4.0): C X Y S D DBR PBR P and E, the PC as PBR:PC, the flags as native mode's (M and
// X) or emulation mode's; the disassembly from the PC at the CPU's widths (following a REP or SEP on the way),
// with its 24-bit labels; Memory by 24-bit addresses as the CPU reads them now. A machine file with no Console card
// has no HALT switch, so Halt pauses the frame loop, Step runs one instruction, and Run goes on. The OO-2's Console
// card works Halt, Step and Run as the OO-1's, and its 24-bit comparator takes the breakpoints: labels and 24-bit
// CPU addresses, kept as the OO-2's own list. The trace's rows are the C API's long ones (0.5.0): the physical
// address A0-A23 and the CPU's as bank:address (bb:aaaa); an I/O cycle is one in the OO-2's blocks, $F80000-$F8FFFF.
//
// The dual-816 card's CPU 1 (C API 0.13.0, ooe-6502 issue 114): while it is fitted, CPU 0 and CPU 1 (`dbg-cpu`) pick
// the CPU the registers and the listing show and Step steps (the Emulator's stepCpu(): CONT's instructions until that
// CPU has made one, the other running meanwhile); a line says what CPU 1 is doing (`dbg-cpu1-state`), and the trace
// has a first column, the CPU of each cycle, whose cycle is that CPU's own count.

import AppKit
import OOEKit
import SwiftUI

/// The breakpoints' lists, kept between runs (UserDefaults, as the page keeps them in its storage), a key for each
/// kind of machine: "breakpoints" the OO-1's (as ever), "breakpoints.oo2" the OO-2's 24-bit list (any 65816
/// machine's). Not kept in a run with its own support folder (OOE_SUPPORT_DIR: the UI tests'), so tests leave
/// nothing behind.
enum BreakpointStore {
    static let kept = (ProcessInfo.processInfo.environment["OOE_SUPPORT_DIR"] ?? "").isEmpty

    static func key(wide: Bool) -> String { wide ? "breakpoints.oo2" : "breakpoints" }

    static func load(wide: Bool) -> [Breakpoint] {
        guard kept, let data = UserDefaults.standard.data(forKey: key(wide: wide)) else { return [] }
        return (try? JSONDecoder().decode([Breakpoint].self, from: data)) ?? []
    }

    static func save(_ list: [Breakpoint], wide: Bool) {
        if kept, let data = try? JSONEncoder().encode(list) { UserDefaults.standard.set(data, forKey: key(wide: wide)) }
    }
}

@MainActor
final class DebuggerModel: ObservableObject {
    enum Tab: String, CaseIterable, Identifiable {
        case cpu = "CPU", memory = "Memory", breakpoints = "Breakpoints", trace = "Trace"
        var id: Self { self }
    }

    static let lines = 24, memoryRows = 16, traceRows = 64, traceDepth: UInt32 = 1024

    let emulator: Emulator
    @Published var tab: Tab = Tab(rawValue: UserDefaults.standard.string(forKey: "dbg.tab") ?? "") ?? .cpu {
        didSet {
            UserDefaults.standard.set(tab.rawValue, forKey: "dbg.tab")
            watch()
            refresh()
        }
    }
    @Published private(set) var registers: Registers?
    /// The 65816's, on a 65816 machine (then `registers` is nil).
    @Published private(set) var registers816: Registers816?
    @Published private(set) var lines816: [DisassemblyLine816] = []
    @Published private(set) var memory816: [(addr: UInt32, bytes: [UInt8])] = []
    /// Where the 65816's listing starts while it doesn't follow the PC, and its memory view.
    @Published var listingAt816: UInt32?
    @Published var memoryAt816: UInt32 = 0x00_0200
    @Published private(set) var cycles: UInt64 = 0
    /// The dual-816 card's CPU 1 is fitted: the CPU picker shows.
    @Published private(set) var cpu1Fitted = false
    /// The CPU the registers, the listing and Step are: 0, or 1 while CPU 1 is fitted.
    @Published var cpu = 0 {
        didSet { listingAt816 = nil; refresh() }
    }
    @Published private(set) var cpu1State = ""
    /// The emulator's breakpoint hit now showing has switched the picker to its CPU.
    private var hitShown = false
    @Published private(set) var state = "off"
    @Published private(set) var hit: String?
    @Published private(set) var lines: [DisassemblyLine] = []
    /// Where the listing starts while it doesn't follow the PC.
    @Published var listingAt: UInt16?
    @Published var listingField = ""
    @Published private(set) var memory: [(addr: UInt16, bytes: [UInt8])] = []
    @Published var memoryAt: UInt16 = 0x0200
    @Published var memoryField = "0200"
    @Published private(set) var trace: [TraceRow] = []
    @Published var newBreakpoint = ""
    @Published var bpRead = false
    @Published var bpWrite = false
    @Published private(set) var bpError: String?
    @Published private(set) var breakpoints: [Breakpoint] = []
    @Published private(set) var armed: Int?
    @Published var fieldError: String?

    private var timer: Timer?
    private var visible = false

    init(emulator: Emulator) {
        self.emulator = emulator
        breakpoints = emulator.breakpoints.list
        armed = emulator.breakpoints.armed
    }

    private var machine: Machine { emulator.machine }

    func appear() {
        visible = true
        watch()
        refresh()
        timer?.invalidate()
        timer = Timer.scheduledTimer(withTimeInterval: 0.1, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.refresh() }
        }
    }

    func disappear() {
        visible = false
        timer?.invalidate()
        timer = nil
        watch()
    }

    /// The trace ring records only while its tab shows.
    private func watch() {
        machine.setTrace(visible && tab == .trace, depth: Self.traceDepth)
    }

    func refresh() {
        guard machine.isOpen else { return }
        if emulator.breakpoints.list != breakpoints || emulator.breakpoints.armed != armed { // another machine's list
            breakpoints = emulator.breakpoints.list
            armed = emulator.breakpoints.armed
        }
        guard emulator.powered else {
            state = "off"
            registers = nil
            registers816 = nil
            return
        }
        if emulator.is65816 {
            refresh816()
            return
        }
        registers816 = nil
        let r = machine.registers
        if r != registers { registers = r }
        cycles = machine.cycles
        if let h = Breakpoints.hit(machine) {
            let kind = h.stat & 1 != 0 ? "fetch" : h.stat & 2 != 0 ? "read" : "write"
            hit = "Breakpoint: \(hex(h.physical, 5)) \(kind), data \(hex(h.data, 2))"
        } else {
            hit = nil
        }
        let s = machine.stopped ? "stopped (STP)" : machine.halted ? "halted" : "running"
        if s != state { state = s }
        switch tab {
        case .cpu: listing(pc: r.pc)
        case .memory: memory = machine.memoryRows(from: memoryAt, rows: Self.memoryRows)
        case .trace: trace = machine.trace(max: Self.traceRows)
        case .breakpoints: break
        }
    }

    private func refresh816() {
        registers = nil
        let fitted = machine.cpu1Fitted
        if fitted != cpu1Fitted { cpu1Fitted = fitted }
        if !fitted && cpu != 0 { cpu = 0 } // CPU 1 gone with a power cycle: CPU 0's again
        // A breakpoint's halt (the emulator's own, either CPU: ooe-6502 issue 127, R131-2) shows the CPU that fetched
        // there, once a hit: the picker stays where it is put after that.
        let host = machine.breakpointHit
        if let h = host, !hitShown {
            hitShown = true
            if fitted && h.cpu != cpu {
                cpu = h.cpu // its didSet refreshes again, on that CPU
                return
            }
        } else if host == nil {
            hitShown = false
        }
        let r = cpu == 1 ? machine.registers816(cpu: 1) : machine.registers816
        if r != registers816 { registers816 = r }
        let words: [CpuState: String] = [.running: "running", .waiting: "waiting (WAI)", .stopped: "stopped (STP)",
                                         .held: "held in reset (RUN1 clear)"]
        let note = fitted ? "CPU 1 \(words[machine.cpuState(1)] ?? "")" : ""
        if note != cpu1State { cpu1State = note }
        cycles = cpu == 1 ? machine.cycles(cpu: 1) : machine.cycles
        hit = emulator.breakpointsHere ? Breakpoints.hit(machine).map { h in
            "Breakpoint: \(hex(h.physical, 6)) \(h.stat & 1 != 0 ? "fetch" : h.stat & 2 != 0 ? "read" : "write"), data \(hex(h.data, 2))"
        } : nil
        let s = machine.stopped ? "stopped (STP)" : emulator.halted ? "halted" : "running"
        if s != state { state = s }
        switch tab {
        case .cpu:
            if let at = listingAt816 {
                lines816 = machine.disassemblyLong(from: at, count: Self.lines, m8: r.m8, x8: r.x8, emulation: r.e)
            } else {
                let keep = lines816.prefix(Self.lines - 6).contains { $0.addr == r.pc }
                lines816 = machine.disassemblyLong(from: keep ? lines816[0].addr : r.pc, count: Self.lines,
                                                   m8: r.m8, x8: r.x8, emulation: r.e)
            }
        case .memory: memory816 = machine.memoryRowsLong(from: memoryAt816, rows: Self.memoryRows)
        case .trace: trace = machine.traceLong(max: Self.traceRows)
        case .breakpoints: break
        }
    }

    /// From listingAt, or from the PC: kept still while the PC is in its first lines.
    private func listing(pc: UInt16) {
        if let at = listingAt {
            lines = machine.disassembly(from: at, count: Self.lines)
            return
        }
        let keep = lines.prefix(Self.lines - 6).contains { $0.addr == pc }
        lines = machine.disassembly(from: keep ? lines[0].addr : pc, count: Self.lines)
    }

    // MARK: the controls

    // A machine with a Console card: its HALT switch and CONT. Without one (a machine file's): the frame
    // loop paused, and one instruction run at a time.

    func run() {
        guard emulator.hasPanel else {
            emulator.setPaused(false)
            refresh()
            return
        }
        Breakpoints.clearHit(machine)
        emulator.panelRun()
        refresh()
    }

    func halt() {
        guard emulator.hasPanel else {
            emulator.setPaused(true)
            refresh()
            return
        }
        emulator.panelHalt()
        refresh()
    }

    func step() {
        if emulator.is65816 && cpu1Fitted { // either CPU, by the pair
            Breakpoints.clearHit(machine)
            emulator.stepCpu(cpu)
            refresh()
            return
        }
        guard emulator.hasPanel else {
            emulator.stepInstruction()
            refresh()
            return
        }
        Breakpoints.clearHit(machine)
        emulator.panelStep()
    }

    /// Show the listing from an address or label (empty: follow the PC).
    func goListing() {
        let t = listingField.trimmingCharacters(in: .whitespaces)
        if emulator.is65816 {
            if t.isEmpty {
                listingAt816 = nil
                fieldError = nil
            } else if let a = machine.resolveLong(t) {
                listingAt816 = a
                fieldError = nil
            } else {
                fieldError = "\(t): not a label or a 24-bit hex address"
            }
            refresh()
            return
        }
        if t.isEmpty {
            listingAt = nil
            fieldError = nil
        } else if let a = machine.resolve(t) {
            listingAt = a
            fieldError = nil
        } else {
            fieldError = "\(t): not a label or a hex address"
        }
        refresh()
    }

    func goMemory() {
        let t = memoryField.trimmingCharacters(in: .whitespaces)
        if emulator.is65816 {
            if let a = machine.resolveLong(t) {
                memoryAt816 = a
                fieldError = nil
            } else {
                fieldError = "\(t): not a label or a 24-bit hex address"
            }
            refresh()
            return
        }
        if let a = machine.resolve(t) {
            memoryAt = a
            fieldError = nil
        } else {
            fieldError = "\(t): not a label or a hex address"
        }
        refresh()
    }

    func page(_ rows: Int) {
        if emulator.is65816 {
            memoryAt816 = UInt32(truncatingIfNeeded: Int64(memoryAt816) + Int64(rows * 16)) & 0xFF_FFFF
            memoryField = hex(memoryAt816, 6)
        } else {
            memoryAt &+= UInt16(truncatingIfNeeded: rows * 16)
            memoryField = hex(memoryAt, 4)
        }
        refresh()
    }

    // MARK: the breakpoints

    private func changed() {
        breakpoints = emulator.breakpoints.list
        armed = emulator.breakpoints.armed
        BreakpointStore.save(breakpoints, wide: emulator.breakpoints.wide)
    }

    func addBreakpoint() {
        switch emulator.breakpoints.add(newBreakpoint, in: machine, fetch: !(bpRead || bpWrite), read: bpRead, write: bpWrite) {
        case .success(let b):
            bpError = nil
            newBreakpoint = ""
            emulator.breakpoints.arm(b.id, in: machine) // the newest is the one armed: the card has one comparator
        case .failure(let why):
            bpError = why.description
        }
        changed()
    }

    func arm(_ id: Int?) {
        emulator.breakpoints.arm(id, in: machine)
        changed()
    }

    func remove(_ id: Int) {
        emulator.breakpoints.remove(id, in: machine)
        changed()
    }

    func set(_ id: Int, fetch: Bool? = nil, read: Bool? = nil, write: Bool? = nil, nmi: Bool? = nil) {
        emulator.breakpoints.set(id, fetch: fetch, read: read, write: write, nmi: nmi, in: machine)
        changed()
    }
}

struct DebuggerWindow: View {
    @ObservedObject var emulator: Emulator
    @StateObject private var model: DebuggerModel

    init(emulator: Emulator) {
        self.emulator = emulator
        _model = StateObject(wrappedValue: DebuggerModel(emulator: emulator))
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 8) {
                Button("Run") { model.run() }
                    .accessibilityIdentifier("dbg-run")
                    .help(emulator.hasPanel ? "HALT to ENABLE, then CONT" : "The machine runs on (no Console card: the frame loop)")
                Button("Halt") { model.halt() }
                    .accessibilityIdentifier("dbg-halt")
                    .help(emulator.hasPanel ? "The HALT switch down" : "The frame loop stops running the machine (no Console card)")
                Button(model.cpu1Fitted ? "Step CPU \(model.cpu)" : "Step") { model.step() }
                    .accessibilityIdentifier("dbg-step")
                    .keyboardShortcut(.downArrow, modifiers: [.command])
                    .help(emulator.hasPanel ? "One instruction: S INST, then CONT (⌘↓)" : "One instruction (⌘↓)")
                Text(model.state)
                    .font(.callout.weight(.semibold))
                    .accessibilityIdentifier("dbg-state")
                if let hit = model.hit {
                    Text(hit).font(.callout).foregroundStyle(.orange).accessibilityIdentifier("dbg-hit")
                }
                Spacer()
            }
            .disabled(!emulator.powered)
            Picker("", selection: $model.tab) {
                ForEach(DebuggerModel.Tab.allCases) { Text($0.rawValue).tag($0) }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .accessibilityIdentifier("dbg-tabs")
            Group {
                switch model.tab {
                case .cpu: cpu
                case .memory: memory
                case .breakpoints: breakpoints
                case .trace: trace
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
            if let why = model.fieldError {
                Text(why).font(.caption).foregroundStyle(.red)
            }
        }
        .padding(12)
        .font(.system(.body, design: .monospaced))
        .frame(minWidth: 520, idealWidth: 600, minHeight: 480, idealHeight: 620)
        .navigationTitle("Debugger")
        .navigationSubtitle(!emulator.powered ? "off" : emulator.is65816 ? "\(emulator.choice?.title ?? "the machine")'s 65816"
                            : "\(emulator.choice?.title ?? "the OO-1")'s 6502")
        .onAppear { model.appear() }
        .onDisappear { model.disappear() }
    }

    private let flagNames = ["N", "V", "-", "B", "D", "I", "Z", "C"]

    private var cpu: some View {
        VStack(alignment: .leading, spacing: 8) {
            if model.cpu1Fitted {
                HStack(spacing: 12) {
                    Picker("", selection: $model.cpu) {
                        Text("CPU 0").tag(0)
                        Text("CPU 1").tag(1)
                    }
                    .pickerStyle(.segmented)
                    .labelsHidden()
                    .frame(width: 160)
                    .accessibilityIdentifier("dbg-cpu")
                    Text(model.cpu1State).foregroundStyle(.secondary).accessibilityIdentifier("dbg-cpu1-state")
                }
            }
            if let r = model.registers816 {
                registers816(r)
            } else if let r = model.registers {
                HStack(spacing: 16) {
                    register("PC", hex(r.pc, 4), id: "dbg-pc")
                    register("A", hex(r.a, 2), id: "dbg-a")
                    register("X", hex(r.x, 2), id: "dbg-x")
                    register("Y", hex(r.y, 2), id: "dbg-y")
                    register("S", hex(r.s, 2), id: "dbg-s")
                    register("P", hex(r.p, 2), id: "dbg-p")
                }
                HStack(spacing: 6) {
                    ForEach(0..<8, id: \.self) { i in
                        Text(flagNames[i]).foregroundStyle((r.p >> (7 - i)) & 1 == 1 ? Color.primary : Color.secondary.opacity(0.4))
                    }
                    Text("cycle \(model.cycles)").foregroundStyle(.secondary).padding(.leading, 12)
                }
            } else {
                Text("The power is off.").foregroundStyle(.secondary)
            }
            HStack {
                TextField("Address or label (empty: follow the PC)", text: $model.listingField)
                    .onSubmit { model.goListing() }
                    .accessibilityIdentifier("dbg-listing-field")
                Button("Go") { model.goListing() }
            }
            if emulator.is65816 {
                listing816
            } else {
                listing
            }
        }
    }

    private let flags816 = ["N", "V", "M", "X", "D", "I", "Z", "C"]
    private let flagsEmulation = ["N", "V", "1", "B", "D", "I", "Z", "C"]

    private func registers816(_ r: Registers816) -> some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack(spacing: 14) {
                register("PC", "\(hex(r.pbr, 2)):\(hex(r.pc & 0xFFFF, 4))", id: "dbg-pc")
                register("C", hex(r.c, 4), id: "dbg-c")
                register("X", hex(r.x, 4), id: "dbg-x")
                register("Y", hex(r.y, 4), id: "dbg-y")
                register("S", hex(r.s, 4), id: "dbg-s")
            }
            HStack(spacing: 14) {
                register("D", hex(r.d, 4), id: "dbg-d")
                register("DBR", hex(r.dbr, 2), id: "dbg-dbr")
                register("PBR", hex(r.pbr, 2), id: "dbg-pbr")
                register("P", hex(r.p, 2), id: "dbg-p")
                register("E", r.e ? "1" : "0", id: "dbg-e")
            }
            HStack(spacing: 6) {
                let names = r.e ? flagsEmulation : flags816
                ForEach(0..<8, id: \.self) { i in
                    Text(names[i]).foregroundStyle((r.p >> (7 - i)) & 1 == 1 ? Color.primary : Color.secondary.opacity(0.4))
                }
                Text(r.e ? "emulation" : "native").foregroundStyle(.secondary).padding(.leading, 8)
                Text("cycle \(model.cycles)").foregroundStyle(.secondary).padding(.leading, 8)
            }
        }
    }

    private var listing816: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 1) {
                ForEach(model.lines816) { line in
                    let here = line.addr == model.registers816?.pc
                    HStack(spacing: 10) {
                        Text(here ? "▶" : " ").foregroundStyle(.orange)
                        Text("\(hex(line.addr >> 16, 2)):\(hex(line.addr & 0xFFFF, 4))")
                        Text(line.bytes.map { hex($0, 2) }.joined(separator: " ")).frame(width: 90, alignment: .leading)
                            .foregroundStyle(.secondary)
                        Text(line.label.map { "\($0):" } ?? "").frame(width: 110, alignment: .leading).foregroundStyle(.teal)
                            .lineLimit(1)
                        Text(line.text)
                    }
                    .background(here ? Color.orange.opacity(0.12) : Color.clear)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
        .accessibilityIdentifier("dbg-disasm")
    }

    private var listing: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 1) {
                ForEach(model.lines) { line in
                    let here = line.addr == model.registers?.pc
                    HStack(spacing: 10) {
                        Text(here ? "▶" : " ").foregroundStyle(.orange)
                        Text(hex(line.addr, 4))
                        Text(line.bytes.map { hex($0, 2) }.joined(separator: " ")).frame(width: 70, alignment: .leading)
                            .foregroundStyle(.secondary)
                        Text(line.label.map { "\($0):" } ?? "").frame(width: 110, alignment: .leading).foregroundStyle(.teal)
                            .lineLimit(1)
                        Text(line.text)
                    }
                    .background(here ? Color.orange.opacity(0.12) : Color.clear)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
        .accessibilityIdentifier("dbg-disasm")
    }

    private func register(_ name: String, _ value: String, id: String) -> some View {
        HStack(spacing: 4) {
            Text(name).foregroundStyle(.secondary)
            Text(value).accessibilityIdentifier(id).accessibilityValue(value)
        }
    }

    private var memory: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                TextField("Address or label", text: $model.memoryField)
                    .onSubmit { model.goMemory() }
                    .accessibilityIdentifier("dbg-mem-field")
                Button("Go") { model.goMemory() }
                Button { model.page(-16) } label: { Image(systemName: "chevron.up") }.help("Back 256 bytes")
                Button { model.page(16) } label: { Image(systemName: "chevron.down") }.help("On 256 bytes")
            }
            VStack(alignment: .leading, spacing: 1) {
                if emulator.is65816 {
                    ForEach(model.memory816, id: \.addr) { row in
                        memoryRow("\(hex(row.addr >> 16, 2)):\(hex(row.addr & 0xFFFF, 4))", row.bytes)
                    }
                } else {
                    ForEach(model.memory, id: \.addr) { row in memoryRow(hex(row.addr, 4), row.bytes) }
                }
            }
            .accessibilityElement(children: .combine)
            .accessibilityIdentifier("dbg-memory")
            Text(emulator.is65816 ? "24-bit addresses, as the CPU reads them now (the north bridge's map); with no bus cycle."
                 : "As the CPU sees it now, through the windows; read with no bus cycle.")
                .font(.caption).foregroundStyle(.secondary)
        }
    }

    private func memoryRow(_ addr: String, _ bytes: [UInt8]) -> some View {
        HStack(spacing: 10) {
            Text(addr).foregroundStyle(.secondary)
            Text(bytes.map { hex($0, 2) }.joined(separator: " "))
            Text(String(bytes.map { (0x20..<0x7F).contains($0 & 0x7F) ? Character(UnicodeScalar($0 & 0x7F)) : "." }))
                .foregroundStyle(.secondary)
        }
    }

    @ViewBuilder
    private var breakpoints: some View {
        if !emulator.hasPanel {
            Text("This machine has no Console card, so no breakpoint comparator: Halt and Step work the frame loop instead.")
                .foregroundStyle(.secondary)
                .accessibilityIdentifier("dbg-bp-none")
        } else {
            breakpointList
        }
    }

    private var breakpointList: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                TextField(emulator.is65816 ? "Label, or 24-bit CPU address (FF0790, FF:0790)" : "Label, CPU address, or five-digit physical",
                          text: $model.newBreakpoint)
                    .onSubmit { model.addBreakpoint() }
                    .accessibilityIdentifier("dbg-bp-field")
                Toggle("Read", isOn: $model.bpRead)
                Toggle("Write", isOn: $model.bpWrite)
                Button("Add") { model.addBreakpoint() }.accessibilityIdentifier("dbg-bp-add")
            }
            if let why = model.bpError {
                Text(why).font(.caption).foregroundStyle(.red).accessibilityIdentifier("dbg-bp-error")
            }
            List {
                ForEach(model.breakpoints) { b in
                    HStack(spacing: 10) {
                        Button { model.arm(model.armed == b.id ? nil : b.id) } label: {
                            Image(systemName: model.armed == b.id ? "largecircle.fill.circle" : "circle")
                        }
                        .buttonStyle(.borderless)
                        .help(model.armed == b.id ? "Armed: click to disarm" : "Arm this one (the card has one comparator)")
                        Text(b.description).lineLimit(1)
                        Spacer()
                        Toggle("F", isOn: Binding(get: { b.fetch }, set: { model.set(b.id, fetch: $0) })).help("An opcode fetch")
                        Toggle("R", isOn: Binding(get: { b.read }, set: { model.set(b.id, read: $0) })).help("A read")
                        Toggle("W", isOn: Binding(get: { b.write }, set: { model.set(b.id, write: $0) })).help("A write")
                        Toggle("NMI", isOn: Binding(get: { b.nmi }, set: { model.set(b.id, nmi: $0) })).help("Pull /NMI instead of halting")
                        Button { model.remove(b.id) } label: { Image(systemName: "trash") }.buttonStyle(.borderless)
                    }
                }
            }
            .accessibilityIdentifier("dbg-bp-list")
            Text(emulator.is65816
                 ? "The Console card's comparator: one armed at a time, 24 bits (A0-A23, the CPU's address as the OO-2 puts it on the bus). The card forgets at power off; the armed one is written again at power on. A fetch one halts either CPU, in ROM or RAM: the emulator's own breakpoint does it where the card can't see the fetch. On a revision 6 or 7 bridge with MONSEL 0 (kit 0.16 or 0.17 after a reset) an NMI fetch breakpoint fires only for what the backplane carries: the emulator doesn't raise the NMI itself."
                 : "The Console card's comparator: one armed at a time, 20 bits (A20-A23 0). The card forgets at power off; the armed one is written again at power on.")
                .font(.caption).foregroundStyle(.secondary)
        }
    }

    private var trace: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 0) {
                if model.cpu1Fitted { Text("cpu#").frame(width: 40, alignment: .leading) }
                ForEach(["cycle", "phys", "cpu", "data", "r/w", "sig"], id: \.self) { h in
                    Text(h).frame(width: h == "cycle" ? 130 : h == "sig" ? 150 : h == "cpu" && emulator.is65816 ? 70 : 60, alignment: .leading)
                }
            }
            .foregroundStyle(.secondary)
            ScrollViewReader { scroll in
                ScrollView {
                    VStack(alignment: .leading, spacing: 1) {
                        ForEach(Array(model.trace.enumerated()), id: \.offset) { i, r in
                            traceRow(r).id(i)
                        }
                    }
                }
                .onChange(of: model.trace.last?.cycle) { scroll.scrollTo(model.trace.count - 1, anchor: .bottom) }
            }
            .accessibilityIdentifier("dbg-trace")
            Text("Newest last; recorded only while this tab is open.").font(.caption).foregroundStyle(.secondary)
        }
    }

    private func traceRow(_ r: TraceRow) -> some View {
        let wide = emulator.is65816, io = isIo(r)
        let cpu = wide ? "\(hex(r.bank, 2)):\(hex(r.cpu, 4))" : hex(r.cpu, 4)
        let module = io ? "I/O m\(String(r.module, radix: 16, uppercase: true))" : ""
        let signals = [r.sync ? "SYNC" : "", r.vpb ? "VPB" : "", module].filter { !$0.isEmpty }.joined(separator: " ")
        let color: Color = io ? .teal : r.sync ? .primary : .secondary
        return HStack(spacing: 0) {
            if model.cpu1Fitted { Text(String(r.cpuNo)).frame(width: 40, alignment: .leading) }
            Text(String(r.cycle)).frame(width: 130, alignment: .leading)
            Text(hex(r.physical, wide ? 6 : 5)).frame(width: 60, alignment: .leading)
            Text(cpu).frame(width: wide ? 70 : 60, alignment: .leading)
            Text(hex(r.data, 2)).frame(width: 60, alignment: .leading)
            Text(r.write ? "W" : "R").frame(width: 60, alignment: .leading)
            Text(signals).frame(width: 150, alignment: .leading)
        }
        .foregroundStyle(color)
    }

    /// A cycle to a card's registers: the OO-1's I/O hole ($C000-$C7FF), or the OO-2's blocks ($F80000-$F8FFFF).
    private func isIo(_ r: TraceRow) -> Bool { emulator.is65816 ? r.cpuLong >> 16 == 0xF8 : r.io }
}
