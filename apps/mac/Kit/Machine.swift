// Machine.swift — OOEKit: one emulated machine, through the C API (components/capi/include/ooe_c.h) only.
//
// The Swift face of ooe_c.h, as the web page's port (apps/web/ui/src/port/wasm-port.ts) is the JavaScript
// face of its bindings: the same calls, the same meanings. A Machine is one thread's (the C API locks
// nothing): the app drives it from the main thread, and its sound leaves through a SampleQueue.

import Foundation
import OOECore

public enum MachineError: Error, CustomStringConvertible {
    case failed(String)
    public var description: String {
        switch self {
        case .failed(let why): return why
        }
    }
}

/// Why ooe_run() stopped.
public enum StopReason: Int32 {
    case budget = 0, halted = 1, stopped = 2
}

public final class Machine {
    private let m: OpaquePointer

    /// The C API this was built against, and the library's (reported, never checked).
    public static let headerVersion = "\(OOE_C_VERSION_MAJOR).\(OOE_C_VERSION_MINOR).\(OOE_C_VERSION_PATCH)"
    public static var libraryVersion: String { String(cString: ooe_version()) }

    /// The frame's default size, 640 x 480 (the OO-1's only one): its 4:3 is the window's shape. The frame's size now
    /// is `videoSize`.
    public static let videoWidth = Int(OOE_VIDEO_WIDTH)
    public static let videoHeight = Int(OOE_VIDEO_HEIGHT)

    public init() {
        guard let m = ooe_new() else { fatalError("out of memory") }
        self.m = m
    }

    deinit { ooe_free(m) }

    /// Build the machine from its file; `rom` and `symbols` replace its own (nil: the file's, found beside it).
    public func open(machine: URL, rom: URL? = nil, symbols: URL? = nil) throws {
        guard ooe_open(m, machine.path, rom?.path, symbols?.path) else { throw MachineError.failed(error) }
    }

    public var isOpen: Bool { ooe_is_open(m) }
    public var error: String { String(cString: ooe_error(m)) }

    @discardableResult
    public func run(cycles: UInt64) -> StopReason { StopReason(rawValue: Int32(ooe_run(m, cycles))) ?? .budget }
    public var lastCycles: UInt64 { ooe_last_cycles(m) }
    public var cycles: UInt64 { ooe_cycles(m) }
    public var halted: Bool { ooe_halted(m) }
    public var stopped: Bool { ooe_stopped(m) }

    /// Off and on: a cold start.
    public func powerCycle() throws {
        guard ooe_power_cycle(m) else { throw MachineError.failed(error) }
    }

    /// START: a hard reset through the north bridge (the page's Reset).
    public func start() { ooe_start(m) }

    // MARK: the clock

    /// The machine's own clock (its file's `clock cpu`).
    public var nativeHz: UInt32 { ooe_native_hz(m) }
    /// The clock Apple II mode fixes, or 0.
    public var fixedHz: UInt32 { ooe_fixed_hz(m) }
    /// The rate the caller runs the CPU at (0: flat out), so the cards keep real time.
    public func setClock(hz: UInt32) { ooe_set_clock(m, hz) }
    /// The speeds to offer, in the machine's order (C API 0.6.0): its file's `speeds` line, else 1.02 MHz, Native
    /// and Max. Empty while no machine is open.
    public var speeds: [Speed] {
        let n = ooe_speeds(m, nil, 0)
        var out = [UInt32](repeating: 0, count: n)
        let got = out.withUnsafeMutableBufferPointer { ooe_speeds(m, $0.baseAddress, n) }
        return out.prefix(Swift.min(n, got)).map(Speed.init(entry:))
    }

    // MARK: the serial line

    /// What the machine wrote since the last call: bytes, Latin-1 as a serial line's are.
    public func takeOutput() -> [UInt8] {
        var n = 0
        guard let p = ooe_take_output(m, &n), n > 0 else { return [] }
        return p.withMemoryRebound(to: UInt8.self, capacity: n) { Array(UnsafeBufferPointer(start: $0, count: n)) }
    }

