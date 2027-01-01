// ScreenView.swift — the video card's frame on a layer, the keyboard, the mouse and the joysticks' keys.
//
// The display is Core Graphics on Core Animation: each new RGBA frame (640 x 480, or the card's screen mode's: the
// OO-2's 800 x 600) becomes a CGImage, through the phosphor (Emulator's), set as a layer's contents, scaled with
// nearest-neighbour filtering. The frame is finished on the CPU by the emulated card, so there is nothing for the GPU
// to compute; Core Animation already composites the layer on the GPU. With the CRT look on (View ▸ CRT Look,
// Settings ▸ Display), or the Sharp scaling, a Metal layer over the whole view takes the picture's place instead, and
// the frame goes to it as a texture (Crt.swift); otherwise the Metal side isn't made at all.
//
// The view fills the window's content and is black (or, with the CRT look, the monitor's case). Where the picture goes
// is OOEKit's ScreenFit's (ooe-6502 issue 175), in device pixels, from the frame's size now: by Settings ▸ Display's
// Scaling, Integer (the default: the largest whole scale that fits, centred, letterboxed in black), Sharp (the largest
// that fits, shaded by coverage) or Stretch (the largest that fits, at a fraction). The window's content is fitted to
// a whole multiple of the mode (ScreenFit.windowFit) once at the first layout, and again when the mode or the CRT look
// changes: the smallest at least the size the person last gave it (or its first), else the largest the screen has
// room for. With the power off the screen is dark. In Apple II mode the picture is the IIe's 560 x 384, cut from the
// card's frame and filling the screen, as the page shows it (an Apple's picture filled its TV).
//
// The view is the first responder for the keys: key down and up, and flagsChanged for the modifiers, go to
// the joysticks' keys while they are on and the key is theirs, else to the USB keyboard (OOEKit's UsbKeyboard,
// mapped as the page maps them). Command with a key is left to the menus, but for the Command shortcuts Settings ▸
// Keyboard sends to the machine as Control keys (OOEKit's CommandKeyMap): while this view has the keys, a local
// monitor takes those before the menus see them, so ⌘Z is the machine's Ctrl+Z, and with them the ⌘- and ⌥-arrows
// it sends as Home, End, Page Up, Page Down and Ctrl+← and → (OOEKit's ArrowKeyMap); anywhere else (the terminal, the
// debugger, Settings) the menus have them as before, and the app's own shortcuts are never mapped. The mouse over the picture goes to
// the USB card (Input.swift). A display link (vsync) drives the emulator's frames. For the UI tests the view is
// an accessibility image, "screen", whose value is "off", "dark" (on, nothing drawn) or "lit", and whose label
// says when the CRT look is on. With OOE_TEST_STATE=1 in the launch environment its title is the machine's state
// for the UI tests to wait on (Emulator's testState(): the frames, the keys and the mouse taken, the cards' state).

import AppKit
import OOEKit
import SwiftUI

struct ScreenView: NSViewRepresentable {
    @ObservedObject var emulator: Emulator

    func makeNSView(context: Context) -> ScreenNSView {
        let view = ScreenNSView()
        view.emulator = emulator
        emulator.onFrame = { [weak view] image in view?.show(image) }
        view.setDisplay(crt: emulator.crt, scaling: emulator.scaling, phosphor: emulator.phosphor)
        view.show(emulator.frameImage)
        return view
    }

    func updateNSView(_ nsView: ScreenNSView, context: Context) {
        nsView.setDisplay(crt: emulator.crt, scaling: emulator.scaling, phosphor: emulator.phosphor)
        nsView.setApple(emulator.appleMode)
    }
}

