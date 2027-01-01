// OOEUITests.swift — the app driven as a person drives it (XCUITest, macOS): it starts to a lit screen, the power
// goes off and on, the serial terminal shows the BIOS's greeting and takes typing and closes with the machine's
// window, an SD card's file gets the machine's writes when the card is ejected, the menu bar names the app, and the
// About box shows its title, its version (with "beta" in a pre-release) and the products' statement whole; Settings ▸
// Controllers sets which controller is which gamepad, and its picture shows a held button as the mapping has it; Machine
// ▸ Debug Lines opens the Debug window with its controls; and Settings ▸ Display's CRT Look, Scaling and Phosphor are
// kept through a quit. (Stage 2b's pieces are in
// OOEStage2bUITests.swift.)
//
// The apple-xcodebuild skill's rules for macOS UI tests: click, never tap; setup through launchEnvironment (an
// unknown launch argument would be a file to open); and -ApplePersistenceIgnoreState YES, so a run that ended
// with no window doesn't start the next with none. Menus, not toolbar buttons, drive the app: a menu item's
// title is stable where a toolbar may fold into its overflow. No pixels are compared: the screen says "off",
// "dark" or "lit" as its accessibility value.

import AppKit
import XCTest

@MainActor
final class OOEUITests: XCTestCase {
    private func launch(environment: [String: String] = [:]) -> XCUIApplication {
        continueAfterFailure = false
        let app = XCUIApplication()
        app.launchArguments += ["-ApplePersistenceIgnoreState", "YES"]
        // The OO-1: the app opens the OO-2 at launch (the owner, 2026-12-09), so these name the machine they drive.
        app.launchEnvironment = ["OOE_MACHINE": "oo1"].merging(testStateOn) { $1 }.merging(environment) { $1 }
        app.launch()
        addTeardownBlock { @MainActor in app.terminate() }
        return app
    }

    /// Poll `condition` until it holds or `timeout` seconds pass.
    private func eventually(_ timeout: Double = 20, _ condition: () -> Bool) -> Bool {
        let end = Date().addingTimeInterval(timeout)
        while Date() < end {
            if condition() { return true }
            RunLoop.current.run(until: Date().addingTimeInterval(0.25)) // the poll's interval
        }
        return condition()
    }

    private func menu(_ app: XCUIApplication, _ item: String) {
        let machine = app.menuBars.menuBarItems["Machine"]
        machine.click()
        machine.menuItems[item].click() // the Machine menu's: the Window menu names the terminal's window too
    }

    private func screenValue(_ app: XCUIApplication) -> String {
        app.images["screen"].value as? String ?? ""
    }

    private func terminalText(_ app: XCUIApplication) -> String {
        app.textViews["terminal"].value as? String ?? ""
    }

    private func openTerminal(_ app: XCUIApplication) -> XCUIElement {
        menu(app, "COM1 Terminal")
        let terminal = app.textViews["terminal"]
        XCTAssertTrue(terminal.waitForExistence(timeout: 10))
        return terminal
    }

    /// Machine ▸ Debug Lines (⇧⌘L, ooe-6502 issue 63): the Debug window, with its levels, program, Find, Pause, Clear and
    /// Save…, and its footer. The OO-1's OODOS sends no debug lines, so it has none: its lines are the unit tests'
    /// (DebugChannelTests.swift). A level's button changes what the footer says shows; Pause says it is paused.
    func testTheDebugWindowOpensFromTheMachineMenuWithItsControls() {
        let app = launch()
        menu(app, "Debug Lines") // the Machine menu's, as the other windows are opened here
        XCTAssertTrue(app.textViews["debug-lines"].waitForExistence(timeout: 10), "no Debug window")
        for id in ["debug-program", "debug-find", "debug-pause", "debug-clear", "debug-save"] {
            XCTAssertTrue(app.descendants(matching: .any)[id].exists, "no \(id)")
        }
        for letter in ["E", "W", "I", "D", "T"] {
            XCTAssertTrue(app.buttons["debug-level-\(letter)"].exists, "no level button \(letter)")
        }
        let footer = app.staticTexts["debug-footer"]
        let said = { footer.value as? String ?? "" }
        XCTAssertTrue(eventually(5) { said() == "Shown: every level · 0 lines, 0 dropped" }, said())
        app.buttons["debug-level-T"].click()
        XCTAssertTrue(eventually(5) { said() == "Shown: debug and above · 0 lines, 0 dropped" }, said())
        app.buttons["debug-pause"].click()
        XCTAssertTrue(eventually(5) { said().hasSuffix(" · paused") }, said())
    }

