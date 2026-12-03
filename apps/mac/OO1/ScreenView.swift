// ScreenView.swift — the video card's frame on a layer, and the keyboard.
//
// The display is Core Graphics on Core Animation: each new 640 x 480 RGBA frame becomes a CGImage set as a
// layer's contents, scaled to the window with nearest-neighbour filtering. The frame is finished on the CPU
// by the emulated card, so there is nothing for the GPU to compute; Core Animation already composites the
// layer on the GPU, and a Metal pipeline would only add a texture upload and shaders for the same picture.
// (A CRT shader, the page's look, is a reason for Metal later.)
//
// The view is the first responder for the keys: key down and up, and flagsChanged for the modifiers, go to
// the USB keyboard (OOEKit's UsbKeyboard, mapped as the page maps them). Command with a key is left to the
// menus. A display link (vsync) drives the emulator's frames.

import AppKit
import OOEKit
import SwiftUI

struct ScreenView: NSViewRepresentable {
    let emulator: Emulator

    func makeNSView(context: Context) -> ScreenNSView {
        let view = ScreenNSView()
        view.emulator = emulator
        emulator.onFrame = { [weak view] image in view?.show(image) }
        if let image = emulator.frameImage { view.show(image) }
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
        screen.contentsGravity = .resizeAspect
        layer?.addSublayer(screen)
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("not from a nib") }

    override func layout() {
        super.layout()
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        screen.frame = bounds
        CATransaction.commit()
    }

    func show(_ image: CGImage) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        screen.contents = image
        CATransaction.commit()
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        link?.invalidate()
        link = nil
        guard window != nil else { return }
        let link = displayLink(target: self, selector: #selector(tick))
        link.add(to: .main, forMode: .common)
        self.link = link
        window?.makeFirstResponder(self)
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