    public func takeOutputText() -> String { String(decoding: takeOutput(), as: Unicode.ASCII.self) }

    public func send(_ bytes: [UInt8]) {
        bytes.withUnsafeBufferPointer { b in
            b.baseAddress?.withMemoryRebound(to: CChar.self, capacity: b.count) { ooe_send(m, $0, b.count) }
        }
    }

    public func send(_ text: String) { send(Array(text.utf8)) }

    /// A break on the line, after what was sent before it (C API 0.11.0): the COM1 window's Send Break, which OODOS
    /// 2.14 takes as Break for COM1's program (oodos issue 174).
    public func sendBreak() { ooe_send_break(m) }

    // MARK: the video card

    public var hasVideo: Bool { ooe_has_video(m) }
    /// Frames the card has finished: a new one is ready when this moves.
    public var videoFrames: UInt64 { ooe_video_frames(m) }

    /// The last finished frame's size (C API 0.8.0): 640 x 480, or the OO-2's card's screen mode's (800 x 600). It
    /// changes with the frame: read it with the frame.
    public var videoSize: (width: Int, height: Int) { (Int(ooe_video_width(m)), Int(ooe_video_height(m))) }

    /// The last finished frame, videoSize x RGBA, lent to `body` (the card's own buffer: don't keep it).
    public func withVideoFrame<R>(_ body: (UnsafeBufferPointer<UInt8>) throws -> R) rethrows -> R? {
        guard let p = ooe_video_frame(m) else { return nil }
        let size = videoSize
        return try body(UnsafeBufferPointer(start: p, count: size.width * size.height * 4))
    }

    // MARK: the USB card

    public var hasUsb: Bool { ooe_has_usb(m) }
    /// A key by its HID usage, queued at the keyboard's pace.
    public func usbKey(_ usage: UInt8, down: Bool) { ooe_usb_key(m, usage, down) }
    public var usbQueued: UInt32 { ooe_usb_queued(m) }
    public func usbDropKeys() { ooe_usb_drop_keys(m) }
    /// The card's own Caps Lock (C API 0.10.0): on from power-up on the OO-1's card and the OO-2's before firmware 1.2,
    /// off on firmware 1.2 (kit oo2/0.14 on), which keeps none; false without the card. The keyboard types a letter with
    /// Shift when the Mac's character's case differs from it.
    public var usbCapsLock: Bool { ooe_usb_caps_lock(m) }
    /// The keyboard's lights as they show (C API 0.5.0), nil without the card. On the OO-2's card with firmware 1.1 Caps
    /// Lock's is the card's Caps Lock, on from power-up; elsewhere the lights are the program's (LEDS) alone.
    public var usbLeds: UsbLeds? {
        let v = ooe_usb_leds(m)
        return v < 0 ? nil : UsbLeds(rawValue: UInt8(v & 0x07))
    }

    // MARK: the sound card

    /// Make sound at `rate` samples a second (0: none).
    public func setAudioRate(_ rate: UInt32) { ooe_set_audio_rate(m, rate) }

    /// What was made since the last call, left and right interleaved; at most `maxFrames` pairs.
    public func takeAudio(maxFrames: Int = 24_000) -> [Float] {
        var out = [Float](repeating: 0, count: 2 * maxFrames)
        let frames = out.withUnsafeMutableBufferPointer { ooe_take_audio(m, $0.baseAddress, maxFrames) }
        out.removeLast(2 * (maxFrames - frames))
        return out
    }

    public var soundRunning: Bool { ooe_sound_running(m) }

    // MARK: the SD card's slot

    public var hasSd: Bool { ooe_has_sd(m) }

    /// A card image (whole 512-byte sectors), held in memory; the old card goes first.
    public func insertSd(_ image: Data, name: String) throws {
        let ok = image.withUnsafeBytes { b in
            ooe_insert_sd(m, b.bindMemory(to: UInt8.self).baseAddress, b.count, name)
        }
        guard ok else { throw MachineError.failed(error) }
    }

