// Emulator.swift — the app's machine: the OO-2 0.16 kit by default, or the OO-1 1.0 kit or a machine file
// (Machines.swift), run a budget of cycles each display frame, as the web page runs it (apps/web/ui/src/port/
// wasm-port.ts).
//
// Each frame runs the clock's share of the time since the last (capped at 100 ms, so a stall doesn't try to
// catch up on minutes) in slices of 50,000 cycles: at Max until 10 ms of the frame are used; at a set clock
// until the budget is done or the machine has had four times what the rest of the frame took (at least
// 12 ms), so a Mac too slow for the clock runs the machine slower, not the window. The DS3231 is kept with
// this Mac's clock at every speed but Max. Then the new video frame goes to the screen, the samples to the
// speaker, the serial line's output (COM1) to the terminal (OOEKit's Terminal, shown in the COM1 Terminal window:
// TerminalView.swift; an xterm on a 65816 machine, its answers to OODOS's questions sent back on COM1), and a
// changed SD card is written back to its file once the card has been quiet (OOEKit's SdFile, which says when). On a
// 65816 machine OODOS's debug lines (2.14's debug channel) are taken out of COM1's bytes first, to the Debug window
// (DebugView.swift), each stamped with the machine's frame, its cycles in 60ths of a second (never the clock's).
//
// The SD card's file is also written when the card comes out, when the power goes off and when the app quits
// (AppDelegate). A write that fails says so in an alert; the card stays changed, so the next save tries again.
// The Disk II's disks are written back to their files at the same moments (AppleII.swift, OOEKit's DiskFile).
//
// A machine without a Console card has no HALT switch: the debugger's Halt pauses the frame loop instead
// (`paused`), and Step runs one instruction (a budget of one cycle). The OO-2 has one (revision 2), and its HALT
// switch is used as the OO-1's. The debugger's breakpoints are written to any Console card: the OO-1's a 20-bit list
// resolved through its windows, the OO-2's a 24-bit one (OOEKit's Breakpoints, `wide`); each kept on its own
// (BreakpointStore), so switching machines brings each its own list back.
//
// The OO-2 opens with the latest OODOS's card (docs/plans/oo2-mac.md, M7 and "The latest OODOS"), kept in the
// support folder's Cards/ (OOEKit's OO2Card.latest). While the machine waits at its first cycle, so the power-on
// boots what goes in, the app reads the pointer (oo-2/oodos/latest.json on the assets site; OOE_OODOS_LATEST names
// another, empty for none): the card it names goes in, from its kept file with its changes, or fetched and checked
// the first time as a new file beside the others. Offline, or a pointer that can't be read, the newest card kept for
// the kit goes in; with none kept, the card oo2-card.json pins, fetched. A pointer naming another kit leaves the
// newest card for this one in, and the subtitle says so. With no card to be had the slot stays empty: the machine
// goes on to the ROM's monitor ("boot: SD: no card") and the subtitle says why. Machine ▸ Fresh OODOS Card… fetches
// the card in use again and restarts the machine on it.
//
// The keyboard (ooe-6502 issue 73, the owner 2026-12-20): letters come as the Mac makes them, its own Caps Lock
// included. The app keeps no Caps Lock, shows no CAPS lamp and never sends the Caps Lock key; a letter goes with
// Shift when its case differs from the card's own Caps Lock (C API 0.10.0's ooe_usb_caps_lock(): none on the OO-2's
// firmware 1.2, from kit oo2/0.14; on from power-up on the OO-1's card). Machine ▸ Break (⌘.) is the USB keyboard's Pause, OODOS 2.x's Break: twice within a
// second is the ROM's monitor. F15 is Pause too, where a keyboard has one (OOEKit's KeyMap).
//
// Machine ▸ Save SD Card As… (either machine) keeps a copy of the card: its changes written to its own file first,
// then that file copied where the save panel says. The card stays in on its own file.
//
// The Speed menu and the toolbar's picker offer the machine's own speeds (OOEKit's Speed, from its file's `speeds`
// line; the default 1.02 MHz, Native and Max: the owner, 2026-12-07). The pick is kept when the machine changes if
// the new one offers it, else it is Native.
//
// Stage 2b's pieces each have their own file: the debugger's state (Debugger.swift's model over OOEKit's), the
// mouse and the joysticks (Input.swift), Apple II mode's ROMs and the Disk II (AppleII.swift), the catalog
// (CatalogView.swift) and the CRT look (Crt.swift). The machine is opened with its labels (the kit's
// bios.rom.lbl, beside it, as the page opens it), for the debugger.

import AppKit
import OOEKit
import QuartzCore
import SwiftUI
import UniformTypeIdentifiers

@MainActor
final class Emulator: ObservableObject {
    static let maxFrame = 0.1, maxSlice: UInt64 = 50_000, maxFrameBudget = 0.010, fixedFrameBudget = 0.012
    static let fixedFrameShare = 4.0, pageSmoothing = 16.0

