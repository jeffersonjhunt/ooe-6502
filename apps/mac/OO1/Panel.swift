// Panel.swift — the front panel (Machine ▸ Front Panel, ⇧⌘F): the web page's (apps/web/ui/src/panel/panel.ts and
// ui/panel-state.ts), the Console card's lamps and switches, for a machine that has the card (the OO-1, and the OO-2 since M5:
// its revision 2's SWR and lamps are 24 bits, of which the panel shows A0-A19, as ooe_lights() gives them).
//
// Lamps: A0-A19 (the physical address, after the north bridge) and D0-D7, each glowing with the share of bus cycles
// its line was high since the last frame (the card counts them while the lamps are on: while this window is open),
// and frozen on the latched cycle when halted; POWER, RUN, HALT, SYNC, RWB, VPB, RDY, BE (dark: not modelled), IRQ
// and AMODE (Apple II mode). Switches: the 20-bit switch register in hex digits of four, orange and gold; LOAD
// ADRS, EXAM, DEP, CONT and START momentary; HALT/ENABLE and S INST/S BUS CYCLE stay where they are put; the
// keyswitch turns OFF (the power), RUN and LOCK (the panel's switches and keys do nothing). The readouts: SWR, and
// the latched ADDR and DATA when halted.
//
// The switches are the Emulator's (PanelSwitches), so the debugger's Run, Halt and Step move the same HALT switch
// the panel shows, as the page's toolbar does. The lamps are read once a frame by the frame loop into PanelLamps,
// an object of their own, so only this window redraws sixty times a second.

import OOEKit
import SwiftUI

/// The panel's switches as they are set: kept by the Emulator, sent to the card as they move.
struct PanelSwitches: Equatable {
    var halt = false
    var busCycle = false
    /// The switch register, A0-A19.
    var swr: UInt32 = 0
    var locked = false
}

/// The lamps' brightness, read each frame while the panel shows.
@MainActor
final class PanelLamps: ObservableObject {
    /// A0-A19, D0-D7, then SYNC, RWB, VPB, RDY (ooe_lights), each 0-1; nil: none (off, or no card).
    @Published private(set) var lights: [Float]?
    @Published private(set) var irq = false
    /// The panel's window is open: the card counts the lamps, and the frame loop reads them.
    private(set) var wanted = false

    func want(_ on: Bool, machine: Machine) {
        wanted = on
        machine.setLights(on)
        if !on { lights = nil }
    }

    func update(_ machine: Machine, powered: Bool) {
        guard wanted else { return }
        let l = powered ? machine.lights() : nil
        if l != lights { lights = l }
        let i = powered && machine.irq
        if i != irq { irq = i }
    }
}

/// Lamp brightness from duty: incandescent, so a line high a little still glows a little (the page's glow()).
func glow(_ duty: Float) -> Double {
    duty <= 0 ? 0 : min(1, 0.12 + 0.88 * pow(Double(duty), 0.6))
}

extension Emulator {
    /// Move the panel's switches; the keyswitch is setKey(). Only at RUN, as on the machine.
    func setPanelSwitches(_ change: (inout PanelSwitches) -> Void) {
        guard !panel.locked else { return }
        var next = panel
        change(&next)
        next.swr &= 0xF_FFFF
        if next.halt != panel.halt || next.busCycle != panel.busCycle {
            machine.setPanel(halt: next.halt, busCycle: next.busCycle)
        }
        if next.swr != panel.swr { machine.setSwitches(next.swr) }
        panel = next
    }

    /// The keyswitch: OFF is the power off, RUN, LOCK the card's LOCK.
    func setKey(_ key: KeyPosition) {
        if key == .off {
            if panel.locked { machine.setLock(false) }
            panel.locked = false
            setPower(false)
            return
        }
        if !powered { setPower(true) }
        panel.locked = key == .lock
        machine.setLock(panel.locked)
    }

    var keyPosition: KeyPosition { !powered ? .off : panel.locked ? .lock : .run }

    /// The momentary keys, at RUN only.
    func pressPanel(_ keys: PanelKeys) {
        guard powered, !panel.locked else { return }
        machine.press(keys)
    }

    /// The debugger's Run, Halt and Step on the panel (PanelControl's moves), the switches shown as they go.
    func panelRun() {
        guard !panel.locked else { return }
        setPanelSwitches { $0.halt = false; $0.busCycle = false }
        machine.press(.cont)
    }

    func panelHalt() { setPanelSwitches { $0.halt = true } }

    func panelStep() {
        guard !panel.locked else { return }
        setPanelSwitches { $0.halt = true; $0.busCycle = false }
        machine.press(.cont)
    }