    public func ejectSd() { ooe_eject_sd(m) }

    /// nil for an empty slot; else whether it was written to since it went in or was saved, and its switch.
    public var sdInfo: (changed: Bool, writeProtected: Bool)? {
        let v = ooe_sd_info(m)
        return v < 0 ? nil : (v & 1 != 0, v & 2 != 0)
    }

    public var sdSectors: UInt64 { ooe_sd_sectors(m) }

    /// The card's write-protect switch.
    public func setSdWriteProtect(_ on: Bool) { ooe_set_sd_write_protect(m, on) }

    /// A copy of the card, which counts as saved; nil for none.
    public func sdSave() -> Data? {
        var n = 0
        guard let p = ooe_sd_save(m, &n) else { return nil }
        return Data(bytes: p, count: n)
    }

    /// The commands the card has started: a light (one between two frames is activity).
    public var sdCommands: UInt64 { ooe_sd_commands(m) }

    // MARK: the Console card (the front panel) and the debugger

    public var hasCard: Bool { ooe_has_card(m) }
    /// The panel's HALT and S BUS CYCLE switches.
    public func setPanel(halt: Bool, busCycle: Bool) { ooe_set_panel(m, halt, busCycle) }
    /// The momentary keys: LOAD ADRS, EXAM, DEP and CONT.
    public func press(_ keys: PanelKeys) { ooe_press(m, UInt32(keys.rawValue)) }
    /// The card's SPI header (hw/design.md, "Console registers"; ConsoleCard's offsets).
    public func cardRead(_ offset: UInt8) -> UInt8 { ooe_card_read(m, offset) }
    public func cardWrite(_ offset: UInt8, _ data: UInt8) { ooe_card_write(m, offset, data) }

    public var registers: Registers {
        let r = ooe_regs(m)
        return Registers(pc: r.pc, a: r.a, x: r.x, y: r.y, s: r.s, p: r.p)
    }

    /// The /IRQ line: some device is asserting it (the panel's IRQ lamp).
    public var irq: Bool { ooe_irq(m) }

    /// A byte at a CPU address (through the windows), with no bus cycle.
    public func peek(_ addr: UInt16) -> UInt8 { ooe_peek(m, addr) }
    /// A byte at a physical address (A0-A23, the CPU card's view), with no bus cycle.
    public func peekPhysical(_ addr: UInt32) -> UInt8 { ooe_peek_physical(m, addr) }
    /// Where a CPU address goes on the backplane (A0-A23), through the windows as they are now.
    public func physical(_ addr: UInt16) -> UInt32 { ooe_physical(m, addr) }
    /// The cards' registers ($000-$FFF of the OO-1's I/O space), with no bus cycle. Not the OO-2's: its cards are
    /// at $F8xxxx (peekLong()), and the USB card's mouse is usbMouseMode's on either.
    public func peekIo(_ offset: UInt16) -> UInt8 { ooe_peek_io(m, offset) }
    /// A label's or hex text's CPU address, or nil.
    public func resolve(_ text: String) -> UInt16? {
        let v = ooe_resolve(m, text)
        return v < 0 ? nil : UInt16(v)
    }

    /// The instruction at `addr` as ca65 source (labels for operands at a label), and its length in bytes; nil
    /// for none (a 65816 machine).
    public func disassemble(_ addr: UInt16) -> (text: String, length: Int)? {
        var buffer = [CChar](repeating: 0, count: 96)
        let n = buffer.withUnsafeMutableBufferPointer { ooe_disassemble(m, addr, $0.baseAddress, $0.count) }
        guard n > 0 else { return nil }
        return (String(decoding: buffer.prefix { $0 != 0 }.map { UInt8(bitPattern: $0) }, as: UTF8.self), Int(n))
    }

    /// The label at a CPU address, or nil.
    public func symbol(at addr: UInt16) -> String? { ooe_symbol_at(m, addr).map { String(cString: $0) } }

