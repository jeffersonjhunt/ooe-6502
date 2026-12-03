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

    // MARK: the video card

    public var hasVideo: Bool { ooe_has_video(m) }
    /// Frames the card has finished: a new one is ready when this moves.
    public var videoFrames: UInt64 { ooe_video_frames(m) }

    /// The last finished frame, 640 x 480 x RGBA, lent to `body` (the card's own buffer: don't keep it).
    public func withVideoFrame<R>(_ body: (UnsafeBufferPointer<UInt8>) throws -> R) rethrows -> R? {
        guard let p = ooe_video_frame(m) else { return nil }
        return try body(UnsafeBufferPointer(start: p, count: Self.videoWidth * Self.videoHeight * 4))
    }

    // MARK: the USB card

    public var hasUsb: Bool { ooe_has_usb(m) }
    /// A key by its HID usage, queued at the keyboard's pace.
    public func usbKey(_ usage: UInt8, down: Bool) { ooe_usb_key(m, usage, down) }
    public var usbQueued: UInt32 { ooe_usb_queued(m) }
    public func usbDropKeys() { ooe_usb_drop_keys(m) }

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