    /// After a power cycle or a new machine: the card told where the switches are.
    func applyPanel() {
        guard machine.hasCard else { return }
        machine.setPanel(halt: panel.halt, busCycle: panel.busCycle)
        machine.setSwitches(panel.swr)
        machine.setLock(panel.locked)
        machine.setLights(lamps.wanted)
    }
}

enum KeyPosition: String, CaseIterable, Identifiable {
    case off = "OFF", run = "RUN", lock = "LOCK"
    var id: Self { self }
}

struct PanelWindow: View {
    @ObservedObject var emulator: Emulator
    @ObservedObject private var lamps: PanelLamps

    init(emulator: Emulator) {
        self.emulator = emulator
        lamps = emulator.lamps
    }

    private static let orange = Color(red: 0.93, green: 0.45, blue: 0.12)
    private static let gold = Color(red: 0.86, green: 0.70, blue: 0.22)
    private static let lampColor = Color(red: 1.0, green: 0.62, blue: 0.25)

    private var halted: Bool { emulator.powered && emulator.halted }

    var body: some View {
        Group {
            if emulator.hasPanel {
                panel
            } else {
                Text("This machine has no Console card, so no front panel.")
                    .foregroundStyle(.secondary)
                    .padding(24)
            }
        }
        .navigationTitle("Front Panel")
        .onAppear { emulator.lamps.want(true, machine: emulator.machine) }
        .onDisappear { emulator.lamps.want(false, machine: emulator.machine) }
    }