    /// Record the bus's cycles in a ring of `depth` (off: none, and no cost).
    public func setTrace(_ on: Bool, depth: UInt32 = 1024) { ooe_set_trace(m, on, depth) }

    /// The ring's newest rows, oldest first.
    public func trace(max: Int) -> [TraceRow] {
        var rows = [ooe_trace_row](repeating: ooe_trace_row(), count: max)
        let n = rows.withUnsafeMutableBufferPointer { ooe_trace(m, $0.baseAddress, $0.count) }
        return rows.prefix(n).map {
            TraceRow(cycle: $0.cycle, physical: $0.physical, cpu: $0.cpu, data: $0.data, module: $0.module, flags: $0.flags)
        }
    }

    /// The same rows with the CPU address's bank (C API 0.5.0): a 65816's bank byte, a fetch's PBR; 0 on a 6502.
    public func traceLong(max: Int) -> [TraceRow] {
        var rows = [ooe_trace_row_long](repeating: ooe_trace_row_long(), count: max)
        let n = rows.withUnsafeMutableBufferPointer { ooe_trace_long(m, $0.baseAddress, $0.count) }
        return rows.prefix(n).map {
            TraceRow(cycle: $0.cycle, physical: $0.physical, cpu: $0.cpu, data: $0.data, module: $0.module, flags: $0.flags,
                     bank: $0.bank)
        }
    }

    // MARK: the 65816 (the OO-2's; C API 0.4.0)

    /// The machine's CPU, its file's `cpu` line: "nmos6502", "w65c02s" or "w65c816s" ("" when not open).
    public var cpu: String { String(cString: ooe_cpu(m)) }
    /// A 65816 machine (the OO-2): its registers, memory and disassembly are the long calls'.
    public var is65816: Bool { cpu == "w65c816s" }

    public var registers816: Registers816 {
        let r = ooe_regs816(m)
        return Registers816(pc: r.pc, c: r.c, x: r.x, y: r.y, s: r.s, d: r.d, dbr: r.dbr, pbr: r.pbr, p: r.p, e: r.e)
    }

    // MARK: the dual-816 card's CPU 1 (C API 0.12.0, 0.13.0; ooe-6502 issues 113, 114)

    /// The CPU 1 switch: for the next open(), and the open machine's next powerCycle(). Off by default.
    public func setCpu1(_ on: Bool) { ooe_set_cpu1(m, on) }
    /// The machine file has CPU 1's line (fitted or not).
    public var cpu1Socket: Bool { ooe_cpu1_socket(m) }
    /// CPU 1 is fitted (the switch on when the machine was built).
    public var cpu1Fitted: Bool { ooe_cpu1_fitted(m) }
    /// CPU 1 is out of reset (RUN1).
    public var cpu1Started: Bool { ooe_cpu1_started(m) }
    /// CPU `cpu`'s registers: 0 registers816's, 1 CPU 1's (at the defaults without one).
    public func registers816(cpu: Int) -> Registers816 {
        let r = ooe_regs816_cpu(m, UInt32(cpu & 1))
        return Registers816(pc: r.pc, c: r.c, x: r.x, y: r.y, s: r.s, d: r.d, dbr: r.dbr, pbr: r.pbr, p: r.p, e: r.e)
    }
    /// CPU `cpu`'s own cycle count: 0 cycles's, 1 CPU 1's (0 without one).
    public func cycles(cpu: Int) -> UInt64 { ooe_cycles_cpu(m, UInt32(cpu & 1)) }
    /// What CPU `cpu` is doing.
    public func cpuState(_ cpu: Int) -> CpuState { CpuState(rawValue: Int32(ooe_cpu_state(m, UInt32(cpu & 1)))) ?? .held }
    /// The debugger's step of CPU `cpu`: with the panel halted, CONT's instructions until that CPU has made one.
    @discardableResult
    public func stepCpu(_ cpu: Int) -> StopReason { StopReason(rawValue: Int32(ooe_step_cpu(m, UInt32(cpu & 1)))) ?? .budget }

