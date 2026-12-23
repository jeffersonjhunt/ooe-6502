// OOEStage2bUITests.swift — stage 2b's pieces driven as a person drives them: the debugger halts, steps and runs
// the machine and a breakpoint stops it; the CRT look turns on and off with the screen still lit; Apple II mode's
// ROMs and a disk show in the Apple II menu; the catalog's sheet lists what the site offers.
//
// The skill's macOS rules hold as in OOEUITests.swift (click, launchEnvironment, -ApplePersistenceIgnoreState).
// Each run gets its own support folder (OOE_SUPPORT_DIR) so a kept cartridge never leaks between runs, and the CRT
// look is off (OOE_CRT 0) unless a test turns it on. The catalog's test reads the site's public index and
// downloads nothing.

import AppKit
import XCTest

@MainActor
final class OOEStage2bUITests: XCTestCase {
    private var support: URL!

    override func setUp() async throws {
        support = FileManager.default.temporaryDirectory.appendingPathComponent("ooe-ui-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: support, withIntermediateDirectories: true)
    }

    override func tearDown() async throws {
        try? FileManager.default.removeItem(at: support)
    }

    private func launch(_ environment: [String: String] = [:]) -> XCUIApplication {
        continueAfterFailure = false
        let app = XCUIApplication()
        app.launchArguments += ["-ApplePersistenceIgnoreState", "YES"]
        // The OO-1: the app opens the OO-2 at launch (the owner, 2026-12-09), so these name the machine they drive.
        app.launchEnvironment = ["OOE_MACHINE": "oo1", "OOE_SUPPORT_DIR": support.path, "OOE_CRT": "0"]
            .merging(testStateOn) { $1 }.merging(environment) { $1 }
        app.launch()
        addTeardownBlock { @MainActor in app.terminate() }
        return app
    }

    private func eventually(_ timeout: Double = 20, _ condition: () -> Bool) -> Bool {
        let end = Date().addingTimeInterval(timeout)
        while Date() < end {
            if condition() { return true }
            RunLoop.current.run(until: Date().addingTimeInterval(0.25)) // the poll's interval
        }
        return condition()
    }

    private func menu(_ app: XCUIApplication, _ bar: String, _ item: String) {
        let m = app.menuBars.menuBarItems[bar]
        m.click()
        m.menuItems[item].click()
    }

    /// A text's string: SwiftUI's Text is a static text whose value (or label) is what it shows.
    private func text(_ e: XCUIElement) -> String {
        guard e.exists else { return "" }
        if let v = e.value as? String, !v.isEmpty { return v }
        return e.label
    }

    /// The debugger's window open, on `tab` (the window remembers the last one).
    private func openDebugger(_ app: XCUIApplication, tab: String = "CPU") {
        menu(app, "Machine", "Debugger")
        XCTAssertTrue(app.buttons["dbg-halt"].waitForExistence(timeout: 10))
        let button = app.radioButtons[tab].exists ? app.radioButtons[tab] : app.buttons[tab]
        button.click()
    }

    func testTheDebuggerHaltsStepsAndRunsTheMachine() {
        let app = launch()
        XCTAssertTrue(eventually { (app.images["screen"].value as? String) == "lit" })
        openDebugger(app)
        let state = app.staticTexts["dbg-state"]
        XCTAssertTrue(eventually { self.text(state) == "running" }, text(state))
        app.buttons["dbg-halt"].click()
        XCTAssertTrue(eventually(5) { self.text(state) == "halted" }, text(state))
        let pc = app.staticTexts["dbg-pc"]
        XCTAssertTrue(pc.waitForExistence(timeout: 5))
        let before = text(pc)
        XCTAssertEqual(before.count, 4)
        // A few steps: the PC moves (a loop may come back, so not every step is a new address).
        var seen: Set<String> = [before]
        for _ in 0..<4 {
            // Step taken: the machine's cycles moved, and the readout shows the PC the machine has now.
            let cycles = machineState(app).int("cycles")
            app.buttons["dbg-step"].click()
            until("the step taken and shown: \(text(pc)), \(machineState(app))") {
                let s = self.machineState(app)
                return s.int("cycles") != cycles && s["pc"] == self.text(pc)
            }
            seen.insert(text(pc))
        }
        XCTAssertGreaterThan(seen.count, 1, "the PC stayed at \(before)")
        XCTAssertEqual(text(state), "halted")
        app.buttons["dbg-run"].click()
        XCTAssertTrue(eventually(5) { self.text(state) == "running" }, text(state))
    }

    func testABreakpointStopsTheMachineAtTheMonitorsEcho() {
        let app = launch()
        XCTAssertTrue(eventually { (app.images["screen"].value as? String) == "lit" })
        openDebugger(app, tab: "Breakpoints")
        let field = app.textFields["dbg-bp-field"]
        XCTAssertTrue(field.waitForExistence(timeout: 5))
        field.click()
        field.typeText("ECHO")
        app.buttons["dbg-bp-add"].click() // the newest is armed
        XCTAssertFalse(app.staticTexts["dbg-bp-error"].exists)
        // A key typed at the monitor is echoed: through ECHO, where the card halts the CPU.
        menu(app, "Machine", "COM1 Terminal")
        let terminal = app.textViews["terminal"]
        XCTAssertTrue(terminal.waitForExistence(timeout: 10))
        terminal.click()
        terminal.typeText("A")
        let state = app.staticTexts["dbg-state"]
        XCTAssertTrue(eventually(10) { self.text(state) == "halted" }, text(state))
        XCTAssertTrue(app.staticTexts["dbg-hit"].exists)
    }

    func testTheCrtLookTurnsOnAndOffWithTheScreenLit() {
        let app = launch()
        let screen = app.images["screen"]
        XCTAssertTrue(eventually { (screen.value as? String) == "lit" })
        XCTAssertFalse(screen.label.contains("CRT")) // off by default
        menu(app, "View", "CRT Look")
        XCTAssertTrue(eventually(5) { screen.label.contains("CRT") }, screen.label)
        XCTAssertEqual(screen.value as? String, "lit")
        menu(app, "View", "CRT Look")
        XCTAssertTrue(eventually(5) { !screen.label.contains("CRT") }, screen.label)
    }

    func testAppleIIsRomsAndADiskShowInItsMenu() throws {
        // A stand-in for the owner's ROM: 16 KB with a IIe's ID byte and a reset vector into ROM. Native mode
        // boots as ever; only Start Apple IIe would run it.
        var rom = Data(count: 16 * 1024)
        rom[0xFBB3 - 0xC000] = 0x06
        rom[0x3FFD] = 0xFA
        let romFile = support.appendingPathComponent("iie.bin")
        try rom.write(to: romFile)
        let disk = support.appendingPathComponent("blank.dsk")
        try Data(count: 143_360).write(to: disk)

        let app = launch(["OOE_APPLE_ROMS": romFile.path, "OOE_DISK1": disk.path])
        XCTAssertTrue(eventually { (app.images["screen"].value as? String) == "lit" })
        let apple = app.menuBars.menuBarItems["Apple II"]
        apple.click()
        XCTAssertTrue(apple.menuItems["Start Apple IIe"].isEnabled)
        XCTAssertTrue(apple.menuItems["Drive 1: blank.dsk"].exists)
        apple.menuItems["Eject IIe ROMs"].click()
        apple.click()
        XCTAssertTrue(eventually(5) { !apple.menuItems["Start Apple IIe"].isEnabled })
        app.typeKey(.escape, modifierFlags: [])
    }

    /// Not a check: pictures of the app's own windows for the record (the CRT look on; the debugger open), kept in
    /// the result bundle as attachments (xcresulttool export attachments). Run only when OOE_SHOTS is set
    /// (TEST_RUNNER_OOE_SHOTS=1 to xcodebuild); skipped otherwise.
    func testScreenshotsForTheRecord() throws {
        guard let shots = ProcessInfo.processInfo.environment["OOE_SHOTS"], !shots.isEmpty else {
            throw XCTSkip("OOE_SHOTS isn't set")
        }
        func keep(_ shot: XCUIScreenshot, _ name: String) {
            let a = XCTAttachment(screenshot: shot)
            a.name = name
            a.lifetime = .keepAlways
            add(a)
        }
        let app = launch(["OOE_CRT": "1"])
        let screen = app.images["screen"]
        XCTAssertTrue(eventually { (screen.value as? String) == "lit" })
        until("the BIOS's splash over: \(machineState(app))") { self.machineState(app)["splash"] == "0" }
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        keep(main.screenshot(), "oo1-crt")
        menu(app, "View", "CRT Look") // off again: the debugger's picture with the plain screen beside it
        openDebugger(app)
        app.buttons["dbg-halt"].click()
        until("halted") { self.text(app.staticTexts["dbg-state"]) == "halted" }
        let debugger = app.windows.containing(.button, identifier: "dbg-halt").firstMatch
        keep(debugger.screenshot(), "oo1-debugger")
        app.buttons["dbg-run"].click()
    }

    func testTheCatalogListsTheSitesCards() {
        let app = launch()
        menu(app, "Machine", "SD Card from the Catalog…")
        let list = app.outlines["catalog-list"].exists ? app.outlines["catalog-list"] : app.tables["catalog-list"]
        XCTAssertTrue(list.waitForExistence(timeout: 10))
        // The index comes from the site: at least one card, or the sheet says why it couldn't.
        XCTAssertTrue(eventually(20) { list.cells.count > 0 || app.staticTexts["catalog-why"].exists })
        if app.staticTexts["catalog-why"].exists {
            XCTFail("the catalog didn't load: \(text(app.staticTexts["catalog-why"]))")
        }
        XCTAssertTrue(app.buttons["catalog-take"].isEnabled)
        app.buttons["Cancel"].click()
        XCTAssertTrue(eventually(5) { !list.exists })
    }
}