    let machine = Machine()
    let speaker = Speaker()
    /// COM1's output, kept while the terminal's window is closed too.
    let terminal = Terminal()
    /// Told when the terminal's text changes.
    var onSerial: (() -> Void)?
    /// What the COM1 window's title and status bar say, as the terminal last had it.
    @Published private(set) var com1 = Com1Status()
    /// OODOS's debug lines (from 2.14), taken out of COM1's bytes on a 65816 machine (OOEKit's DebugSplitter): the
    /// Debug window's (DebugView.swift), kept while it is closed too.
    let debugLog = DebugLog()
    private let debugSplitter = DebugSplitter()
    /// Moves when the debug log changes, for the Debug window.
    @Published private(set) var debugCount = 0
    lazy var keyboard = UsbKeyboard(cardCaps: { [machine] in machine.usbCapsLock }) { [machine] usage, down in
        machine.usbKey(usage, down: down)
    }
    /// The serial card's joysticks, from keys (off by default) and game controllers (Input.swift).
    lazy var joysticks = Joysticks { [machine] n, bits in machine.setJoystick(n, bits) }
    /// The game controllers: the joysticks', and the OO-2's USB card's gamepads.
    let pads = GamePads()
    /// The debugger's breakpoints, kept between runs, a list for each kind of machine: the OO-1's 20-bit one and the
    /// OO-2's 24-bit one (none armed at the start, as the page).
    private let narrowBreakpoints = Breakpoints(saved: BreakpointStore.load(wide: false))
    private lazy var wideBreakpoints = Breakpoints(saved: BreakpointStore.load(wide: true), wide: true)
    /// This machine's list: a 65816's is 24 bits.
    var breakpoints: Breakpoints { is65816 ? wideBreakpoints : narrowBreakpoints }
    /// The panel holds the CPU (HALT, a breakpoint): the debugger's Run or Halt.
    @Published private(set) var halted = false
    /// Apple II mode, and the cartridge in (AppleII.swift).
    @Published var appleMode = false
    @Published var cartridge: Cartridge?
    /// The Disk II's drives: what is in each, and its light.
    @Published var drives: [DriveState] = [DriveState(), DriveState()]
    /// Settings ▸ Display (ooe-6502 issue 175): the CRT look (also View ▸ CRT Look, ⇧⌘K: one setting), the scaling
    /// and the phosphor, each kept at once (Display's). The phosphor applies with the look on or off: the Core Graphics
    /// picture is made through it here, the Metal one in its shader.
    @Published var crt = Display.startsOn {
        didSet { Display.defaults.set(crt, forKey: Display.crtKey) }
    }
    @Published var scaling = Display.startingScaling {
        didSet { Display.defaults.set(scaling.rawValue, forKey: Display.scalingKey) }
    }
    @Published var phosphor = Display.startingPhosphor {
        didSet {
            Display.defaults.set(phosphor.rawValue, forKey: Display.phosphorKey)
            guard powered, frameImage != nil else { return }
            videoSeen = .max // the picture made again through the new phosphor, even with the machine halted
            showVideo()
        }
    }
    /// Settings ▸ Machine: the dual-816 card's CPU 1 (ooe-6502 issue 114), off by default, kept in UserDefaults (not
    /// under the UI tests' OOE_SUPPORT_DIR). It takes effect at the next power on, or the next machine opened: a
    /// machine whose file has CPU 1's line fits it then.
    @Published var cpu1 = Emulator.cpu1Kept && UserDefaults.standard.bool(forKey: Emulator.cpu1Key) {
        didSet {
            if Self.cpu1Kept { UserDefaults.standard.set(cpu1, forKey: Self.cpu1Key) }
            machine.setCpu1(cpu1)
        }
    }
    nonisolated static let cpu1Key = "cpu1"
    nonisolated private static var cpu1Kept: Bool { (ProcessInfo.processInfo.environment["OOE_SUPPORT_DIR"] ?? "").isEmpty }
    /// Settings ▸ Keyboard: the Command shortcuts sent to the machine as Control keys (OOEKit's CommandKeyMap), kept
    /// in UserDefaults. OOE_CMD_KEYS ("1" on, "0" off, for the UI tests) starts from the defaults with the master
    /// switch so, and keeps nothing.
    @Published var commandKeys = Emulator.startingCommandKeys {
        didSet { if Self.commandKeysKept { commandKeys.save(to: .standard) } }
    }
    nonisolated private static let commandKeysEnv = ProcessInfo.processInfo.environment["OOE_CMD_KEYS"] ?? ""
    nonisolated private static var commandKeysKept: Bool { commandKeysEnv.isEmpty }
    nonisolated private static var startingCommandKeys: CommandKeyMap {
        guard !commandKeysKept else { return CommandKeyMap(defaults: .standard) }
        var map = CommandKeyMap.defaults
        map.on = commandKeysEnv == "1"
        return map
    }
    /// Settings ▸ Keyboard: the Command- and Option-arrows sent as Home, End, Page Up, Page Down and Ctrl+← and →,
    /// and ⌥⇧← and ⌥⇧→ as Alt+Shift or Ctrl+Shift with the arrow (OOEKit's ArrowKeyMap), kept in UserDefaults. With
    /// OOE_CMD_KEYS set (the UI tests) they start from the defaults (all on, but ⌥⇧: Alt+Shift), and nothing is kept.
    @Published var arrowKeys = Emulator.commandKeysKept ? ArrowKeyMap(defaults: .standard) : .defaults {
        didSet { if Self.commandKeysKept { arrowKeys.save(to: .standard) } }
    }
    /// The catalog's sheet, for a row (CatalogView.swift); nil: closed.
    @Published var catalog: CatalogRequest?
    /// The file chooser for Apple II mode's ROMs, or a drive's disk.
    @Published var choosingRoms = false
    @Published var choosingDisk = false
    /// The drive the disk chooser is for.
    var diskDrive = 0
    /// The disks' files, a drive each (AppleII.swift): their changes are written back to them.
    var disks: [DiskFile?] = [nil, nil]
    /// The last automatic save of a drive's disk failed: no more until one that is asked for works.
    var diskAutosaveFailed = [false, false]
    /// The machine the window runs (Machines.swift), and what it has.
    @Published private(set) var choice: MachineChoice?
    @Published private(set) var is65816 = false
    /// A Console card: the front panel, the HALT switch, the breakpoint comparator.
    @Published private(set) var hasPanel = false
    /// The debugger's breakpoints are written to this machine's card: it has a Console card (the OO-1's 20-bit
    /// comparator, or the OO-2's 24-bit one).
    var breakpointsHere: Bool { hasPanel }
    /// The frame loop doesn't run the machine (the debugger's Halt on a machine without a panel).
    @Published private(set) var paused = false
    /// The file chooser for File ▸ Open Machine File….
    @Published var choosingMachine = false
    /// The front panel's switches as they are set (Panel.swift), and its lamps, read each frame while it shows.
    @Published var panel = PanelSwitches()
    let lamps = PanelLamps()

