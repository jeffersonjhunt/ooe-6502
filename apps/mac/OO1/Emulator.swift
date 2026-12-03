// Emulator.swift — the app's machine: the OO-1 1.0 kit, run a budget of cycles each display frame, as the
// web page runs it (apps/web/ui/src/port/wasm-port.ts).
//
// Each frame runs the clock's share of the time since the last (capped at 100 ms, so a stall doesn't try to
// catch up on minutes) in slices of 50,000 cycles: at Max until 10 ms of the frame are used; at a set clock
// until the budget is done or the machine has had four times what the rest of the frame took (at least
// 12 ms), so a Mac too slow for the clock runs the machine slower, not the window. The DS3231 is kept with
// this Mac's clock at every speed but Max. Then the new video frame goes to the screen, the samples to the
// speaker, and the serial line's text is drained (stage 1 has no terminal: the BIOS and OODOS draw on the
// video card).

import AppKit
import OOEKit
import QuartzCore
import SwiftUI

/// The speeds the page offers: three clocks, the machine's own, and as fast as this Mac can.
enum Speed: Hashable, CaseIterable, Identifiable {
    case mhz102, mhz179, mhz358, native, max

    var id: Self { self }

    /// The clock in Hz; nil for the machine's own (native) or flat out (max).
    var hz: UInt32? {
        switch self {
        case .mhz102: return 1_020_484
        case .mhz179: return 1_789_773
        case .mhz358: return 3_579_545
        case .native, .max: return nil
        }
    }

    var title: String {
        switch self {
        case .mhz102: return "1.02 MHz"
        case .mhz179: return "1.79 MHz"
        case .mhz358: return "3.58 MHz"
        case .native: return "Native"
        case .max: return "Max"
        }
    }
}

@MainActor
final class Emulator: ObservableObject {
    static let maxFrame = 0.1, maxSlice: UInt64 = 50_000, maxFrameBudget = 0.010, fixedFrameBudget = 0.012
    static let fixedFrameShare = 4.0, pageSmoothing = 16.0

    let machine = Machine()
    let speaker = Speaker()
    lazy var keyboard = UsbKeyboard { [machine] usage, down in machine.usbKey(usage, down: down) }

    @Published private(set) var powered = false
    @Published var speed: Speed = .native {
        didSet { applyClock() }
    }
    @Published private(set) var failure: String?
    @Published private(set) var sdName: String?
    @Published private(set) var sdBusy = false
    @Published private(set) var measuredHz = 0.0
    /// The newest video frame, for the screen.
    private(set) var frameImage: CGImage?
    /// Told when frameImage changes.
    var onFrame: ((CGImage) -> Void)?

    private var last = 0.0, ranUntil = 0.0, page = 0.0
    private var videoSeen: UInt64 = .max
    private var sdCommands: UInt64 = 0
    private var speedCycles: UInt64 = 0, speedTime = 0.0

    init() {
        guard let kit = Bundle.main.url(forResource: "backplane", withExtension: "machine", subdirectory: "1.0") else {
            failure = "The OO-1 1.0 kit is missing from the app (1.0/backplane.machine)."
            return
        }
        do {
            try machine.open(machine: kit)
            machine.setRtc()
            applyClock()
            powered = true
            speaker.start(machine: machine)
        } catch {
            failure = "Cannot open the OO-1: \(error)"
        }
        last = CACurrentMediaTime()
        ranUntil = last
    }

    var nativeMHz: String { String(format: "%.2f MHz", Double(machine.nativeHz) / 1e6) }

    private func applyClock() {
        switch speed {
        case .max: machine.setClock(hz: 0) // the cards keep native mode's time
        case .native: machine.setClock(hz: machine.nativeHz)
        default: machine.setClock(hz: speed.hz ?? 0)
        }
    }

