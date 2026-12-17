// Input.swift — the USB card's mouse and the serial card's joysticks from this Mac, as the web page takes them.
//
// The mouse (main.ts, wasm-port.ts's sendMouse): where the pointer is on the picture, in its 640 x 480, the buttons
// (left, right, middle: bits 0-2) and the wheel's steps go to the USB card. While a program has the mouse in
// absolute mode (MCTRL bit 0) the point is scaled to the card's limits (MAXX, MAXY), so the program's pointer is
// under the Mac's whatever space it set, and the Mac's pointer is hidden over the picture, so one pointer shows.
// In relative mode only the movement counts. Not in Apple II mode, where the picture is the IIe's.
//
// The joysticks: both of the page's ways. Game controllers (the GameController framework: any pad macOS knows,
// Xbox, PlayStation, MFi): each takes the lowest free stick and keeps it until it disconnects; a direction is
// the left stick past half way or the d-pad, and any face button (A, B, X, Y) is fire, as a 2600 stick's one
// button. And the keys (Machine ▸ Joystick Keys, off by default, remembered): joystick 1 the arrows and Space,
// joystick 2 W A S D and the left Shift (OOEKit's Joysticks, which keeps who has a key until it is let go).
// Controllers are read each frame, and only changes go to the machine.
//
// The OO-2's USB card's four gamepads, from the same controllers: each is the lowest free number until it
// disconnects, and is a joystick too, as above, so a program finds it whichever it reads. The left stick past half
// way is the d-pad; the face buttons go by place as on a SNES-style pad, the card's set (A right, B below, X above, Y
// left; GameController names them by an Xbox pad's places), then the shoulders, Start the menu button and Select the
// options one.
// The keys drive only the joysticks. Every frame sends every pad (the card notes only a change), so that another
// machine loaded has them too.

import AppKit
import GameController
import OOEKit

/// The game controllers, each on a stick, and each one of the USB card's gamepads.
@MainActor
final class GamePads {
    /// A controller's stick, by the controller.
    private var sticks: [ObjectIdentifier: Int] = [:]
    /// Their names, for the menu ("Joystick 1: Xbox Wireless Controller").
    private(set) var names: [Int: String] = [:]
    /// The USB card's gamepads' numbers.
    private var numbers = PadNumbers<ObjectIdentifier>()

    /// Read every controller, and give the sticks and the USB card's gamepads what they press.
    func poll(_ joysticks: Joysticks, _ machine: Machine) {
        let pads = GCController.controllers().filter { $0.extendedGamepad != nil || $0.microGamepad != nil }
        let present = Set(pads.map(ObjectIdentifier.init))
        for (id, n) in sticks where !present.contains(id) { // gone: its stick is free, and let go
            sticks[id] = nil
            names[n] = nil
            joysticks.setPad(n, [])
        }
        for pad in pads {
            let id = ObjectIdentifier(pad)
            if sticks[id] == nil {
                guard let free = [0, 1].first(where: { n in !sticks.values.contains(n) }) else { continue }
                sticks[id] = free
                names[free] = pad.vendorName ?? "Game controller"
            }
            joysticks.setPad(sticks[id]!, Self.bits(pad))
        }
        for n in numbers.update(pads.map(ObjectIdentifier.init)) { machine.unplugPad(n) }
        guard machine.hasPads else { return }
        for pad in pads {
            if let n = numbers.number(of: ObjectIdentifier(pad)) { machine.setPad(n, Self.usbBits(pad)) }
        }
    }

    /// A controller's buttons as the USB card has them.
    static func usbBits(_ pad: GCController) -> PadBits {
        var b = PadBits(directions: bits(pad))
        func add(_ button: GCControllerButtonInput?, _ bit: PadBits) {
            if button?.isPressed == true { b.insert(bit) }
        }
        if let g = pad.extendedGamepad {
            add(g.buttonB, .a) // the right
            add(g.buttonA, .b) // below
            add(g.buttonY, .x) // above
            add(g.buttonX, .y) // left
            add(g.leftShoulder, .l)
            add(g.rightShoulder, .r)
            add(g.buttonOptions, .select)
            add(g.buttonMenu, .start)
        } else if let g = pad.microGamepad {
            add(g.buttonA, .b)
            add(g.buttonX, .y)
            add(g.buttonMenu, .start)
        }
        return b
    }

    static func bits(_ pad: GCController) -> StickBits {
        if let g = pad.extendedGamepad {
            return Joysticks.padBits(
                x: g.leftThumbstick.xAxis.value, y: g.leftThumbstick.yAxis.value,
                up: g.dpad.up.isPressed, down: g.dpad.down.isPressed, left: g.dpad.left.isPressed, right: g.dpad.right.isPressed,
                fire: g.buttonA.isPressed || g.buttonB.isPressed || g.buttonX.isPressed || g.buttonY.isPressed)
        }
        if let g = pad.microGamepad {
            return Joysticks.padBits(
                x: 0, y: 0, up: g.dpad.up.isPressed, down: g.dpad.down.isPressed, left: g.dpad.left.isPressed,
                right: g.dpad.right.isPressed, fire: g.buttonA.isPressed || g.buttonX.isPressed)
        }
        return []
    }
}

extension Emulator {
    static let joystickKeysKey = "joystickKeys"

    /// The joysticks' keys on or off, remembered.
    func setJoystickKeys(_ on: Bool) {
        joysticks.keysOn = on
        UserDefaults.standard.set(on, forKey: Self.joystickKeysKey)
        objectWillChange.send()
    }

    /// The mouse at a point on the 640 x 480 picture, with the buttons held (nil: unchanged).
    func mouse(x: Int, y: Int, buttons: UInt8?) {
        guard powered, !appleMode, machine.hasUsb else { return }
        machine.usbMouseAt(pictureX: x, y: y)
        if let buttons { machine.usbMouseButtons(buttons) }
    }

    func mouseWheel(_ steps: Int32) {
        guard powered, !appleMode, machine.hasUsb, steps != 0 else { return }
        machine.usbMouseWheel(steps)
    }

    /// The program draws its own pointer: the Mac's is hidden over the picture.
    var machineHasPointer: Bool { powered && !appleMode && machine.programDrawsPointer }
}