    @Published private(set) var powered = false
    @Published var speed: Speed = .native {
        didSet { applyClock() }
    }
    /// The speeds the Speed menu and the toolbar offer: the open machine's (OOEKit's Speed; the owner, 2026-12-07).
    /// Before one is open, the default every machine file without a `speeds` line has.
    @Published private(set) var speeds: [Speed] = [.clock(1_020_484), .native, .max]
    @Published var failure: String?
    /// The OODOS card being fetched, or why the OO-2 has none: the subtitle's words.
    @Published private(set) var cardNote: String?
    /// A fetch of the OODOS card is under way.
    @Published private(set) var cardFetching = false
    /// The OO-2 waits at its first cycle for its first card.
    private var waitingForCard = false
    private var cardTask: Task<Void, Never>?
    /// The OODOS card the OO-2 opened with (the pointer's, the newest kept, or the app's own): Fresh OODOS Card…'s.
    private var oodosInUse: OO2Card?
    @Published private(set) var sdName: String?
    @Published private(set) var sdBusy = false
    @Published private(set) var sdProtected = false
    /// The card's file can't be written: the switch stays on.
    @Published private(set) var sdReadOnly = false
    /// Insert… asked for (the menu's or the toolbar's): the window shows the file chooser.
    @Published var choosingCard = false
    private var sd: SdFile?
    /// The last automatic save failed: no more until one that is asked for (eject, power off, quit) works.
    private var autosaveFailed = false
    @Published private(set) var measuredHz = 0.0
    /// The newest video frame, for the screen.
    private(set) var frameImage: CGImage?
    /// Told when frameImage changes (nil: the power went off, the screen is dark).
    var onFrame: ((CGImage?) -> Void)?

    private var last = 0.0, ranUntil = 0.0, page = 0.0
    var videoSeen: UInt64 = .max
    private var sdCommands: UInt64 = 0
    /// The frame loop's turns that ran the machine (the UI tests' state, testState()): a turn after the panel's halt
    /// has latched its stop cycle.
    private(set) var turnsRun: UInt64 = 0
    /// Where the mouse was last put on the USB card, in the card's own units (the UI tests' state); nil for none.
    var mouseSent: (x: Int, y: Int)?
    private var speedCycles: UInt64 = 0, speedTime = 0.0

    init() {
        joysticks.keysOn = UserDefaults.standard.bool(forKey: Self.joystickKeysKey)
        last = CACurrentMediaTime()
        ranUntil = last
        guard let start = MachineChoice.starting else {
            failure = "The machine to start with is missing from the app."
            return
        }
        // A card from the start (the UI tests', or a script's): OOE_SD_IMAGE names its file, in place of the OO-2's.
        let image = ProcessInfo.processInfo.environment["OOE_SD_IMAGE"].flatMap { $0.isEmpty ? nil : $0 }
        open(start, oodosCard: image == nil)
        speaker.start(machine: machine)
        if machine.isOpen, let image {
            insertSd(from: URL(fileURLWithPath: image))
        }
    }