    // MARK: the emulator's own fetch breakpoints (C API 0.14.0; ooe-6502 issue 127)

    /// One at a 24-bit PBR:PC, asked before each instruction of either CPU: a match halts the Console card
    /// there as its own compare does (STATUS's hit, LADDR, LSTAT), where the card's compare can't see the fetch (kit
    /// oo2/0.16's north bridge revision 6 with MONSEL 0, as on the real card). False on the OO-1 or with no card.
    @discardableResult
    public func addBreakpoint(_ addr: UInt32) -> Bool { ooe_add_breakpoint(m, addr & 0xFF_FFFF) }
    @discardableResult
    public func removeBreakpoint(_ addr: UInt32) -> Bool { ooe_remove_breakpoint(m, addr & 0xFF_FFFF) }
    public func clearBreakpoints() { ooe_clear_breakpoints(m) }
    /// Halted at one of them: the CPU that fetched there and its PBR:PC; nil if not.
    public var breakpointHit: (cpu: Int, addr: UInt32)? {
        var a: UInt32 = 0
        let cpu = ooe_breakpoint_hit(m, &a)
        return cpu < 0 ? nil : (Int(cpu), a)
    }

    /// A byte at a 24-bit address as the CPU would read it now, with no bus cycle.
    public func peekLong(_ addr: UInt32) -> UInt8 { ooe_peek_long(m, addr & 0xFF_FFFF) }

    /// The 65816 instruction at `addr` (A0-A23) at the widths given, as ca65 source, and its length; nil for none.
    public func disassembleLong(_ addr: UInt32, m8: Bool, x8: Bool) -> (text: String, length: Int)? {
        var buffer = [CChar](repeating: 0, count: 96)
        let n = buffer.withUnsafeMutableBufferPointer { ooe_disassemble_long(m, addr, m8, x8, $0.baseAddress, $0.count) }
        guard n > 0 else { return nil }
        return (String(decoding: buffer.prefix { $0 != 0 }.map { UInt8(bitPattern: $0) }, as: UTF8.self), Int(n))
    }

    /// The label at a 24-bit address, or nil.
    public func symbol(atLong addr: UInt32) -> String? { ooe_symbol_at_long(m, addr).map { String(cString: $0) } }

    /// "FF1234", "$FF1234", "FF:1234" or a label, as a 24-bit address; nil if it is none.
    public func resolveLong(_ text: String) -> UInt32? {
        let v = ooe_resolve_long(m, text)
        return v < 0 ? nil : UInt32(v)
    }

    // MARK: the front panel's lamps and switches

    /// The panel's lamps, each 0-1 (A0-A19, D0-D7, then SYNC, RWB, VPB, RDY): their duty since the last call;
    /// nil without a Console card.
    public func lights() -> [Float]? {
        var out = [Float](repeating: 0, count: Int(OOE_LIGHTS))
        let n = out.withUnsafeMutableBufferPointer { ooe_lights(m, $0.baseAddress) }
        return n == 0 ? nil : out
    }

    /// The panel's 37 lamps (C API 0.5.0): lights()'s 32, then A20-A23, then TOPRAM. The OO-2's Console card
    /// (revision 2) has the last five; on the OO-1's they are 0. nil without a Console card.
    public func lights816() -> [Float]? {
        var out = [Float](repeating: 0, count: Int(OOE_LIGHTS_816))
        let n = out.withUnsafeMutableBufferPointer { ooe_lights816(m, $0.baseAddress) }
        return n == 0 ? nil : out
    }

    /// The lamps lit or dark (the panel's LAMPS switch): dark, the card counts nothing.
    public func setLights(_ on: Bool) { ooe_set_lights(m, on) }
    /// The panel's twenty switches (SWR, bits 0-19).
    public func setSwitches(_ swr: UInt32) { ooe_set_switches(m, swr) }
    /// The keyswitch's LOCK: the panel's switches and keys do nothing.
    public func setLock(_ locked: Bool) { ooe_set_lock(m, locked) }

    // MARK: the USB mouse and the joysticks

