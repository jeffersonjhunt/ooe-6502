// ControllersTests.swift — Settings ▸ Controllers' model (Kit/Controllers.swift, ooe-6502 issue 65): a remapped
// button reaches the OO-2's USB card as mapped (PAD0-PAD3 read by the ROM's monitor, as a program reads them); two
// controllers set to gamepads 1 and 2 in either order, kept through a reconnect and a relaunch (the settings written
// to a UserDefaults domain of the test's own and read back); controllers alike told apart.

import Foundation
import Testing

@testable import OOEKit

@Test func aRemappedButtonReachesTheUsbCardAsMapped() throws {
    let m = try openedOO2()
    _ = run(m, until: oo2Monitor, frames: 900)
    // Controller 1: face buttons by letter (its bottom one is A), and its right face button remapped to Start.
    var first = ControllerSetting()
    first.face = .byLetter
    first.setTarget(.east, .start)
    // Controller 2: the default, by place (its right face button is A), its left stick held left.
    let second = ControllerSetting()
    #expect(first.map([.south, .east]) == [.a, .start])
    #expect(second.map([.east], stick: [.left]) == [.a, .left])
    m.setPad(0, first.map([.south, .east]))
    m.setPad(1, second.map([.east], stick: [.left]))
    m.send("F8B040.F8B047\r")
    let said = run(m, until: "\r\n*", frames: 60)
    #expect(said.contains("F8B040: 10 08 14 00 00 00 00 00"), "\(said)")

    // Remapped to none, the button gives nothing; Reset to Default puts back by place and no remap.
    first.setTarget(.l1, [])
    #expect(first.map([.l1]).isEmpty)
    first.resetButtons()
    #expect(first == ControllerSetting() && first.map([.south, .east, .l1]) == [.b, .a, .l])
}

@Test func twoControllersGoToGamepadsOneAndTwoInEitherOrderThroughAReconnectAndARelaunch() throws {
    let suite = "ooe-controllers-test-\(UUID().uuidString)"
    let defaults = try #require(UserDefaults(suiteName: suite))
    defer { defaults.removePersistentDomain(forName: suite) }
    var settings = ControllerSettings()
    var pads = PadNumbers<String>()
    let sn30 = "8BitDo SN30 Pro", xbox = "Xbox One: Xbox Wireless Controller"
    _ = pads.update([sn30, xbox], slot: { settings[$0].gamepad })
    #expect(pads.number(of: sn30) == 0 && pads.number(of: xbox) == 1) // unset: the lowest free, as before

    // The Xbox pad set to gamepad 1: the SN30 Pro, which had it, gets the Xbox pad's 2.
    settings.setGamepad(xbox, .number(0), current: pads.number(of: xbox), holder: sn30)
    #expect(settings[xbox].gamepad == .number(0) && settings[sn30].gamepad == .number(1))
    #expect(pads.update([sn30, xbox], slot: { settings[$0].gamepad }) == [0, 1]) // both changed hands
    #expect(pads.number(of: xbox) == 0 && pads.number(of: sn30) == 1)

    // A reconnect: the Xbox pad goes, a third controller takes the free 1, and the Xbox pad back has it again.
    #expect(pads.update([sn30], slot: { settings[$0].gamepad }) == [0])
    _ = pads.update([sn30, "Other"], slot: { settings[$0].gamepad })
    #expect(pads.number(of: "Other") == 0)
    #expect(pads.update([sn30, "Other", xbox], slot: { settings[$0].gamepad }) == [0])
    #expect(pads.number(of: xbox) == 0 && pads.number(of: "Other") == 2 && pads.number(of: sn30) == 1)

    // A relaunch: kept, read back, the same numbers, whichever comes first.
    settings.save(to: defaults)
    let again = ControllerSettings(defaults: defaults)
    #expect(again == settings)
    var relaunched = PadNumbers<String>()
    _ = relaunched.update([sn30, xbox], slot: { again[$0].gamepad })
    #expect(relaunched.number(of: xbox) == 0 && relaunched.number(of: sn30) == 1)

    // And back the other way; and None leaves it without a gamepad.
    settings.setGamepad(sn30, .number(0), current: 1)
    #expect(settings[sn30].gamepad == .number(0) && settings[xbox].gamepad == .number(1))
    settings.setGamepad(xbox, .none, current: 1)
    _ = relaunched.update([sn30, xbox], slot: { settings[$0].gamepad })
    #expect(relaunched.number(of: sn30) == 0 && relaunched.number(of: xbox) == nil)
}

@Test func theButtonsSettingsAreKeptByController() throws {
    let suite = "ooe-controllers-test-\(UUID().uuidString)"
    let defaults = try #require(UserDefaults(suiteName: suite))
    defer { defaults.removePersistentDomain(forName: suite) }
    var settings = ControllerSettings()
    settings["Pad"].face = .byLetter
    settings["Pad"].setTarget(.r2, .start)
    settings["Pad"].joystick = .none
    settings["Plain"].face = .byPlace // the default: nothing kept for it
    #expect(settings.byID.keys.sorted() == ["Pad"])
    settings.save(to: defaults)
    let again = ControllerSettings(defaults: defaults)
    #expect(again["Pad"].target(.r2) == .start && again["Pad"].target(.south) == .a && again["Pad"].joystick == .none)
    #expect(again["Plain"] == ControllerSetting())
}

@Test func controllersAlikeAreToldApartByTheOrderTheyCameIn() {
    var ids = ControllerIDs<Int>()
    #expect(ids.update([(7, "Pad"), (3, "Pad"), (5, "Other")]) == ["Pad", "Pad #2", "Other"])
    #expect(ids.update([(3, "Pad"), (5, "Other")]) == ["Pad #2", "Other"]) // kept while it is there
    #expect(ids.update([(3, "Pad"), (9, "Pad")]) == ["Pad #2", "Pad"]) // the first free
}

@Test func aControllerKeepsItsGamepadNumberUntilItGoes() {
    var n = PadNumbers<String>()
    #expect(n.update(["p", "q", "r", "s", "t"]) == [])
    #expect(["p", "q", "r", "s"].map { n.number(of: $0) } == [0, 1, 2, 3] && n.number(of: "t") == nil)
    #expect(n.update(["q", "r", "s", "t"]) == [0])
    #expect(n.number(of: "t") == 0 && n.number(of: "q") == 1)
    #expect(PadBits(directions: [.up, .right, .fire]) == [.up, .right])
    var sticks = PadNumbers<String>(count: 2)
    _ = sticks.update(["a", "b", "c"], slot: { $0 == "a" ? .none : .auto })
    #expect(sticks.number(of: "a") == nil && sticks.number(of: "b") == 0 && sticks.number(of: "c") == 1)
}