    func testTheAppStartsToALitScreen() {
        let app = launch()
        XCTAssertTrue(app.images["screen"].waitForExistence(timeout: 10))
        XCTAssertTrue(eventually { self.screenValue(app) == "lit" }, "the screen: \(screenValue(app))")
    }

    func testThePowerGoesOffAndOnAgain() {
        let app = launch()
        XCTAssertTrue(eventually { self.screenValue(app) == "lit" })
        menu(app, "Power Off")
        XCTAssertTrue(eventually(5) { self.screenValue(app) == "off" })
        menu(app, "Power On")
        XCTAssertTrue(eventually { self.screenValue(app) == "lit" }, "the screen: \(screenValue(app))")
    }

    func testTheSerialTerminalShowsTheGreetingAndTakesTyping() {
        let app = launch()
        let terminal = openTerminal(app)
        XCTAssertTrue(eventually { self.terminalText(app).contains("BACKPLANE BIOS") }, terminalText(app))
        terminal.click()
        terminal.typeText("C680.C684") // the monitor knows only capitals: typed as such
        terminal.typeKey(.return, modifierFlags: [])
        XCTAssertTrue(eventually { self.terminalText(app).contains("C680: 00 01 02") }, terminalText(app))
    }

    func testTheTerminalClosesWithTheMachinesWindow() {
        let app = launch()
        _ = openTerminal(app)
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        XCTAssertTrue(main.waitForExistence(timeout: 10))
        main.buttons[XCUIIdentifierCloseWindow].click()
        // The terminal goes with it, so no window is left and the app quits: nothing runs headless.
        XCTAssertTrue(app.wait(for: .notRunning, timeout: 15), "the app still runs: \(app.windows.count) windows")
    }

    func testAnSdCardsFileGetsTheMachinesWritesWhenEjected() throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent("ooe-ui-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        let card = dir.appendingPathComponent("blank.img")
        try Data(count: 64 * 512).write(to: card)

        // No writing back while it runs (OOE_SD_AUTOSAVE 0): the file changes when the card comes out.
        let app = launch(environment: ["OOE_SD_IMAGE": card.path, "OOE_SD_AUTOSAVE": "0"])
        let terminal = openTerminal(app)
        // The greeting, what the BIOS says of the card (a blank one has nothing to boot), and the monitor's prompt.
        XCTAssertTrue(eventually {
            let text = self.terminalText(app)
            return text.range(of: "BACKPLANE BIOS").map { text[$0.upperBound...].contains("\\") } ?? false
        }, terminalText(app))
        // At $0800: WRITE sector 0 of the card, 512 bytes of "O"; pasted, as a person would paste it.
        let program = """
            0800: AD 81 C3 29 C0 C9 40 D0 F7 A9 00 8D 84 C3 8D 86
            0810: C3 8D 87 C3 8D 88 C3 8D 89 C3 8D 8B C3 A9 01 8D
            0820: 8A C3 A9 30 8D 83 C3 AD 81 C3 29 09 F0 F9 A2 00
            0830: A9 4F 8D 8C C3 8D 8C C3 CA D0 F7 AD 81 C3 30 FB
            0840: 60
            800R

            """
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(program, forType: .string)
        terminal.click()
        terminal.typeKey("v", modifierFlags: .command)
        XCTAssertTrue(eventually { self.terminalText(app).contains("800R") }, terminalText(app))
        // The program run: back at the monitor's prompt after it, and its write in the card.
        XCTAssertTrue(eventually {
            let t = self.terminalText(app)
            return t.range(of: "800R", options: .backwards).map { t[$0.upperBound...].contains("\\") } ?? false
        }, terminalText(app))
        XCTAssertTrue(eventually { self.machineState(app).flag("sd") }, "the program's write not in the card: \(machineState(app))")
        XCTAssertTrue(try Data(contentsOf: card).prefix(512).allSatisfy { $0 == 0 }, "written before the eject")

        menu(app, "Eject SD Card")
        XCTAssertTrue(eventually(10) {
            (try? Data(contentsOf: card))?.prefix(512).allSatisfy { $0 == 0x4F } ?? false
        }, "sector 0 of the card's file isn't the machine's")
        XCTAssertEqual(try Data(contentsOf: card).count, 64 * 512)
    }