    /// The mouse at a point in the card's own space (MAXX, MAXY: usbMouseLimits).
    public func usbMouseTo(x: Int32, y: Int32) { ooe_usb_mouse_to(m, x, y) }
    public func usbMouseMove(dx: Int32, dy: Int32) { ooe_usb_mouse_move(m, dx, dy) }
    /// Bit 0 left, 1 right, 2 middle.
    public func usbMouseButtons(_ buttons: UInt8) { ooe_usb_mouse_buttons(m, buttons) }
    public func usbMouseWheel(_ steps: Int32) { ooe_usb_mouse_wheel(m, steps) }
    /// The mouse as the program has set the USB card (C API 0.7.0), read from the card itself on any machine (the
    /// OO-1's at $C580, the OO-2's at $F8B000): MCTRL bit 0, and MAXX and MAXY. Without the card, relative and 0 x 0.
    public var usbMouseMode: (absolute: Bool, maxX: Int, maxY: Int) {
        var absolute = false
        var maxX: UInt16 = 0, maxY: UInt16 = 0
        _ = ooe_usb_mouse_mode(m, &absolute, &maxX, &maxY)
        return (absolute, Int(maxX), Int(maxY))
    }
    /// The USB card's MCTRL bit 0: a program draws its pointer from the absolute position.
    public var usbMouseAbsolute: Bool { usbMouseMode.absolute }
    /// MAXX and MAXY, the absolute position's limits.
    public var usbMouseLimits: (x: Int, y: Int) {
        let mode = usbMouseMode
        return (mode.maxX, mode.maxY)
    }
    /// The mouse at a point on the picture, a frame `size` pixels big (640 x 480, or the card's mode's: the OO-2's
    /// 800 x 600), clamped to it: in absolute mode scaled to the card's limits, so every pixel of the frame is reached.
    /// @return the point given the card, in its units
    @discardableResult
    public func usbMouseAt(pictureX x: Int, y: Int, size: (width: Int, height: Int) = (640, 480)) -> (x: Int, y: Int) {
        let w = max(size.width, 1), h = max(size.height, 1)
        var px = max(0, min(w - 1, x)), py = max(0, min(h - 1, y))
        let mode = usbMouseMode
        if mode.absolute {
            px = px * (mode.maxX + 1) / w
            py = py * (mode.maxY + 1) / h
        }
        usbMouseTo(x: Int32(px), y: Int32(py))
        return (px, py)
    }
    /// The program draws its own pointer (the USB card's absolute mode, outside Apple II mode): the host's is hidden
    /// over the picture.
    public var programDrawsPointer: Bool { !appleMode && hasUsb && usbMouseAbsolute }

    public var hasJoysticks: Bool { ooe_has_joysticks(m) }
    /// Stick n (0 or 1): what is pressed (StickBits), held through power cycles until the next call.
    public func setJoystick(_ n: Int, _ bits: StickBits) { ooe_set_joystick(m, UInt32(n & 1), bits.rawValue & 0x1F) }
    public func joystick(_ n: Int) -> StickBits { StickBits(rawValue: ooe_joystick(m, UInt32(n & 1))) }

    /// The USB card has gamepads (the OO-2's).
    public var hasPads: Bool { ooe_has_pads(m) }
    /// Gamepad n (0-3): what is pressed, plugged in by that number if it isn't; held through power cycles.
    public func setPad(_ n: Int, _ bits: PadBits) { ooe_set_pad(m, UInt32(n & 3), bits.rawValue & 0xFFF) }
    public func unplugPad(_ n: Int) { ooe_unplug_pad(m, UInt32(n & 3)) }
    public func pad(_ n: Int) -> PadBits { PadBits(rawValue: ooe_pad(m, UInt32(n & 3))) }

    // MARK: Apple II mode: the cartridge and the Disk II