    /// Open `choice` in place of the machine there (whose card and disks are already written back): a new machine,
    /// the power on, and the OO-2's OODOS card in (unless `oodosCard` is false).
    func open(_ choice: MachineChoice, oodosCard: Bool = true) {
        keyboard.releaseAll()
        joysticks.releaseKeys()
        speaker.clear()
        // The machine there goes (ooe_open closes it first, even if the new one fails), and its card and disks.
        sd = nil
        sdName = nil
        sdProtected = false
        sdReadOnly = false
        autosaveFailed = false
        disks = [nil, nil]
        diskAutosaveFailed = [false, false]
        drives = [DriveState(), DriveState()]
        cartridge = nil
        cardTask?.cancel()
        cardTask = nil
        cardFetching = false
        cardNote = nil
        waitingForCard = false
        oodosInUse = nil
        do {
            machine.setCpu1(cpu1) // the dual-816 card's CPU 1, if the file has its line
            try machine.open(machine: choice.file, rom: choice.rom, symbols: choice.symbols)
        } catch {
            failure = "Cannot open \(choice.title): \(error)"
            self.choice = nil
            powered = false
            frameImage = nil
            onFrame?(nil)
            return
        }
        self.choice = choice
        speeds = machine.speeds
        speed = Speed.pick(speed, from: speeds) // a speed this machine doesn't offer: Native
        is65816 = machine.is65816
        terminal.xterm = is65816 // OODOS 2.14's full-screen programs on COM1 want an xterm; the OO-1's, its own
        hasPanel = machine.hasCard
        paused = false
        halted = false
        if !is65816 { loadKeptCartridge() } // Apple II mode is the OO-1's
        if breakpointsHere { breakpoints.write(machine) }
        panel.locked = false
        applyPanel()
        machine.setRtc()
        applyClock()
        speaker.attach(machine)
        videoSeen = .max
        frameImage = nil
        onFrame?(nil)
        terminal.clear()
        debugSplitter.reset()
        terminalChanged()
        measuredHz = 0
        powered = true
        if choice.isOO2 && oodosCard { putOodosCard() }
    }

    var nativeMHz: String { String(format: "%.2f MHz", Double(machine.nativeHz) / 1e6) }

    private func applyClock() {
        switch speed {
        case .max: machine.setClock(hz: 0) // the cards keep native mode's time
        case .native: machine.setClock(hz: machine.nativeHz)
        case .clock(let hz): machine.setClock(hz: hz)
        }
    }