    /// The menu bar's app menu is titled with the app's name (the localised bundle name, en.lproj/InfoPlist.strings),
    /// not the bundle's own, OOE6502, as 1.3's second candidate and every release before it showed.
    func testTheMenuBarShowsTheAppsName() {
        let app = launch()
        let appMenu = app.menuBars.menuBarItems.element(boundBy: 1) // the app's own, after the Apple menu
        XCTAssertTrue(appMenu.waitForExistence(timeout: 10), app.debugDescription)
        XCTAssertEqual(appMenu.title, "One Off Emulator", app.menuBars.firstMatch.debugDescription)
    }

    /// The About box: titled with the app's name (not the bundle's, OOE6502), and the products' statement shown whole,
    /// to its last words (1.3's first candidate cut it off after the trademarks' owner).
    func testTheAboutBoxShowsTheAppsNameAndTheWholeStatement() {
        let app = launch()
        let appMenu = app.menuBars.menuBarItems.element(boundBy: 1) // the app's own, after the Apple menu
        appMenu.click()
        appMenu.menuItems["About One Off Emulator"].click()
        let title = app.staticTexts["One Off Emulator"]
        XCTAssertTrue(title.waitForExistence(timeout: 10), app.debugDescription)
        XCTAssertFalse(app.staticTexts["OOE6502"].exists, "the About box is titled with the bundle's name")
        let statement = app.textViews.matching(NSPredicate(
            format: "value CONTAINS %@", "used only with its written permission. Source: https://github.com/jeffersonjhunt"
        )).firstMatch
        XCTAssertTrue(statement.waitForExistence(timeout: 5), app.debugDescription)
        let text = statement.value as? String ?? ""
        XCTAssertTrue(text.hasPrefix("Third-party components are covered by their own licences"), text)
        XCTAssertTrue(text.contains("Released under the MIT License."), text)
        // The version line: "Version 1.3.1 beta (<build>)" when the build carries the pre-release label (project.yml's
        // OOE_PRERELEASE, this bundle's OOEPrerelease too), "Version 1.3.1 (<build>)" when it doesn't.
        let label = (Bundle(for: OOEUITests.self).object(forInfoDictionaryKey: "OOEPrerelease") as? String ?? "")
            .trimmingCharacters(in: .whitespacesAndNewlines)
        let version = app.staticTexts.matching(NSPredicate(format: "value BEGINSWITH %@", "Version ")).firstMatch
        XCTAssertTrue(version.waitForExistence(timeout: 5), app.debugDescription)
        let line = version.value as? String ?? ""
        XCTAssertEqual(line.contains(" beta ("), label == "beta", line)
        XCTAssertEqual(line.split(separator: " ").count, label.isEmpty ? 3 : 4, line)
        // The panel's window, kept with the results (the release's record of what the box says).
        let versioned = NSPredicate(format: "value BEGINSWITH %@", "Version ")
        let panel = (app.windows.allElementsBoundByIndex + app.dialogs.allElementsBoundByIndex)
            .first { $0.staticTexts.matching(versioned).count > 0 }
        let shot = XCTAttachment(screenshot: panel?.screenshot() ?? app.screenshot())
        shot.name = "about"
        shot.lifetime = .keepAlways
        add(shot)
    }

