// Input.swift — the USB card's mouse and the serial card's joysticks from this Mac, as the web page takes them.
//
// The mouse (main.ts, wasm-port.ts's sendMouse): where the pointer is on the picture, in its 640 x 480, the buttons
// (left, right, middle: bits 0-2) and the wheel's steps go to the USB card. While a program has the mouse in
// absolute mode (MCTRL bit 0) the point is scaled to the card's limits (MAXX, MAXY), so the program's pointer is
// under the Mac's whatever space it set, and the Mac's pointer is hidden over the picture, so one pointer shows.
// In relative mode only the movement counts. Not in Apple II mode, where the picture is the IIe's.
//
// The joysticks: both of the page's ways. Game controllers (the GameController framework: any pad macOS knows,
// Xbox, PlayStation, MFi): each takes the lowest free stick and keeps it until it disconnects, or the stick set for
// it in Settings ▸ Controllers; a direction is the left stick past half way or the d-pad, and any face button (A, B,
// X, Y) is fire, as a 2600 stick's one button. And the keys (Machine ▸ Joystick Keys, off by default, remembered):
// joystick 1 the arrows and Space, joystick 2 W A S D and the left Shift (OOEKit's Joysticks, which keeps who has a
// key until it is let go). Controllers are read each frame, the power on or off, and only changes go to the machine.
//
// The OO-2's USB card's four gamepads, from the same controllers: each is the lowest free number until it
// disconnects, or the one set for it in Settings ▸ Controllers (OOEKit's Controllers.swift: remembered by the
// controller, with its face buttons by place or by letter and its buttons remapped), and is a joystick too, as
// above, so a program finds it whichever it reads. The left stick past half way is the d-pad; by default the face
// buttons go by place as on a SNES-style pad, the card's set (A right, B below, X above, Y left; GameController
// names them by an Xbox pad's places), then the shoulders, Start the menu button and Select the options one.
// The keys drive only the joysticks. Every frame sends every pad (the card notes only a change), so that another
// machine loaded has them too.
//
// OOE_FAKE_CONTROLLERS (the UI tests: there is no controller on the test Mac) puts in controllers that aren't there,
// read through the same seam as real ones: their names, split by ";", each with "=" and the buttons it holds
// ("Pad A=east,up"); and the settings start empty and are not kept.

import AppKit
import GameController
import OOEKit

/// What tells connected controllers apart: GameController's object, or a fake's place in the list.
enum PadHandle: Hashable, Sendable {
    case real(ObjectIdentifier), fake(Int)
}

/// One controller as read this frame.
struct ControllerReading: Sendable {
    var handle: PadHandle
    var name: String
    var pressed: Set<ControllerButton>
    /// The left stick, x right and y up, -1 to 1.
    var x: Float = 0, y: Float = 0
}

/// A connected controller, as Settings ▸ Controllers shows it.
struct ControllerInfo: Equatable, Identifiable {
    var id: String
    var name: String
    var gamepad: Int?
    var joystick: Int?
    var pressed: Set<ControllerButton>
    /// What the USB card's gamepad has from it now.
    var bits: PadBits
}

/// The game controllers, each on a stick, and each one of the USB card's gamepads.
@MainActor
final class GamePads: ObservableObject {
    /// The connected controllers, for Settings ▸ Controllers (changed only when something on them does).
    @Published private(set) var connected: [ControllerInfo] = []
    /// Each remembered controller's setting (Settings ▸ Controllers), kept in UserDefaults.
    @Published var settings: ControllerSettings {
        didSet { if Self.fakes == nil { settings.save(to: .standard) } }
    }
    private var ids = ControllerIDs<PadHandle>()
    /// The sticks' numbers and the USB card's gamepads'.
    private var sticks = PadNumbers<String>(count: 2)
    private var numbers = PadNumbers<String>(count: 4)

    nonisolated static let fakes: [ControllerReading]? = {
        guard let v = ProcessInfo.processInfo.environment["OOE_FAKE_CONTROLLERS"], !v.isEmpty else { return nil }
        return v.split(separator: ";").enumerated().map { i, entry in
            let parts = entry.split(separator: "=", maxSplits: 1)
            let held = parts.count > 1 ? parts[1].split(separator: ",").compactMap { ControllerButton(rawValue: String($0)) } : []
            return ControllerReading(handle: .fake(i), name: String(parts.first ?? ""), pressed: Set(held))
        }
    }()

    init() {
        settings = Self.fakes == nil ? ControllerSettings(defaults: .standard) : ControllerSettings()
    }