    /// The owner's IIe ROM (16 KB), its character ROM and the Disk II's two PROMs, as files; nil leaves one out
    /// (all nil: taken out). A power cycle.
    public func loadCartridge(rom: URL?, chars: URL?, boot: URL?, sequencer: URL?) throws {
        guard ooe_load_cartridge(m, rom?.path, chars?.path, boot?.path, sequencer?.path) else {
            throw MachineError.failed(error)
        }
    }

    public var appleMode: Bool { ooe_apple_mode(m) }
    /// The IIe's soft switches (OOE_APPLE_*), or nil without the bridge.
    public var appleSwitches: UInt32? {
        let v = ooe_apple_switches(m)
        return v < 0 ? nil : UInt32(v)
    }

    /// A .woz, .dsk, .do or .po file's bytes into drive 0 or 1.
    public func insertDisk(_ drive: Int, _ bytes: Data, name: String) throws {
        let ok = bytes.withUnsafeBytes { b in
            ooe_insert_disk(m, UInt32(drive & 1), b.bindMemory(to: UInt8.self).baseAddress, b.count, name)
        }
        guard ok else { throw MachineError.failed(error) }
    }

    public func ejectDisk(_ drive: Int) { ooe_eject_disk(m, UInt32(drive & 1)) }

    /// nil for an empty drive; else whether it was written to, its notch, and its format.
    public func diskInfo(_ drive: Int) -> DiskInfo? {
        let v = ooe_disk_info(m, UInt32(drive & 1))
        guard v >= 0 else { return nil }
        return DiskInfo(changed: v & 1 != 0, writeProtected: v & 2 != 0, format: DiskFormat(rawValue: (v >> 4) & 3) ?? .woz)
    }

    public func diskWrites(_ drive: Int) -> UInt64 { ooe_disk_writes(m, UInt32(drive & 1)) }

    /// The disk as `format` ("woz", "dsk" or "po").
    public func saveDisk(_ drive: Int, format: String) throws -> Data {
        var n = 0
        guard let p = ooe_save_disk(m, UInt32(drive & 1), format, &n) else { throw MachineError.failed(error) }
        return Data(bytes: p, count: n)
    }

    public func setDiskWriteProtect(_ drive: Int, _ on: Bool) { ooe_set_write_protect(m, UInt32(drive & 1), on) }
    /// The card's state: bit 0 the motor on (nil without the card).
    public var diskStatus: Int32? {
        let v = ooe_disk_status(m)
        return v < 0 ? nil : v
    }

    // MARK: the real-time clock

    /// Set the DS3231 from this Mac's clock, as the owner would set it.
    public func setRtc(_ date: Date = Date()) { ooe_set_rtc(m, Self.wallClock(date)) }
    /// Keep it with this Mac's clock.
    public func syncRtc(_ date: Date = Date()) { ooe_sync_rtc(m, Self.wallClock(date)) }

    /// Milliseconds since 1970 on the local wall clock (wasm-port.ts's wallClock).
    public static func wallClock(_ date: Date) -> Double {
        (date.timeIntervalSince1970 + Double(TimeZone.current.secondsFromGMT(for: date))) * 1000
    }
}

/// The 6502's registers.
public struct Registers: Equatable, Sendable {
    public var pc: UInt16
    public var a, x, y, s, p: UInt8
}

/// A 65816's registers: `pc` is A0-A23 (PBR in bits 16-23).
public struct Registers816: Equatable, Sendable {
    public var pc: UInt32
    public var c, x, y, s, d: UInt16
    public var dbr, pbr, p: UInt8
    /// Emulation mode.
    public var e: Bool
    /// The accumulator and memory are 8 bits (M, or emulation mode).
    public var m8: Bool { e || p & 0x20 != 0 }
    /// The index registers are 8 bits (X, or emulation mode).
    public var x8: Bool { e || p & 0x10 != 0 }
}

/// What a CPU is doing (ooe_cpu_state()): running, in WAI, stopped (STP), or held in reset (CPU 1 not started).
public enum CpuState: Int32, Sendable {
    case running = 0, waiting = 1, stopped = 2, held = 3
}