    /// A static text's words: its value, or its label.
    private func label(_ e: XCUIElement) -> String {
        guard e.exists else { return "" }
        if let v = e.value as? String, !v.isEmpty { return v }
        return e.label
    }

    /// Settings ▸ Controllers (issue 65). There is no game controller on the test Mac, so two fakes are put in through
    /// the same seam the real ones are read by (OOE_FAKE_CONTROLLERS, Input.swift): the second holds its right face
    /// button. Each takes the lowest free gamepad and joystick; the second set to gamepad 1 swaps the two; its
    /// pane says the held button is A (by place), and B once its face buttons go by letter.
    func testSettingsControllersSetsWhichControllerIsWhichGamepad() {
        let app = launch(environment: ["OOE_FAKE_CONTROLLERS": "Fake Pad One;Fake Pad Two=east"])
        XCTAssertTrue(eventually { self.screenValue(app) == "lit" })
        app.typeKey(",", modifierFlags: .command)
        let tab = app.toolbars.buttons["Controllers"]
        XCTAssertTrue(tab.waitForExistence(timeout: 10), "no Controllers pane")
        tab.click()
        let one = app.buttons["controller-1"], two = app.buttons["controller-2"]
        XCTAssertTrue(one.waitForExistence(timeout: 10) && two.exists, "the controllers aren't listed")
        XCTAssertEqual(one.label, "Fake Pad One")
        XCTAssertTrue(eventually(5) { one.value as? String == "Gamepad 1 · Joystick 1" }, "\(one.value ?? "")")
        XCTAssertEqual(two.value as? String, "Gamepad 2 · Joystick 2")

        two.click()
        XCTAssertTrue(app.descendants(matching: .any)["controller-picture"].exists, "no picture of the pad")
        let pressed = app.staticTexts["controller-pressed"]
        XCTAssertTrue(eventually(5) { self.label(pressed) == "On the OO-2's gamepad: A" }, label(pressed))
        let gamepad = app.popUpButtons["controller-gamepad"]
        XCTAssertTrue(gamepad.exists)
        gamepad.click()
        gamepad.menuItems["1"].click()
        XCTAssertTrue(eventually(5) { two.value as? String == "Gamepad 1 · Joystick 2" }, "\(two.value ?? "")")
        XCTAssertEqual(one.value as? String, "Gamepad 2 · Joystick 1")

        let face = app.popUpButtons["controller-face"]
        face.click()
        face.menuItems["By letter (Xbox: A below, B right)"].click()
        XCTAssertTrue(eventually(5) { self.label(pressed) == "On the OO-2's gamepad: B" }, label(pressed))
        let shot = XCTAttachment(screenshot: app.windows.containing(.popUpButton, identifier: "controller-gamepad").firstMatch.screenshot())
        shot.name = "settings-controllers"
        shot.lifetime = .keepAlways
        add(shot)
    }