    private var panel: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack(alignment: .top, spacing: 18) {
                VStack(alignment: .leading, spacing: 6) {
                    bits(20) { bit in lamp(lamps.lights.map { glow($0[bit]) } ?? 0, "A\(bit)") }
                    Text("ADDRESS").font(.caption2).foregroundStyle(.secondary)
                    HStack(spacing: 0) {
                        Spacer().frame(width: groupWidth * 3)
                        bits(8) { bit in lamp(lamps.lights.map { glow($0[20 + bit]) } ?? 0, "D\(bit)") }
                    }
                    HStack(spacing: 0) {
                        Spacer().frame(width: groupWidth * 3)
                        Text("DATA").font(.caption2).foregroundStyle(.secondary)
                    }
                }
                statusLamps
            }
            Divider()
            HStack(alignment: .top, spacing: 18) {
                VStack(alignment: .leading, spacing: 6) {
                    bits(20) { bit in
                        let on = (emulator.panel.swr >> UInt32(bit)) & 1 == 1
                        paddle(on, color: ((19 - bit) >> 2) % 2 == 1 ? Self.gold : Self.orange, id: "swr-\(bit)") {
                            emulator.setPanelSwitches { $0.swr ^= 1 << UInt32(bit) }
                        }
                    }
                    Text("SWITCH REGISTER · LOAD ADRS · DEP DATA (7-0)").font(.caption2).foregroundStyle(.secondary)
                }
                HStack(alignment: .top, spacing: 10) {
                    key("LOAD\nADRS", "panel-load") { emulator.pressPanel(.load) }
                    key("EXAM", "panel-exam") { emulator.pressPanel(.exam) }
                    key("DEP", "panel-dep") { emulator.pressPanel(.dep) }
                    key("CONT", "panel-cont") { emulator.pressPanel(.cont) }
                    toggle("ENABLE\nHALT", up: !emulator.panel.halt, id: "panel-halt") {
                        emulator.setPanelSwitches { $0.halt.toggle() }
                    }
                    toggle("S INST\nS BUS", up: !emulator.panel.busCycle, id: "panel-step") {
                        emulator.setPanelSwitches { $0.busCycle.toggle() }
                    }
                    key("START", "panel-start") { emulator.reset() }
                }
            }
            HStack(spacing: 18) {
                Picker("Key", selection: Binding(get: { emulator.keyPosition }, set: { emulator.setKey($0) })) {
                    ForEach(KeyPosition.allCases) { Text($0.rawValue).tag($0) }
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .frame(width: 180)
                .accessibilityIdentifier("panel-key")
                readout("SWR", hex(emulator.panel.swr, 5), id: "panel-readout-swr")
                readout("ADDR", latched.map { hex($0.addr, 5) } ?? (emulator.powered ? "-----" : ""), id: "panel-readout-addr")
                readout("DATA", latched.map { hex($0.data, 2) } ?? (emulator.powered ? "--" : ""), id: "panel-readout-data")
            }
        }
        .padding(16)
        .font(.system(.body, design: .monospaced))
        .background(Color(white: 0.12))
        .environment(\.colorScheme, .dark)
    }

    /// Halted, the lamps are the latched cycle (or what EXAM or DEP touched): read out.
    private var latched: (addr: UInt32, data: UInt8)? {
        guard halted, let l = lamps.lights else { return nil }
        var a: UInt32 = 0, d: UInt8 = 0
        for bit in 0..<20 where l[bit] > 0.5 { a |= 1 << UInt32(bit) }
        for bit in 0..<8 where l[20 + bit] > 0.5 { d |= 1 << UInt8(bit) }
        return (a, d)
    }

    private var statusLamps: some View {
        let l = lamps.lights
        let running = emulator.powered && !emulator.halted && !emulator.machine.stopped
        let values: [(String, Double)] = [
            ("POWER", emulator.powered ? 1 : 0), ("RUN", running ? 1 : 0), ("HALT", halted ? 1 : 0),
            ("SYNC", l.map { glow($0[28]) } ?? 0), ("RWB", l.map { glow($0[29]) } ?? 0),
            ("VPB", l.map { glow($0[30]) } ?? 0), ("RDY", l.map { glow($0[31]) } ?? 0), ("BE", 0),
            ("IRQ", lamps.irq ? 1 : 0), ("AMODE", emulator.powered && emulator.appleMode ? 1 : 0),
        ]
        return Grid(horizontalSpacing: 8, verticalSpacing: 4) {
            ForEach(0..<2, id: \.self) { row in
                GridRow {
                    ForEach(0..<5, id: \.self) { c in
                        Text(values[row * 5 + c].0).font(.system(size: 9, weight: .semibold)).foregroundStyle(.secondary)
                    }
                }
                GridRow {
                    ForEach(0..<5, id: \.self) { c in lamp(values[row * 5 + c].1, values[row * 5 + c].0) }
                }
            }
        }
    }

    private let cell: CGFloat = 20, gap: CGFloat = 8
    private var groupWidth: CGFloat { 4 * cell + gap }

    /// `count` bits, highest first, in groups of four (hex digits) with their numbers above.
    private func bits<V: View>(_ count: Int, @ViewBuilder _ content: @escaping (Int) -> V) -> some View {
        HStack(spacing: gap) {
            ForEach(0..<(count / 4), id: \.self) { g in
                HStack(spacing: 0) {
                    ForEach(0..<4, id: \.self) { i in
                        let bit = count - 1 - (g * 4 + i)
                        VStack(spacing: 2) {
                            Text("\(bit)").font(.system(size: 8)).foregroundStyle(.secondary)
                            content(bit)
                        }
                        .frame(width: cell)
                    }
                }
                .padding(.vertical, 2)
                .background(g % 2 == 0 ? Color.white.opacity(0.04) : Color.clear)
            }
        }
    }

    private func lamp(_ b: Double, _ name: String) -> some View {
        Circle()
            .fill(Self.lampColor.opacity(0.08 + 0.92 * b))
            .overlay(Circle().stroke(Color.black.opacity(0.6), lineWidth: 1))
            .shadow(color: Self.lampColor.opacity(b * 0.8), radius: 4 * b)
            .frame(width: 12, height: 12)
            .accessibilityElement()
            .accessibilityIdentifier("lamp-\(name)")
            .accessibilityLabel("\(name) \(b > 0.5 ? "on" : b > 0 ? "glowing" : "off")")
    }

    private func paddle(_ up: Bool, color: Color, id: String, _ action: @escaping () -> Void) -> some View {
        Button(action: action) {
            RoundedRectangle(cornerRadius: 3)
                .fill(color)
                .frame(width: 12, height: 22)
                .offset(y: up ? -3 : 3)
                .opacity(up ? 1 : 0.7)
        }
        .buttonStyle(.plain)
        .accessibilityIdentifier(id)
        .accessibilityValue(up ? "up" : "down")
    }

    private func key(_ title: String, _ id: String, _ action: @escaping () -> Void) -> some View {
        VStack(spacing: 4) {
            Text(title).font(.system(size: 9, weight: .semibold)).multilineTextAlignment(.center).frame(height: 24)
            Button(action: action) {
                RoundedRectangle(cornerRadius: 3).fill(Color(white: 0.85)).frame(width: 14, height: 22)
            }
            .buttonStyle(.plain)
            .accessibilityIdentifier(id)
        }
    }

    private func toggle(_ title: String, up: Bool, id: String, _ action: @escaping () -> Void) -> some View {
        VStack(spacing: 4) {
            Text(title).font(.system(size: 9, weight: .semibold)).multilineTextAlignment(.center).frame(height: 24)
            paddle(up, color: Color(white: 0.85), id: id, action)
        }
    }

    private func readout(_ name: String, _ value: String, id: String) -> some View {
        HStack(spacing: 4) {
            Text(name).foregroundStyle(.secondary)
            Text(value).accessibilityIdentifier(id).accessibilityValue(value)
        }
    }
}