    /// One display frame: run, then draw and play what it made.
    func frame() {
        guard machine.isOpen else { return }
        let now = CACurrentMediaTime()
        let wall = max(now - last, 0)
        let dt = min(wall, Self.maxFrame)
        last = now

        var ran: UInt64 = 0
        if powered {
            let fixed = machine.fixedHz // Apple II mode: the clock follows the mode
            let clock: UInt32? = fixed != 0 ? fixed : speed == .max ? nil : speed == .native ? machine.nativeHz : speed.hz
            let budget = clock.map { UInt64((Double($0) * dt).rounded()) } ?? .max
            let gap = min(max(now - ranUntil, 0), Self.maxFrame) // drawing, the window, the wait for vsync
            page = page == 0 ? gap : page + (gap - page) / Self.pageSmoothing
            let until = now + (clock == nil ? Self.maxFrameBudget : max(Self.fixedFrameBudget, Self.fixedFrameShare * page))
            while ran < budget {
                let why = machine.run(cycles: min(Self.maxSlice, budget - ran))
                let cycles = machine.lastCycles
                ran += cycles
                if why != .budget || cycles == 0 || CACurrentMediaTime() >= until { break }
            }
            // The DS3231 counts the CPU's time, so a slow frame leaves it behind: it catches up as the machine
            // runs. Max is meant to run ahead of it.
            if ran > 0 && clock != nil { machine.syncRtc() }
            _ = machine.takeOutput()
            speaker.feed(machine.takeAudio())
            showVideo()
            let commands = machine.sdCommands
            sdBusy = commands != sdCommands
            sdCommands = commands
        }
        ranUntil = CACurrentMediaTime()
        measure(ran, wall)
    }

    private func measure(_ cycles: UInt64, _ seconds: Double) {
        if cycles == 0 || seconds > 3 { // halted, off, or back from a stall: not the speed it runs at
            speedCycles = 0
            speedTime = 0
            return
        }
        speedCycles += cycles
        speedTime += seconds
        if speedTime >= 1 {
            measuredHz = Double(speedCycles) / speedTime
            speedCycles = 0
            speedTime = 0
        }
    }

    private static let colorSpace = CGColorSpace(name: CGColorSpace.sRGB)!

    /// A frame the card finished since the last one shown, copied out as a CGImage.
    private func showVideo() {
        let frames = machine.videoFrames
        guard frames != videoSeen else { return }
        videoSeen = frames
        let image = machine.withVideoFrame { px -> CGImage? in
            guard let data = CFDataCreate(nil, px.baseAddress, px.count), let provider = CGDataProvider(data: data) else {
                return nil
            }
            return CGImage(width: Machine.videoWidth, height: Machine.videoHeight, bitsPerComponent: 8, bitsPerPixel: 32,
                           bytesPerRow: Machine.videoWidth * 4, space: Self.colorSpace,
                           bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                           provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
        }
        if let image = image ?? nil {
            frameImage = image
            onFrame?(image)
        }
    }

    // MARK: the panel

    /// The power switch: off stops the machine; on is a cold start.
    func setPower(_ on: Bool) {
        guard on != powered, machine.isOpen else { return }
        keyboard.releaseAll()
        speaker.clear()
        if on {
            do {
                try machine.powerCycle()
                machine.setRtc()
                videoSeen = .max
                powered = true
            } catch {
                failure = "Power on failed: \(error)"
            }
        } else {
            powered = false
            measuredHz = 0
        }
    }

    /// START: a hard reset through the north bridge.
    func reset() {
        guard powered else { return }
        keyboard.releaseAll()
        machine.start()
    }

    // MARK: the SD card

    func insertSd(from url: URL) {
        do {
            let data = try Data(contentsOf: url)
            try machine.insertSd(data, name: url.lastPathComponent)
            sdName = url.lastPathComponent
        } catch {
            failure = "Cannot use \(url.lastPathComponent) as an SD card: \(error)"
        }
    }

    func ejectSd() {
        machine.ejectSd()
        sdName = nil
    }

    func dismissFailure() { failure = nil }
}