    /// Settings ▸ Display (ooe-6502 issue 175): the CRT look, the scaling and the phosphor set in the pane are what the
    /// app has after a quit and a launch. Kept in a defaults domain of the test's own (OOE_DEFAULTS_SUITE), so a run
    /// changes nothing a person has set; each choice is set to one other than the one kept, so a choice that isn't kept
    /// can't pass by being there already. No OOE_CRT: the look is the kept one.
    func testTheScreenChoicesAreRememberedAfterAQuit() {
        let env = ["OOE_DEFAULTS_SUITE": "com.oneoffendeavors.ooe6502.uitests.display"]
        var app = launch(environment: env)
        XCTAssertTrue(eventually { self.screenValue(app) == "lit" })
        var pane = displayPane(app)
        let crt = !pane.crt()
        let scaling = pane.chosen("scaling", ["Integer", "Sharp", "Stretch"]) == "Sharp" ? "Stretch" : "Sharp"
        let phosphor = pane.chosen("phosphor", ["Colour", "P1", "P3", "P4"]) == "P3" ? "P1" : "P3"
        pane.setCrt(crt)
        pane.choose("scaling", scaling)
        pane.choose("phosphor", phosphor)
        XCTAssertEqual(pane.crt(), crt, "the CRT Look switch didn't change")
        XCTAssertEqual(pane.chosen("scaling", ["Integer", "Sharp", "Stretch"]), scaling)
        XCTAssertEqual(pane.chosen("phosphor", ["Colour", "P1", "P3", "P4"]), phosphor)
        let paneShot = pane.window.screenshot()
        let shot = XCTAttachment(screenshot: paneShot)
        shot.name = "settings-display"
        shot.lifetime = .keepAlways
        add(shot)
        if recordShots { logScreenshot(paneShot, "settings-display") }
        XCTAssertTrue(eventually(5) { app.images["screen"].label.contains("CRT") == crt }, app.images["screen"].label)

        // Quit (⌘Q: the OO-1 with nothing unsaved quits at once), and launch again.
        app.typeKey("q", modifierFlags: .command)
        XCTAssertTrue(app.wait(for: .notRunning, timeout: 30), "the app didn't quit")
        app = launch(environment: env)
        XCTAssertTrue(eventually { self.screenValue(app) == "lit" })
        XCTAssertTrue(eventually(5) { app.images["screen"].label.contains("CRT") == crt },
                      "the CRT look wasn't kept: \(app.images["screen"].label)")
        pane = displayPane(app)
        XCTAssertEqual(pane.crt(), crt, "the CRT look wasn't kept")
        XCTAssertEqual(pane.chosen("scaling", ["Integer", "Sharp", "Stretch"]), scaling, "the scaling wasn't kept")
        XCTAssertEqual(pane.chosen("phosphor", ["Colour", "P1", "P3", "P4"]), phosphor, "the phosphor wasn't kept")
    }

    /// Settings (⌘,) on its Display pane.
    private func displayPane(_ app: XCUIApplication) -> DisplayPane {
        app.typeKey(",", modifierFlags: .command)
        let tab = app.toolbars.buttons["Display"]
        XCTAssertTrue(tab.waitForExistence(timeout: 10), "no Display pane")
        tab.click()
        let pane = DisplayPane(app: app)
        XCTAssertTrue(pane.element("crt-switch").waitForExistence(timeout: 10), "no CRT Look switch")
        return pane
    }
}

/// Settings ▸ Display's controls, by their identifiers (SettingsView.swift): the switch, and the two choices' segments
/// by their titles.
@MainActor
private struct DisplayPane {
    let app: XCUIApplication

    func element(_ id: String) -> XCUIElement { app.descendants(matching: .any).matching(identifier: id).firstMatch }
    var window: XCUIElement { app.windows.containing(.any, identifier: "crt-switch").firstMatch }

    /// A control's on or selected state, from its value (1 or 0).
    private func on(_ e: XCUIElement) -> Bool {
        if e.isSelected { return true }
        if let n = e.value as? NSNumber { return n.boolValue }
        if let t = e.value as? String { return t == "1" }
        return false
    }

    func crt() -> Bool { on(element("crt-switch")) }

    func setCrt(_ to: Bool) {
        if crt() != to { element("crt-switch").click() }
    }

    private func segment(_ id: String, _ title: String) -> XCUIElement {
        element(id).descendants(matching: .any).matching(NSPredicate(format: "label == %@ OR title == %@", title, title)).firstMatch
    }

    func chosen(_ id: String, _ titles: [String]) -> String? { titles.first { on(segment(id, $0)) } }

    func choose(_ id: String, _ title: String) {
        let s = segment(id, title)
        XCTAssertTrue(s.waitForExistence(timeout: 5), "no \(title) in \(id)")
        s.click()
    }
}