final class ScreenNSView: NSView {
    var emulator: Emulator?
    private var link: CADisplayLink?
    private let screen = CALayer()
    /// The Metal renderer, while the CRT look or the Sharp scaling needs it.
    private var crt: CrtRenderer?
    /// Settings ▸ Display's choices, as last set.
    private var look = false
    private var scaling = Scaling.integer
    private var phosphor = Phosphor.colour
    /// The frame's size the picture is laid out for: the last frame shown's.
    private var mode = (width: Machine.videoWidth, height: Machine.videoHeight)
    /// Where the picture is now, in device pixels from the view's top left.
    private var placed = ScreenFit.Layout(picture: .zero, glass: .zero, scale: 1)
    /// The content size the window is fitted from: its first, or the one the person last dragged it to.
    private var preferred: CGSize?
    private var apple = false
    private var closing: NSObjectProtocol?
    private var cursorHidden = false
    /// The Command shortcuts' monitor (commandKey), while the view is in a window.
    private var keyMonitor: Any?

    override init(frame: NSRect) {
        super.init(frame: frame)
        wantsLayer = true
        layer?.backgroundColor = NSColor.black.cgColor
        screen.magnificationFilter = .nearest
        screen.minificationFilter = .linear
        screen.contentsGravity = .resize // the layer itself has the picture's shape (layout())
        screen.backgroundColor = NSColor.black.cgColor
        layer?.addSublayer(screen)
        setAccessibilityElement(true)
        setAccessibilityRole(.image)
        setAccessibilityIdentifier("screen")
        setAccessibilityLabel("The OO-1's screen")
    }

    /// "off", "dark" or "lit", read when asked (the UI tests'), from the card's last frame.
    override func accessibilityValue() -> Any? {
        guard let emulator, emulator.powered else { return "off" }
        let lit = emulator.machine.withVideoFrame { px in
            stride(from: 0, to: px.count, by: 4).contains { px[$0] | px[$0 + 1] | px[$0 + 2] != 0 }
        } ?? false
        return lit && emulator.frameImage != nil ? "lit" : "dark"
    }

    /// The UI tests' state (OOE_TEST_STATE=1), read when asked: what the machine has done, and whether the screen has
    /// the keys and the Mac's pointer is over the picture. Otherwise AppKit's own.
    override func accessibilityTitle() -> String? {
        guard Emulator.testStateOn, let emulator else { return super.accessibilityTitle() }
        let focus = window?.isKeyWindow == true && window?.firstResponder === self
        return emulator.testState(focus: focus, over: pointerOver)
    }