    /// One display frame: run, then draw and play what it made.
    func frame() {
        guard machine.isOpen else { return }
        let now = CACurrentMediaTime()
        let wall = max(now - last, 0)
        let dt = min(wall, Self.maxFrame)
        last = now

        // The controllers, the power on or off: Settings ▸ Controllers shows them live.
        pads.poll(joysticks, machine)
        var ran: UInt64 = 0
        if powered && !paused && !waitingForCard {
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
            turnsRun &+= 1
            fromCom1(machine.takeOutput())
            speaker.feed(machine.takeAudio())
            showVideo()
            tickDisks(now: now)
            let commands = machine.sdCommands
            let busy = commands != sdCommands
            if busy != sdBusy { sdBusy = busy }
            sdCommands = commands
            if let sd, !autosaveFailed, sd.quiet > 0 {
                do {
                    try sd.tick(machine, now: now)
                } catch {
                    autosaveFailed = true
                    failure = "Couldn't write the SD card's changes to \(sd.name): \(error.localizedDescription)"
                        + " They are kept: eject the card, or turn the power off, to try again."
                }
            }
        }
        if powered && paused {
            drain() // a step's output and picture
        }
        let held = machine.halted || paused
        if held != halted { halted = held }
        lamps.update(machine, powered: powered)
        updateApple()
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

    /// A frame the card finished since the last one shown, copied out as a CGImage, through the phosphor.
    private func showVideo() {
        let frames = machine.videoFrames
        guard frames != videoSeen else { return }
        videoSeen = frames
        let size = machine.videoSize // the frame's: 640 x 480, or the card's screen mode's (800 x 600)
        let phosphor = self.phosphor
        let image = machine.withVideoFrame { px -> CGImage? in
            var bytes = Data(buffer: px)
            if phosphor != .colour { bytes.withUnsafeMutableBytes { phosphor.apply($0.bindMemory(to: UInt8.self)) } }
            guard let provider = CGDataProvider(data: bytes as CFData) else { return nil }
            return CGImage(width: size.width, height: size.height, bitsPerComponent: 8, bitsPerPixel: 32,
                           bytesPerRow: size.width * 4, space: Self.colorSpace,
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
        joysticks.releaseKeys()
        speaker.clear()
        if on {
            do {
                try machine.powerCycle()
                if breakpointsHere { breakpoints.write(machine) } // the card forgot at power off: the armed one again
                paused = false
                machine.setRtc()
                videoSeen = .max
                terminal.clear() // a fresh screen, as the page's
                debugSplitter.reset()
                terminalChanged()
                powered = true
            } catch {
                failure = "Power on failed: \(error)"
            }
        } else {
            powered = false
            measuredHz = 0
            frameImage = nil
            onFrame?(nil)
            _ = saveSd(doing: "The power is off, but")
            let disks = saveDisks()
            if !disks.isEmpty, failure == nil {
                failure = "The power is off, but " + disks.joined(separator: "; ")
            }
        }
    }

    /// What a step made while the frame loop is paused: the serial line's text and the picture.
    private func drain() {
        fromCom1(machine.takeOutput())
        _ = machine.takeAudio()
        showVideo()
    }

    /// COM1's bytes: OODOS's debug lines (a 65816 machine's) to the debug log, stamped with the machine's frame, and
    /// the rest to the terminal.
    private func fromCom1(_ bytes: [UInt8]) {
        guard !bytes.isEmpty else { return }
        var shown = bytes
        if is65816 {
            let (rest, lines) = debugSplitter.split(bytes, frame: DebugText.frame(cycles: machine.cycles, hz: machine.nativeHz))
            shown = rest
            if !lines.isEmpty || debugSplitter.setting != debugLog.setting {
                debugLog.append(lines)
                debugLog.setting = debugSplitter.setting
                debugChanged()
            }
        }
        if !shown.isEmpty {
            terminal.write(shown)
            terminalChanged()
        }
    }

    /// The terminal took bytes or a new size: its answers (the size, the cursor's place, what it is) to COM1, as a
    /// terminal at the far end types them; the window told.
    private func terminalChanged() {
        let replies = terminal.takeReplies()
        if !replies.isEmpty { sendSerial(replies) }
        let now = Com1Status(terminal)
        if now != com1 { com1 = now }
        onSerial?()
    }

    /// The COM1 window's size in cells: the terminal's (an xterm's only: the OO-1's stays 80 x 30). OODOS learns it
    /// when it asks (ESC [ 18 t): a serial line has no way to say it unasked.
    func resizeTerminal(columns: Int, rows: Int) {
        guard terminal.xterm, columns != terminal.width || rows != terminal.height else { return }
        terminal.resize(columns: columns, rows: rows)
        terminalChanged()
    }

    /// The COM1 window's Clear: the terminal and its scrollback blank, as at power on.
    func clearTerminal() {
        terminal.clear()
        terminalChanged()
    }

    /// The COM1 window's Send Break (⌘.): a break on COM1's line, after what was typed before it. OODOS 2.14 ends
    /// COM1's program on it, or gives its shell a new prompt (oodos issue 174).
    func sendSerialBreak() {
        if powered { machine.sendBreak() }
    }

    /// The debug log changed (lines came, or the Debug window cleared it).
    func debugChanged() { debugCount &+= 1 }

    /// The debugger's Halt and Run on a machine without a panel: the frame loop stops running it, or goes on.
    func setPaused(_ on: Bool) {
        guard on != paused else { return }
        paused = on
        last = CACurrentMediaTime() // no catching up on the time it was paused
        if !on { speaker.clear() }
    }

    /// The debugger's Step of CPU `cpu` with the dual-816 card's CPU 1 fitted (ooe-6502 issue 114): the panel halted
    /// (or, without one, the frame loop paused), then CONT's instructions until that CPU has made one.
    func stepCpu(_ cpu: Int) {
        guard powered else { return }
        if hasPanel {
            guard !panel.locked else { return }
            setPanelSwitches { $0.halt = true; $0.busCycle = false }
        } else {
            setPaused(true)
        }
        machine.stepCpu(cpu)
        drain()
    }

    /// The debugger's Step on a machine without a panel: paused, then one instruction (a budget of one cycle).
    func stepInstruction() {
        guard powered else { return }
        setPaused(true)
        machine.run(cycles: 1)
        drain()
    }

    // MARK: the OO-2's keyboard

    /// HID Pause: the USB keyboard's Pause/Break key.
    static let pauseUsage: UInt8 = 0x48

    /// Machine ▸ Break (⌘.): Pause pressed and let go on the USB keyboard, OODOS 2.x's Break.
    func sendBreak() {
        guard powered, machine.hasUsb else { return }
        machine.usbKey(Self.pauseUsage, down: true)
        machine.usbKey(Self.pauseUsage, down: false)
    }

    /// START: a hard reset through the north bridge.
    func reset() {
        guard powered else { return }
        keyboard.releaseAll()
        joysticks.releaseKeys()
        machine.start()
    }

    // MARK: the SD card

    /// Seconds a changed card waits, quiet, before it is written back: 2, or OOE_SD_AUTOSAVE's (0: only on eject,
    /// power off, quit and Save SD Card; the UI tests' way to see eject write it).
    static let autosaveQuiet = ProcessInfo.processInfo.environment["OOE_SD_AUTOSAVE"].flatMap(Double.init) ?? 2

    /// Put the card image at `url` in the slot, the card there first written back (if that fails, it stays).
    func insertSd(from url: URL) {
        guard saveSd(doing: "\(url.lastPathComponent) wasn't put in:") else { return }
        do {
            let card = try SdFile(url: url, in: machine, quiet: Self.autosaveQuiet, now: CACurrentMediaTime())
            sd = card
            sdName = card.name
            sdReadOnly = card.readOnly
            sdProtected = card.readOnly
            autosaveFailed = false
            if !cardFetching { cardNote = nil }
        } catch {
            sd = nil
            sdName = nil
            failure = "Cannot use \(url.lastPathComponent) as an SD card: \(error.localizedDescription)"
        }
    }

    /// Take the card out, written back first: if that fails it stays in, and the alert says so.
    func ejectSd() {
        guard saveSd(doing: "The card is still in:") else { return }
        machine.ejectSd()
        sd = nil
        sdName = nil
        sdProtected = false
        sdReadOnly = false
    }

    /// The card's write-protect switch (always on for a file that can't be written).
    func setSdProtected(_ on: Bool) {
        guard sd != nil, !sdReadOnly else { return }
        machine.setSdWriteProtect(on)
        sdProtected = on
    }

    /// Write the card's changes to its file now (the menu's Save SD Card).
    func saveSdNow() { _ = saveSd(doing: "") }

    /// Machine ▸ Save SD Card As…: a copy of the card, as it is now, where the save panel says. Its changes go to
    /// its own file first (so the copy is that file's), and the card stays in on it.
    func saveSdAs() {
        guard let sd else { return }
        guard saveSd(doing: "No copy was made:") else { return }
        let panel = NSSavePanel()
        panel.nameFieldStringValue = sd.url.deletingPathExtension().lastPathComponent + " copy." + sd.url.pathExtension
        panel.allowedContentTypes = [UTType(filenameExtension: sd.url.pathExtension) ?? .data]
        guard panel.runModal() == .OK, let url = panel.url else { return }
        guard url.standardizedFileURL != sd.url.standardizedFileURL else { return } // its own file: just saved
        do {
            try Data(contentsOf: sd.url).write(to: url, options: .atomic)
        } catch {
            failure = "The SD card couldn't be copied to \(url.lastPathComponent): \(error.localizedDescription)"
        }
    }

    /// Write a changed card back to its file. On a failure the alert says what (`doing` first) and why.
    /// @return false if it failed
    @discardableResult
    func saveSd(doing: String) -> Bool {
        guard let sd else { return true }
        do {
            try sd.save(machine)
            autosaveFailed = false
            return true
        } catch {
            failure = [doing, "couldn't write the SD card's changes to \(sd.name): \(error.localizedDescription)"]
                .filter { !$0.isEmpty }.joined(separator: " ")
            return false
        }
    }

    /// The app is quitting: the card's and the disks' changes written back. @return why each that couldn't wasn't
    func saveForQuit() -> [String] {
        var why = saveDisks()
        if let sd {
            do {
                try sd.save(machine)
            } catch {
                why.insert("The SD card's changes couldn't be written to \(sd.name): \(error.localizedDescription)", at: 0)
            }
        }
        return why
    }

    // MARK: the OO-2's OODOS card

    /// The card the app's oo2-card.json pins: the one it opens with when no pointer can be read and none is kept.
    static let oodosCard: OO2Card? = Bundle.main.url(forResource: "oo2-card", withExtension: "json")
        .flatMap { try? Data(contentsOf: $0) }.flatMap { try? OO2Card.pointer($0) }
    static var cardFolder: URL { supportFolder.appendingPathComponent("Cards", isDirectory: true) }
    /// The pointer to the latest OODOS: the published one, or OOE_OODOS_LATEST's URL (a file: URL for the tests;
    /// empty: none, as offline).
    static var oodosPointer: URL? {
        guard let named = ProcessInfo.processInfo.environment["OOE_OODOS_LATEST"] else {
            return URL(string: "https://assets.oneoffendeavors.com/oo-2/oodos/latest.json")
        }
        return named.isEmpty ? nil : URL(string: named)
    }

    /// The OO-2 has opened: the latest card (the pointer's, or the newest kept, or the app's own), from the support
    /// folder or fetched there first, while the machine waits.
    private func putOodosCard() {
        guard let bundled = Self.oodosCard else {
            cardNote = "no OODOS card: the app's oo2-card.json is missing"
            return
        }
        waitingForCard = true
        cardFetching = true
        cardNote = "looking for the latest OODOS…"
        let opened = choice, pointer = Self.oodosPointer, folder = Self.cardFolder
        cardTask = Task { [weak self] in
            let result: Result<OO2Card.Choice, Error>
            do {
                // Read, fetched and checked off the main thread.
                result = .success(try await OO2Card.latest(pointer: pointer, kit: MachineChoice.oo2Kit, bundled: bundled, folder: folder))
            } catch {
                result = .failure(error)
            }
            guard let self, !Task.isCancelled, self.choice == opened else { return }
            self.oodosCardChosen(result, bundled: bundled)
        }
    }

    /// The latest card found: put in (unless a card of the owner's went in meanwhile: it stays), or why there is none.
    private func oodosCardChosen(_ result: Result<OO2Card.Choice, Error>, bundled: OO2Card) {
        cardTask = nil
        cardFetching = false
        if waitingForCard {
            waitingForCard = false
            last = CACurrentMediaTime() // no catching up on the wait
        }
        switch result {
        case .failure(let why):
            oodosInUse = bundled
            cardNote = "no OODOS card: \(why) (Machine ▸ Fresh OODOS Card… tries again)"
        case .success(let chosen):
            oodosInUse = chosen.card
            if sd == nil { insertSd(from: chosen.file) }
            cardNote = chosen.note
        }
    }

    /// Machine ▸ Fresh OODOS Card…: asked first if a copy is kept (its changes go), then fetched; the machine
    /// restarts on it. A fetch that fails leaves the card there as it was.
    func freshOodosCard() {
        guard choice?.isOO2 == true, !cardFetching, let card = oodosInUse ?? Self.oodosCard else { return }
        let kept = card.file(in: Self.cardFolder)
        if FileManager.default.fileExists(atPath: kept.path) {
            let alert = NSAlert()
            alert.messageText = "Fetch a fresh OODOS card?"
            alert.informativeText = "The copy of \(card.name) in \(Self.cardFolder.path), and every change the machine has made to it, is replaced by the card as published. The machine restarts on it."
            alert.addButton(withTitle: "Fetch a Fresh Card")
            alert.addButton(withTitle: "Cancel")
            guard alert.runModal() == .alertFirstButtonReturn else { return }
        }
        fetchFreshOodosCard(card)
    }

    private func fetchFreshOodosCard(_ card: OO2Card) {
        cardFetching = true
        cardNote = "fetching a fresh OODOS card…"
        let opened = choice
        cardTask = Task { [weak self] in
            let result: Result<Data, Error>
            do {
                result = .success(try await card.download()) // fetched and checked off the main thread
            } catch {
                result = .failure(error)
            }
            guard let self, !Task.isCancelled, self.choice == opened else { return }
            self.freshOodosCardCame(card, result)
        }
    }

    /// The fresh card's fetch's end: kept and put in in place of the old, the machine restarted, or why not.
    private func freshOodosCardCame(_ card: OO2Card, _ result: Result<Data, Error>) {
        cardTask = nil
        cardFetching = false
        let folder = Self.cardFolder, kept = card.file(in: folder)
        let image: Data
        switch result {
        case .success(let data): image = data
        case .failure(let why):
            cardNote = "no fresh OODOS card: \(why) (Machine ▸ Fresh OODOS Card… tries again)"
            return
        }
        // The card there first: the old OODOS card is replaced, unsaved; another card is written back.
        if let sd {
            if sd.url.standardizedFileURL == kept.standardizedFileURL {
                self.sd = nil
                machine.ejectSd()
                sdName = nil
            } else {
                guard saveSd(doing: "The fresh OODOS card didn't go in:") else { return }
            }
        }
        do {
            try card.keep(image, in: folder)
        } catch {
            cardNote = "no OODOS card: it couldn't be kept in \(folder.path): \(error.localizedDescription)"
            return
        }
        cardNote = nil
        insertSd(from: kept)
        if powered {
            setPower(false)
            setPower(true)
        }
    }

    /// Typed or pasted in the terminal: to COM1, while the power is on.
    func sendSerial(_ bytes: [UInt8]) {
        if powered && !bytes.isEmpty { machine.send(bytes) }
    }

    func dismissFailure() { failure = nil }
}

// MARK: the UI tests' state

extension Emulator {
    /// OOE_TEST_STATE=1 in the launch environment (the UI tests'): the screen's accessibility title is testState()
    /// (ScreenView.swift). Otherwise nothing changes.
    nonisolated static let testStateOn = ProcessInfo.processInfo.environment["OOE_TEST_STATE"] == "1"

    /// A card's register by its offset in I/O space, with no bus cycle: the OO-1's I/O page ($C000-$CFFF), the OO-2's
    /// I/O bank ($F80000), as the two kits' machine files place their cards.
    private func ioPeek(_ offset: UInt32) -> UInt8 {
        is65816 ? machine.peekLong(0xF8_0000 + offset) : machine.peekIo(UInt16(offset & 0xFFF))
    }

    /// What the machine has done, for the UI tests, so a test waits on the machine and never on the clock (ooe-6502
    /// issue 85), as the web page's test hook does (apps/web/ui/src/main.ts, `ooeTest`). Read only, when asked: nothing
    /// is read or moved on the bus. `name=value` pairs, space-separated:
    ///
    /// - `frames`: the video card's finished frames (the machine's time, 60 a second); `turns`: the frame loop's turns
    ///   that ran the machine; `cycles` and `hz`, the machine's cycles and its own clock (Apple II mode's, else its
    ///   file's native one); `halted`; `pc`, as the debugger shows it (PBR:PC on a 65816);
    /// - the USB card: `keys`, key changes it holds back, not yet reported; `key`, KEY's strobe (a character not yet
    ///   taken); `events`, EVCOUNT (raw events not yet taken); `abs`, the mouse in absolute mode; `mouse`, where the
    ///   app last put it ("x,y" in the card's units, "-" for nowhere); `read`, MX and MY as the program last latched
    ///   them;
    /// - `sd`, the card changed since its file last had it; `sdbusy`, commands started since the last frame;
    ///   `sdcmds`, the commands the card has started; `disk1`, drive 1's writes;
    /// - `tx`, COM1's transmitter empty (LSR's TEMT); `splash`, the video card's SPLASH (the boot splash playing);
    ///   `cursor`, the OO-2's text cursor's cell (CURX and CURY, "col,row" of its layer's map; "-" on the OO-1),
    ///   whose blink is the card's, and `curshow`, CURCTL's SHOW; `video`, the last frame's size ("800x600": the
    ///   card's screen mode); `limits`, the USB card's MAXX and MAXY (absolute mode's);
    /// - and the view's own: `focus`, the screen has the keys (its window key, the view its first responder); `over`,
    ///   the Mac's pointer over the picture.
    func testState(focus: Bool, over: Bool) -> String {
        let usb: UInt32 = is65816 ? 0xB000 : 0x580, com1: UInt32 = is65816 ? 0x6000 : 0x300
        let video: UInt32 = is65816 ? 0x9000 : 0x480
        let word = { (at: UInt32) in Int(self.ioPeek(at)) | Int(self.ioPeek(at + 1)) << 8 }
        let pc: String
        if is65816 {
            let r = machine.registers816
            pc = String(format: "%02X:%04X", r.pbr, r.pc & 0xFFFF)
        } else {
            pc = String(format: "%04X", machine.registers.pc)
        }
        let fixed = machine.fixedHz
        let mouse = mouseSent.map { "\($0.x),\($0.y)" } ?? "-"
        let cursor = is65816 ? "\(word(video + 0x74)),\(word(video + 0x76))" : "-"
        let b = { (on: Bool) in on ? "1" : "0" }
        return [
            "frames=\(machine.videoFrames)", "turns=\(turnsRun)", "cycles=\(machine.cycles)",
            "hz=\(fixed != 0 ? fixed : machine.nativeHz)", "halted=\(b(machine.halted || paused))", "pc=\(pc)",
            "keys=\(machine.usbQueued)", "key=\(ioPeek(usb) >> 7)", "events=\(ioPeek(usb + 0x03))",
            "abs=\(b(ioPeek(usb + 0x10) & 1 != 0))", "mouse=\(mouse)", "read=\(word(usb + 0x12)),\(word(usb + 0x14))",
            "sd=\(b(machine.sdInfo?.changed ?? false))", "sdbusy=\(b(sdBusy))", "sdcmds=\(machine.sdCommands)",
            "disk1=\(machine.diskWrites(0))", "tx=\(b(ioPeek(com1 + 5) & 0x40 != 0))", "splash=\(ioPeek(video + 0x09) & 1)", "cursor=\(cursor)", "curshow=\(b(is65816 && ioPeek(video + 0x70) & 1 != 0))",
            "focus=\(b(focus))", "over=\(b(over))", "video=\(machine.videoSize.width)x\(machine.videoSize.height)",
            "limits=\(machine.usbMouseLimits.x),\(machine.usbMouseLimits.y)",
        ].joined(separator: " ")
    }
}

/// The COM1 window's title and status bar: the terminal's size and modes, and what OODOS said of COM1.
struct Com1Status: Equatable {
    var xterm = false
    var columns = Terminal.columns, rows = Terminal.rows
    var mouse = false
    var fullScreen = false
    /// The window's title as a program set it (OSC 0 or 2), "" for none.
    var title = ""

    init() {}

    init(_ t: Terminal) {
        xterm = t.xterm
        columns = t.width
        rows = t.height
        mouse = t.mouse != .off
        fullScreen = t.alternate
        title = t.title
    }
}

/// Settings ▸ Display's choices as UserDefaults keeps them (ooe-6502 issue 175): the CRT look (off by default), the
/// scaling (Integer) and the phosphor (Colour). OOE_CRT ("1" on, "0" off) starts the look so, for the UI tests and a
/// measurement, and OOE_DEFAULTS_SUITE names another defaults domain to keep all three in (a UI test's, so a test
/// run never changes what a person has set).
enum Display {
    static let crtKey = "crtLook"
    static let scalingKey = "screenScaling"
    static let phosphorKey = "phosphor"

    static var defaults: UserDefaults {
        let suite = ProcessInfo.processInfo.environment["OOE_DEFAULTS_SUITE"] ?? ""
        return suite.isEmpty ? .standard : UserDefaults(suiteName: suite) ?? .standard
    }

    static var startsOn: Bool {
        if let v = ProcessInfo.processInfo.environment["OOE_CRT"], !v.isEmpty { return v == "1" }
        return defaults.bool(forKey: crtKey)
    }

    static var startingScaling: Scaling { defaults.string(forKey: scalingKey).flatMap(Scaling.init(rawValue:)) ?? .integer }
    static var startingPhosphor: Phosphor {
        defaults.string(forKey: phosphorKey).flatMap(Phosphor.init(rawValue:)) ?? .colour
    }
}