    /// Read every controller, and give the sticks and the USB card's gamepads what they press.
    func poll(_ joysticks: Joysticks, _ machine: Machine) {
        let pads = Self.fakes ?? GCController.controllers().compactMap(Self.reading)
        let present = ids.update(pads.map { ($0.handle, $0.name) })
        let setting = settings
        for n in sticks.update(present, slot: { setting[$0].joystick }) { joysticks.setPad(n, []) } // gone: let go
        for n in numbers.update(present, slot: { setting[$0].gamepad }) { machine.unplugPad(n) }
        var now: [ControllerInfo] = []
        for (id, pad) in zip(present, pads) {
            let stick = sticks.number(of: id), number = numbers.number(of: id)
            let bits = setting[id].map(pad.pressed, stick: Joysticks.padBits(x: pad.x, y: pad.y, up: false, down: false,
                                                                               left: false, right: false, fire: false))
            if let stick { joysticks.setPad(stick, Self.stickBits(pad)) }
            if let number, machine.hasPads { machine.setPad(number, bits) }
            now.append(ControllerInfo(id: id, name: pad.name, gamepad: number, joystick: stick, pressed: pad.pressed, bits: bits))
        }
        if now != connected { connected = now }
    }

    /// Settings ▸ Controllers: gamepad `slot` for a controller, another that has the number getting its own.
    func setGamepad(_ id: String, _ slot: Slot) {
        let holder = connected.first { c in c.id != id && slot == c.gamepad.map(Slot.number) }?.id
        settings.setGamepad(id, slot, current: numbers.number(of: id), holder: holder)
    }

    func setJoystick(_ id: String, _ slot: Slot) {
        let holder = connected.first { c in c.id != id && slot == c.joystick.map(Slot.number) }?.id
        settings.setJoystick(id, slot, current: sticks.number(of: id), holder: holder)
    }

    /// A joystick's bits: the d-pad or the left stick past half way, and any face button fire.
    static func stickBits(_ pad: ControllerReading) -> StickBits {
        let p = pad.pressed
        return Joysticks.padBits(x: pad.x, y: pad.y, up: p.contains(.up), down: p.contains(.down), left: p.contains(.left),
                                 right: p.contains(.right), fire: !p.isDisjoint(with: ControllerButton.face))
    }

    /// A GameController controller's buttons by place (nil: one with no gamepad, a remote's motion alone).
    static func reading(_ pad: GCController) -> ControllerReading? {
        var pressed = Set<ControllerButton>()
        func add(_ button: GCControllerButtonInput?, _ b: ControllerButton) {
            if button?.isPressed == true { pressed.insert(b) }
        }
        let name = [pad.productCategory, pad.vendorName ?? "Game controller"].filter { !$0.isEmpty }.joined(separator: ": ")
        if let g = pad.extendedGamepad {
            add(g.buttonA, .south)
            add(g.buttonB, .east)
            add(g.buttonX, .west)
            add(g.buttonY, .north)
            add(g.leftShoulder, .l1)
            add(g.rightShoulder, .r1)
            add(g.leftTrigger, .l2)
            add(g.rightTrigger, .r2)
            add(g.buttonOptions, .select)
            add(g.buttonMenu, .start)
            add(g.leftThumbstickButton, .l3)
            add(g.rightThumbstickButton, .r3)
            add(g.buttonHome, .home)
            add(g.dpad.up, .up)
            add(g.dpad.down, .down)
            add(g.dpad.left, .left)
            add(g.dpad.right, .right)
            return ControllerReading(handle: .real(ObjectIdentifier(pad)), name: name, pressed: pressed,
                                     x: g.leftThumbstick.xAxis.value, y: g.leftThumbstick.yAxis.value)
        }
        if let g = pad.microGamepad {
            add(g.buttonA, .south)
            add(g.buttonX, .west)
            add(g.buttonMenu, .start)
            add(g.dpad.up, .up)
            add(g.dpad.down, .down)
            add(g.dpad.left, .left)
            add(g.dpad.right, .right)
            return ControllerReading(handle: .real(ObjectIdentifier(pad)), name: name, pressed: pressed)
        }
        return nil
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

    /// The mouse at a point on the picture, a frame `size` pixels big (the card's mode's: 640 x 480, or the OO-2's
    /// 800 x 600), with the buttons held (nil: unchanged).
    func mouse(x: Int, y: Int, size: (width: Int, height: Int), buttons: UInt8?) {
        guard powered, !appleMode, machine.hasUsb else { return }
        let at = machine.usbMouseAt(pictureX: x, y: y, size: size)
        mouseSent = machine.usbMouseAbsolute ? at : nil
        if let buttons { machine.usbMouseButtons(buttons) }
    }

    func mouseWheel(_ steps: Int32) {
        guard powered, !appleMode, machine.hasUsb, steps != 0 else { return }
        machine.usbMouseWheel(steps)
    }

    /// The program draws its own pointer: the Mac's is hidden over the picture.
    var machineHasPointer: Bool { powered && !appleMode && machine.programDrawsPointer }
}
