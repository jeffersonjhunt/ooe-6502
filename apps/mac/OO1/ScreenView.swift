// ScreenView.swift — the video card's frame on a layer, and the keyboard.
//
// The display is Core Graphics on Core Animation: each new 640 x 480 RGBA frame becomes a CGImage set as a
// layer's contents, scaled with nearest-neighbour filtering. The frame is finished on the CPU by the emulated
// card, so there is nothing for the GPU to compute; Core Animation already composites the layer on the GPU, and
// a Metal pipeline would only add a texture upload and shaders for the same picture. (A CRT shader, the page's
// look, is a reason for Metal later.)
//
// The view fills the window's content and is black; the picture's layer is the largest 4:3 rectangle that fits,
// centred, its edges on whole device pixels, so a window of another shape is letterboxed in black. The window
// opens with its content 4:3 (its height set from its width once, at the first layout), so the picture fills
// it exactly. With the power off the screen is dark.
//
// The view is the first responder for the keys: key down and up, and flagsChanged for the modifiers, go to
// the USB keyboard (OOEKit's UsbKeyboard, mapped as the page maps them). Command with a key is left to the
// menus. A display link (vsync) drives the emulator's frames. For the UI tests the view is an accessibility
// image, "screen", whose value is "off", "dark" (on, nothing drawn) or "lit".

import AppKit
import OOEKit
import SwiftUI

struct ScreenView: NSViewRepresentable {
    let emulator: Emulator

    func makeNSView(context: Context) -> ScreenNSView {
        let view = ScreenNSView()
        view.emulator = emulator
        emulator.onFrame = { [weak view] image in view?.show(image) }
        view.show(emulator.frameImage)
        return view
    }

    func updateNSView(_ nsView: ScreenNSView, context: Context) {}
}

final class ScreenNSView: NSView {
    var emulator: Emulator?
    private var link: CADisplayLink?
    private let screen = CALayer()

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

    /// The window's content made 4:3 once, from its width, so the picture fills it at the start.
    private var shaped = false

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("not from a nib") }

    override func layout() {
        super.layout()
        if !shaped, window != nil, bounds.width > 0 {
            shaped = true
            // After this turn of the run loop: SwiftUI sets the window's frame (its default, or the one it
            // restores) once more after the first layout, and would undo a change made now.
            DispatchQueue.main.async { [weak self] in self?.shapeWindow() }
        }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        screen.frame = pictureRect()
        CATransaction.commit()
    }

    /// The window's height set so the view is 4:3 at its width, the top left kept: the picture fills it.
    private func shapeWindow() {
        guard let window, !window.styleMask.contains(.fullScreen), !inLiveResize else { return }
        let want = (bounds.width * CGFloat(Machine.videoHeight) / CGFloat(Machine.videoWidth)).rounded()
        let grow = want - bounds.height
        guard abs(grow) >= 1 else { return }
        var frame = window.frame
        frame.size.height += grow
        frame.origin.y -= grow
        window.setFrame(frame, display: true)
    }

    /// The largest 4:3 rectangle in the bounds, centred, on whole device pixels.
    private func pictureRect() -> CGRect {
        let w = CGFloat(Machine.videoWidth), h = CGFloat(Machine.videoHeight)
        let scale = min(bounds.width / w, bounds.height / h)
        let size = CGSize(width: w * scale, height: h * scale)
        let rect = CGRect(x: bounds.midX - size.width / 2, y: bounds.midY - size.height / 2, width: size.width, height: size.height)
        return backingAlignedRect(rect, options: .alignAllEdgesNearest)
    }

    func show(_ image: CGImage?) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        screen.contents = image
        CATransaction.commit()
    }

    private var closing: NSObjectProtocol?

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        link?.invalidate()
        link = nil
        if let closing { NotificationCenter.default.removeObserver(closing) }
        closing = nil
        guard let window else { return }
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
    }

    @objc private func tick(_ link: CADisplayLink) { emulator?.frame() }

    // MARK: the keyboard

    override var acceptsFirstResponder: Bool { true }

    private func modifiers(_ event: NSEvent) -> KeyModifiers {
        var m: KeyModifiers = []
        if event.modifierFlags.contains(.shift) { m.insert(.shift) }
        if event.modifierFlags.contains(.control) { m.insert(.control) }
        if event.modifierFlags.contains(.option) { m.insert(.option) }
        if event.modifierFlags.contains(.command) { m.insert(.command) }
        return m
    }

    override func keyDown(with event: NSEvent) {
        guard let emulator, emulator.powered else { return }
        if !emulator.keyboard.down(keyCode: event.keyCode, modifiers: modifiers(event)) {
            super.keyDown(with: event)
        }
    }

    override func keyUp(with event: NSEvent) {
        guard let emulator else { return }
        if !emulator.keyboard.up(keyCode: event.keyCode) { super.keyUp(with: event) }
    }

    override func flagsChanged(with event: NSEvent) {
        guard let emulator, emulator.powered else { return }
        let flag: NSEvent.ModifierFlags? = switch event.keyCode {
        case 0x38, 0x3C: .shift
        case 0x3B, 0x3E: .control
        case 0x3A, 0x3D: .option
        case 0x37, 0x36: .command
        case 0x39: .capsLock
        default: nil
        }
        guard let flag else { return }
        emulator.keyboard.modifier(keyCode: event.keyCode, isDown: event.modifierFlags.contains(flag))
    }

    override func resignFirstResponder() -> Bool {
        emulator?.keyboard.releaseAll()
        return super.resignFirstResponder()
    }
}
