// DebuggerView.swift — the debugger's window (Machine ▸ Debugger, ⇧⌘D): the web page's debugger pane (apps/web/ui/
// src/debugger/) for the OO-1's 6502, with the disassembly and the memory view the page doesn't have yet.
//
// - Run, Halt and Step are the panel's (OOEKit's PanelControl: the HALT switch and CONT); the state says running,
//   halted (and where a breakpoint stopped it), stopped (STP) or off.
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
// looks), and not at all while it is closed. The OO-2's 65816 comes when its frames are in the C API.

import AppKit
import OOEKit
import SwiftUI

/// The breakpoints' list, kept between runs (UserDefaults, as the page keeps them in its storage); not kept in a
/// run with its own support folder (OO1_SUPPORT_DIR: the UI tests'), so tests leave nothing behind.
enum BreakpointStore {
    static let key = "breakpoints"
    static let kept = (ProcessInfo.processInfo.environment["OO1_SUPPORT_DIR"] ?? "").isEmpty

    static func load() -> [Breakpoint] {
        guard kept, let data = UserDefaults.standard.data(forKey: key) else { return [] }
        return (try? JSONDecoder().decode([Breakpoint].self, from: data)) ?? []
    }

    static func save(_ list: [Breakpoint]) {
        if kept, let data = try? JSONEncoder().encode(list) { UserDefaults.standard.set(data, forKey: key) }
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
    @Published private(set) var cycles: UInt64 = 0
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
        guard emulator.powered else {
            state = "off"
            registers = nil
            return
        }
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

    func run() {
        Breakpoints.clearHit(machine)
        PanelControl.run(machine)
        refresh()
    }

    func halt() {
        PanelControl.halt(machine)
        refresh()
    }

    func step() {
        Breakpoints.clearHit(machine)
        PanelControl.step(machine)
    }

    /// Show the listing from an address or label (empty: follow the PC).
    func goListing() {
        let t = listingField.trimmingCharacters(in: .whitespaces)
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
        if let a = machine.resolve(t) {
            memoryAt = a
            fieldError = nil
        } else {
            fieldError = "\(t): not a label or a hex address"
        }
        refresh()
    }

    func page(_ rows: Int) {
        memoryAt &+= UInt16(truncatingIfNeeded: rows * 16)
        memoryField = hex(memoryAt, 4)
        refresh()
    }

    // MARK: the breakpoints

    private func changed() {
        breakpoints = emulator.breakpoints.list
        armed = emulator.breakpoints.armed
        BreakpointStore.save(breakpoints)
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
                    .help("HALT to ENABLE, then CONT")
                Button("Halt") { model.halt() }
                    .accessibilityIdentifier("dbg-halt")
                    .help("The HALT switch down")
                Button("Step") { model.step() }
                    .accessibilityIdentifier("dbg-step")
                    .keyboardShortcut(.downArrow, modifiers: [.command])
                    .help("One instruction: S INST, then CONT (⌘↓)")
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
        .navigationSubtitle(emulator.powered ? "the OO-1's 6502" : "off")
        .onAppear { model.appear() }
        .onDisappear { model.disappear() }
    }

    private let flagNames = ["N", "V", "-", "B", "D", "I", "Z", "C"]

    private var cpu: some View {
        VStack(alignment: .leading, spacing: 8) {
            if let r = model.registers {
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
                ForEach(model.memory, id: \.addr) { row in
                    HStack(spacing: 10) {
                        Text(hex(row.addr, 4)).foregroundStyle(.secondary)
                        Text(row.bytes.map { hex($0, 2) }.joined(separator: " "))
                        Text(String(row.bytes.map { (0x20..<0x7F).contains($0 & 0x7F) ? Character(UnicodeScalar($0 & 0x7F)) : "." }))
                            .foregroundStyle(.secondary)
                    }
                }
            }
            .accessibilityElement(children: .combine)
            .accessibilityIdentifier("dbg-memory")
            Text("As the CPU sees it now, through the windows; read with no bus cycle.").font(.caption).foregroundStyle(.secondary)
        }
    }

    private var breakpoints: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                TextField("Label, CPU address, or five-digit physical", text: $model.newBreakpoint)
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
            Text("The Console card's comparator: one armed at a time, 20 bits (A20-A23 0). The card forgets at power off; the armed one is written again at power on.")
                .font(.caption).foregroundStyle(.secondary)
        }
    }

    private var trace: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack(spacing: 0) {
                ForEach(["cycle", "phys", "cpu", "data", "r/w", "sig"], id: \.self) { h in
                    Text(h).frame(width: h == "cycle" ? 130 : h == "sig" ? 150 : 60, alignment: .leading)
                }
            }
            .foregroundStyle(.secondary)
            ScrollViewReader { scroll in
                ScrollView {
                    VStack(alignment: .leading, spacing: 1) {
                        ForEach(Array(model.trace.enumerated()), id: \.offset) { i, r in
                            HStack(spacing: 0) {
                                Text(String(r.cycle)).frame(width: 130, alignment: .leading)
                                Text(hex(r.physical, 5)).frame(width: 60, alignment: .leading)
                                Text(hex(r.cpu, 4)).frame(width: 60, alignment: .leading)
                                Text(hex(r.data, 2)).frame(width: 60, alignment: .leading)
                                Text(r.write ? "W" : "R").frame(width: 60, alignment: .leading)
                                Text([r.sync ? "SYNC" : "", r.vpb ? "VPB" : "", r.io ? "I/O m\(String(r.module, radix: 16, uppercase: true))" : ""]
                                    .filter { !$0.isEmpty }.joined(separator: " "))
                                    .frame(width: 150, alignment: .leading)
                            }
                            .foregroundStyle(r.io ? Color.teal : r.sync ? Color.primary : Color.secondary)
                            .id(i)
                        }
                    }
                }
                .onChange(of: model.trace.last?.cycle) { scroll.scrollTo(model.trace.count - 1, anchor: .bottom) }
            }
            .accessibilityIdentifier("dbg-trace")
            Text("Newest last; recorded only while this tab is open.").font(.caption).foregroundStyle(.secondary)
        }
    }
}