    /// The window's content fitted once, at the first layout, so the picture fills it at the start.
    private var shaped = false

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("not from a nib") }

    // MARK: the picture

    /// Settings ▸ Display's choices: the Metal layer made or dropped as the look or Sharp needs it, the Core
    /// Graphics layer the other way, and the picture laid out again; the window fitted again for a change of look.
    func setDisplay(crt on: Bool, scaling: Scaling, phosphor: Phosphor) {
        guard on != look || scaling != self.scaling || phosphor != self.phosphor else { return }
        let refit = on != look
        look = on
        self.scaling = scaling
        self.phosphor = phosphor
        let metal = on || scaling == .sharp
        if metal, crt == nil {
            do {
                let renderer = try CrtRenderer()
                renderer.apple = apple
                layer?.addSublayer(renderer.layer)
                crt = renderer
                screen.isHidden = true
                needsLayout = true
                if emulator?.frameImage != nil, let machine = emulator?.machine {
                    machine.withVideoFrame { renderer.upload($0, size: machine.videoSize) }
                }
            } catch {
                emulator?.failure = "The CRT look and Sharp scaling need Metal: \(error)"
                if on { emulator?.crt = false }
                if scaling == .sharp { emulator?.scaling = .integer }
                return
            }
        } else if !metal, let renderer = crt {
            renderer.layer.removeFromSuperlayer()
            crt = nil
            screen.isHidden = false
        }
        crt?.crt = on
        crt?.sharp = scaling == .sharp
        crt?.phosphor = phosphor
        setAccessibilityLabel(on ? "The OO-1's screen, CRT look" : "The OO-1's screen")
        layoutPicture()
        if refit { fitWindowSoon() }
    }

    /// Apple II mode: the IIe's picture cut from the frame.
    func setApple(_ on: Bool) {
        guard on != apple else { return }
        apple = on
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        screen.contentsRect = on ? Crt.applePicture : CGRect(x: 0, y: 0, width: 1, height: 1)
        CATransaction.commit()
        crt?.apple = on
        crt?.draw()
    }

    override func layout() {
        super.layout()
        if !shaped, window != nil, bounds.width > 0 {
            shaped = true
            // After this turn of the run loop: SwiftUI sets the window's frame (its default, or the one it
            // restores) once more after the first layout, and would undo a change made now.
            DispatchQueue.main.async { [weak self] in self?.shapeWindow() }
        }
        layoutPicture()
    }

    private func layoutPicture() {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        let scale = window?.backingScaleFactor ?? 2
        let view = CGSize(width: bounds.width * scale, height: bounds.height * scale)
        placed = ScreenFit.layout(view: view, frame: mode, scaling: scaling, crt: look)
        // The layer's geometry is the view's, from the bottom left.
        let r = placed.picture
        screen.frame = CGRect(x: r.minX / scale, y: (view.height - r.maxY) / scale, width: r.width / scale,
                              height: r.height / scale)
        if let crt {
            crt.layer.frame = bounds
            crt.layer.contentsScale = scale
            crt.layer.drawableSize = view
            crt.layout = placed
            crt.points = scale
        }
        CATransaction.commit()
        crt?.draw()
    }

    /// The window fitted again after this turn of the run loop (not while a frame or a layout is going on).
    private func fitWindowSoon() {
        guard shaped else { return }
        DispatchQueue.main.async { [weak self] in self?.fitWindow() }
    }

    /// The window's content made a whole multiple of the mode (ScreenFit.windowFit), the top left kept and the window
    /// kept on the screen; left as it is in full screen, while the person drags it, or when no multiple fits.
    private func fitWindow() {
        guard let window, let display = window.screen, !window.styleMask.contains(.fullScreen), !inLiveResize,
              bounds.width > 0 else { return }
        let preferred = self.preferred ?? bounds.size
        self.preferred = preferred
        // What the window has besides this view (its title bar and toolbar), which the screen must have room for too.
        let chrome = CGSize(width: window.frame.width - bounds.width, height: window.frame.height - bounds.height)
        let visible = display.visibleFrame
        let room = CGSize(width: visible.width - chrome.width, height: visible.height - chrome.height)
        guard let want = ScreenFit.windowFit(preferred: preferred, frame: mode, backing: window.backingScaleFactor,
                                             room: room, crt: look) else { return }
        let grow = CGSize(width: want.width - bounds.width, height: want.height - bounds.height)
        guard abs(grow.width) >= 0.5 || abs(grow.height) >= 0.5 else { return }
        var frame = window.frame
        frame.size.width += grow.width
        frame.size.height += grow.height
        frame.origin.y -= grow.height
        if frame.maxX > visible.maxX { frame.origin.x = max(visible.minX, visible.maxX - frame.width) }
        if frame.minY < visible.minY { frame.origin.y = visible.minY }
        if frame.maxY > visible.maxY { frame.origin.y = visible.maxY - frame.height }
        window.setFrame(frame, display: true)
    }

    /// At the first layout: the window fitted; if no multiple fits, its height set so the view is 4:3 at its width
    /// (the top left kept), as the app before 1.8 did.
    private func shapeWindow() {
        guard let window, !window.styleMask.contains(.fullScreen), !inLiveResize else { return }
        let before = window.frame
        fitWindow()
        guard window.frame == before else { return }
        let want = (bounds.width * CGFloat(mode.height) / CGFloat(mode.width)).rounded()
        let grow = want - bounds.height
        guard abs(grow) >= 1 else { return }
        var frame = window.frame
        frame.size.height += grow
        frame.origin.y -= grow
        window.setFrame(frame, display: true)
    }

    override func viewDidEndLiveResize() {
        super.viewDidEndLiveResize()
        preferred = bounds.size // the person's size: the next fit starts from it
    }

    func show(_ image: CGImage?) {
        // A new screen mode: the picture laid out for it, and the window fitted to it.
        if image != nil, let size = emulator?.machine.videoSize, size != mode, size.width > 0, size.height > 0 {
            mode = size
            layoutPicture()
            fitWindowSoon()
        }
        if let crt {
            // The card's own buffer, straight into the texture (it is good until the next run).
            if image != nil, let machine = emulator?.machine {
                machine.withVideoFrame { crt.upload($0, size: machine.videoSize) }
            } else {
                crt.clear()
            }
            crt.draw()
            return
        }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        screen.contents = image
        CATransaction.commit()
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        link?.invalidate()
        link = nil
        if let closing { NotificationCenter.default.removeObserver(closing) }
        closing = nil
        if let keyMonitor { NSEvent.removeMonitor(keyMonitor) }
        keyMonitor = nil
        guard let window else { return }
        // Before the menus: an event a local monitor returns nil for goes no further.
        keyMonitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
            nonisolated(unsafe) let e = event // AppKit calls monitors on the main thread
            let taken = MainActor.assumeIsolated { self?.commandKey(e) == true }
            return taken ? nil : event
        }
        guardClose(window)
        // The machine's window closing takes the others (the terminal, the debugger) with it, so the last window
        // closes and the app quits (AppDelegate): the machine never runs on with only a side window open.
        closing = NotificationCenter.default.addObserver(forName: NSWindow.willCloseNotification, object: window, queue: .main) { _ in
            MainActor.assumeIsolated {
                for other in NSApp.windows where other !== window && other.isVisible && other.styleMask.contains(.titled) {
                    other.close()
                }
            }
        }
        let link = displayLink(target: self, selector: #selector(tick))
        link.add(to: .main, forMode: .common)
        self.link = link
        window.makeFirstResponder(self)
        layoutPicture()
    }

    override func viewDidChangeBackingProperties() {
        super.viewDidChangeBackingProperties()
        layoutPicture()
    }

    @objc private func tick(_ link: CADisplayLink) {
        if let window, !(window.delegate is CloseGuard) { guardClose(window) } // SwiftUI set its own again
        emulator?.frame()
    }

    /// The machine's window closes only by quitting: its close button and ⌘W ask the app to quit, and the app's
    /// delegate asks about changes that can't be saved. Don't Quit leaves the window open and the machine running.
    private var closeGuard: CloseGuard?

    private func guardClose(_ window: NSWindow) {
        if let closeGuard, window.delegate === closeGuard { return }
        let g = CloseGuard(inner: window.delegate)
        closeGuard = g
        window.delegate = g
    }

    // MARK: the keyboard

    override var acceptsFirstResponder: Bool { true }

    private func modifiers(_ event: NSEvent) -> KeyModifiers {
        var m: KeyModifiers = []
        // While the left Shift is joystick 2's fire, keys go unshifted (the right Shift still shifts).
        let rightShift = event.modifierFlags.rawValue & 0x4 != 0 // NX_DEVICERSHIFTKEYMASK
        if event.modifierFlags.contains(.shift) && (!(emulator?.joysticks.shiftTaken ?? false) || rightShift) { m.insert(.shift) }
        if event.modifierFlags.contains(.control) { m.insert(.control) }
        if event.modifierFlags.contains(.option) { m.insert(.option) }
        if event.modifierFlags.contains(.command) { m.insert(.command) }
        if event.modifierFlags.contains(.capsLock) { m.insert(.capsLock) }
        return m
    }

    override func keyDown(with event: NSEvent) {
        guard let emulator, emulator.powered else { return }
        let mods = modifiers(event)
        if emulator.joysticks.keyDown(keyCode: event.keyCode, shortcut: !mods.isDisjoint(with: [.command, .control, .option])) {
            return
        }
        if !emulator.keyboard.down(keyCode: event.keyCode, modifiers: mods) {
            super.keyDown(with: event)
        }
    }

    /// A Command shortcut Settings ▸ Keyboard sends to the machine, while this view has the keys: sent as that
    /// Control key (a repeat too, as another press); or a Command- or Option-arrow it sends as Home, End, Page Up,
    /// Page Down or Ctrl+← and →, Shift kept. @return true if the machine took it (the menus don't see it)
    private func commandKey(_ event: NSEvent) -> Bool {
        guard let window, event.window === window, window.isKeyWindow, window.firstResponder === self,
              let emulator, emulator.powered else { return false }
        let flags = event.modifierFlags
        var mods: KeyModifiers = []
        if flags.contains(.shift) { mods.insert(.shift) }
        if flags.contains(.control) { mods.insert(.control) }
        if flags.contains(.option) { mods.insert(.option) }
        if flags.contains(.command) { mods.insert(.command) }
        if let press = emulator.arrowKeys.press(keyCode: event.keyCode, modifiers: mods) {
            return emulator.keyboard.arrow(press)
        }
        guard let letter = emulator.commandKeys.control(for: event.charactersIgnoringModifiers, modifiers: mods) else { return false }
        return emulator.keyboard.control(letter)
    }

    override func keyUp(with event: NSEvent) {
        guard let emulator else { return }
        if emulator.joysticks.keyUp(keyCode: event.keyCode) { return }
        if !emulator.keyboard.up(keyCode: event.keyCode) { super.keyUp(with: event) }
    }

    override func flagsChanged(with event: NSEvent) {
        guard let emulator, emulator.powered else { return }
        let flag: NSEvent.ModifierFlags? = switch event.keyCode {
        case 0x38, 0x3C: .shift
        case 0x3B, 0x3E: .control
        case 0x3A, 0x3D: .option
        case 0x37, 0x36: .command
        default: nil // Caps Lock (0x39) among them: the Mac's own, never sent
        }
        guard let flag else { return }
        // The left Shift is joystick 2's fire while the keys are on (its own bit, NX_DEVICELSHIFTKEYMASK).
        if event.keyCode == 0x38, emulator.joysticks.shift(isDown: event.modifierFlags.rawValue & 0x2 != 0) { return }
        emulator.keyboard.modifier(keyCode: event.keyCode, isDown: event.modifierFlags.contains(flag))
    }

    override func resignFirstResponder() -> Bool {
        emulator?.keyboard.releaseAll()
        emulator?.joysticks.releaseKeys()
        return super.resignFirstResponder()
    }

    // MARK: the mouse

    private var tracking: NSTrackingArea?

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        if let tracking { removeTrackingArea(tracking) }
        let area = NSTrackingArea(rect: .zero, options: [.mouseMoved, .mouseEnteredAndExited, .activeInKeyWindow, .inVisibleRect],
                                  owner: self, userInfo: nil)
        addTrackingArea(area)
        tracking = area
    }

    /// The event's point on the frame (its size now: the card's mode's), and whether it is on the picture.
    private func picturePoint(_ event: NSEvent) -> (x: Int, y: Int, inside: Bool) {
        let p = convert(event.locationInWindow, from: nil)
        let scale = window?.backingScaleFactor ?? 2
        let device = CGPoint(x: p.x * scale, y: (bounds.height - p.y) * scale) // from the top left, as the layout's
        return ScreenFit.picturePoint(device, picture: placed.picture, frame: mode)
    }

    /// Bit 0 left, 1 right, 2 middle: the Mac's pressed buttons are HID's order.
    private var buttons: UInt8 { UInt8(truncatingIfNeeded: NSEvent.pressedMouseButtons & 7) }

    /// The Mac's pointer is over the picture, as the last mouse event had it (the UI tests' state).
    private var pointerOver = false

    private func mouse(_ event: NSEvent) {
        guard let emulator else { return }
        let p = picturePoint(event)
        pointerOver = p.inside
        if p.inside || NSEvent.pressedMouseButtons != 0 { emulator.mouse(x: p.x, y: p.y, size: mode, buttons: buttons) }
        // A program drawing its own pointer: the Mac's hides over the picture, so one shows.
        let hide = p.inside && emulator.machineHasPointer
        if hide != cursorHidden {
            cursorHidden = hide
            if hide { NSCursor.hide() } else { NSCursor.unhide() }
        }
    }

    override func mouseMoved(with event: NSEvent) { mouse(event) }
    override func mouseDragged(with event: NSEvent) { mouse(event) }
    override func rightMouseDragged(with event: NSEvent) { mouse(event) }
    override func otherMouseDragged(with event: NSEvent) { mouse(event) }
    override func mouseDown(with event: NSEvent) {
        window?.makeFirstResponder(self)
        mouse(event)
    }
    override func mouseUp(with event: NSEvent) { mouse(event) }
    override func rightMouseDown(with event: NSEvent) { mouse(event) } // the right button is the machine's
    override func rightMouseUp(with event: NSEvent) { mouse(event) }
    override func otherMouseDown(with event: NSEvent) { mouse(event) }
    override func otherMouseUp(with event: NSEvent) { mouse(event) }

    // The move that brings the pointer onto the view comes as mouseEntered alone, not mouseMoved too: when the Mac's
    // pointer arrives in one move (a quick hand, or moves coalesced while a frame keeps the main thread busy), that
    // point is the only one, and the machine's pointer stayed where it was until the next move.
    override func mouseEntered(with event: NSEvent) { mouse(event) }
    override func mouseExited(with event: NSEvent) {
        pointerOver = false
        if cursorHidden {
            cursorHidden = false
            NSCursor.unhide()
        }
    }

    private var scrolled: CGFloat = 0

    override func scrollWheel(with event: NSEvent) {
        guard picturePoint(event).inside, event.scrollingDeltaY != 0 else { return }
        // A step a notch, or a trackpad's every 12 points; down is the page's way (a browser's deltaY is the
        // Mac's, negated).
        scrolled += event.scrollingDeltaY
        let notch: CGFloat = event.hasPreciseScrollingDeltas ? 12 : 0.1
        guard abs(scrolled) >= notch else { return }
        emulator?.mouseWheel(scrolled > 0 ? -1 : 1)
        scrolled = 0
    }
}

/// The machine's window's delegate in front of SwiftUI's: everything goes on to SwiftUI's, but for the question
/// whether the window may close, which is the app's whether it may quit (AppDelegate.applicationShouldTerminate).
/// The window never closes by itself: quitting takes it, and refusing the quit keeps it as it was.
@MainActor
final class CloseGuard: NSObject, NSWindowDelegate {
    /// SwiftUI's own, kept (the window holds its delegate weakly). Only read, and only for the runtime's questions.
    nonisolated(unsafe) private let inner: NSWindowDelegate?

    init(inner: NSWindowDelegate?) {
        self.inner = inner
    }

    func windowShouldClose(_ sender: NSWindow) -> Bool {
        // After this returns: the close button's click (or ⌘W) is over before the quit's alert shows.
        DispatchQueue.main.async { NSApp.terminate(nil) }
        return false
    }

    nonisolated override func responds(to aSelector: Selector!) -> Bool {
        super.responds(to: aSelector) || (inner?.responds(to: aSelector) ?? false)
    }

    nonisolated override func forwardingTarget(for aSelector: Selector!) -> Any? {
        inner?.responds(to: aSelector) == true ? inner : super.forwardingTarget(for: aSelector)
    }
}