/// One bus cycle of the trace ring (docs/BUS_TRACE.md's terms).
public struct TraceRow: Equatable, Sendable {
    public var cycle: UInt64
    public var physical: UInt32
    public var cpu: UInt16
    public var data: UInt8
    public var module: UInt8
    public var flags: UInt8
    /// A16-A23 of the CPU's address (traceLong()): a 65816's bank byte; 0 on a 6502, and from trace().
    public var bank: UInt8 = 0
    /// The CPU's address with its bank, A0-A23 (bank:cpu).
    public var cpuLong: UInt32 { UInt32(bank) << 16 | UInt32(cpu) }
    public var write: Bool { flags & 1 != 0 }
    public var sync: Bool { flags & 2 != 0 }
    public var vpb: Bool { flags & 4 != 0 }
    /// The dual-816 card's CPU that made the cycle (C API 0.13.0's OOE_TRACE_CPU1): 0 or 1.
    public var cpuNo: Int { flags & 0x40 != 0 ? 1 : 0 }
    /// A cycle in the I/O hole ($C000-$C7FF), where `module` names the card.
    public var io: Bool { cpu >= 0xC000 && cpu < 0xC800 }
}

/// The Console card's momentary keys (OOE_KEY_*).
public struct PanelKeys: OptionSet, Sendable {
    public let rawValue: UInt8
    public init(rawValue: UInt8) { self.rawValue = rawValue }
    public static let load = PanelKeys(rawValue: 1)
    public static let exam = PanelKeys(rawValue: 2)
    public static let dep = PanelKeys(rawValue: 4)
    public static let cont = PanelKeys(rawValue: 8)
}

/// The USB keyboard's lights (OOE_USB_LED_*).
public struct UsbLeds: OptionSet, Sendable {
    public let rawValue: UInt8
    public init(rawValue: UInt8) { self.rawValue = rawValue }
    public static let num = UsbLeds(rawValue: 1)
    public static let caps = UsbLeds(rawValue: 2)
    public static let scroll = UsbLeds(rawValue: 4)
}

/// A joystick's switches (the page's STICK).
public struct StickBits: OptionSet, Sendable, Hashable {
    public let rawValue: UInt8
    public init(rawValue: UInt8) { self.rawValue = rawValue }
    public static let up = StickBits(rawValue: 0x01)
    public static let down = StickBits(rawValue: 0x02)
    public static let left = StickBits(rawValue: 0x04)
    public static let right = StickBits(rawValue: 0x08)
    public static let fire = StickBits(rawValue: 0x10)
}

/// A gamepad's buttons on the OO-2's USB card (the page's PAD): PAD0-PAD3's bits.
public struct PadBits: OptionSet, Sendable, Hashable {
    public let rawValue: UInt16
    public init(rawValue: UInt16) { self.rawValue = rawValue }
    public static let up = PadBits(rawValue: 0x001)
    public static let down = PadBits(rawValue: 0x002)
    public static let left = PadBits(rawValue: 0x004)
    public static let right = PadBits(rawValue: 0x008)
    public static let a = PadBits(rawValue: 0x010)
    public static let b = PadBits(rawValue: 0x020)
    public static let x = PadBits(rawValue: 0x040)
    public static let y = PadBits(rawValue: 0x080)
    public static let l = PadBits(rawValue: 0x100)
    public static let r = PadBits(rawValue: 0x200)
    public static let select = PadBits(rawValue: 0x400)
    public static let start = PadBits(rawValue: 0x800)
    /// A stick's directions, the same four bits.
    public init(directions: StickBits) { self.init(rawValue: UInt16(directions.rawValue & 0x0F)) }
}

public enum DiskFormat: Int32, Sendable {
    case woz = 0, dos = 1, prodos = 2
    /// The extension a disk keeps when saved in its own format.
    public var saveFormat: String {
        switch self {
        case .woz: return "woz"
        case .dos: return "dsk"
        case .prodos: return "po"
        }
    }
}

public struct DiskInfo: Equatable, Sendable {
    public var changed: Bool
    public var writeProtected: Bool
    public var format: DiskFormat
}
