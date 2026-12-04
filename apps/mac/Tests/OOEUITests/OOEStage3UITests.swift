// OOEStage3UITests.swift — stage 3's pieces driven as a person drives them: a changed Apple II disk written back to
// its own file when the power goes off; a quit refused at the unsaved-changes prompt leaving the machine's window open
// and running; the OO-2 proof machine opened from the File menu to a lit screen and its banner on COM1; the
// 65816's debugger halting, stepping and running it; the front panel's lamps and switches.
//
// The disks are changed with no Apple PROM: the kit's monitor reads the Disk II's native-mode switches ($C600-
// $C60F), and with the motor on and Q7 on the drive writes a run of zero bits (OOEKitTests' DiskFileTests says
// how). On a half track that leaves the disk's 35 tracks as they were, so the sector image is written back; on
// track 0 for a whole turn it wipes the track, so the disk can't go back into a .dsk and quitting asks.
//
// The skill's macOS rules hold as in OOEUITests.swift (click, launchEnvironment, -ApplePersistenceIgnoreState);
// each run has its own support folder (OOE_SUPPORT_DIR) and no automatic disk saves (OOE_DISK_AUTOSAVE 0).

import AppKit
import XCTest

@MainActor
final class OOEStage3UITests: XCTestCase {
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
        app.launchEnvironment = ["OOE_SUPPORT_DIR": support.path, "OOE_CRT": "0", "OOE_DISK_AUTOSAVE": "0"]
            .merging(environment) { $1 }
        app.launch()
        addTeardownBlock { @MainActor in app.terminate() }
        return app
    }

    private func eventually(_ timeout: Double = 20, _ condition: () -> Bool) -> Bool {
        let end = Date().addingTimeInterval(timeout)
        while Date() < end {
            if condition() { return true }
            RunLoop.current.run(until: Date().addingTimeInterval(0.25))
        }
        return condition()
    }

    /// A menu's item, through submenus: each submenu opened by hovering on its item, the last item clicked.
    private func menu(_ app: XCUIApplication, _ bar: String, _ items: String...) {
        let m = app.menuBars.menuBarItems[bar]
        m.click()
        var at: XCUIElement = m
        for (i, item) in items.enumerated() {
            at = at.menuItems[item]
            XCTAssertTrue(at.waitForExistence(timeout: 5), "no menu item \(item)")
            if i == items.count - 1 {
                at.click()
            } else {
                at.hover()
            }
        }
    }

    private func text(_ e: XCUIElement) -> String {
        guard e.exists else { return "" }
        if let v = e.value as? String, !v.isEmpty { return v }
        return e.label
    }

    private func screen(_ app: XCUIApplication) -> String { app.images["screen"].value as? String ?? "" }
    private func terminalText(_ app: XCUIApplication) -> String { app.textViews["terminal"].value as? String ?? "" }

    private func openTerminal(_ app: XCUIApplication) -> XCUIElement {
        menu(app, "Machine", "Serial Terminal")
        let terminal = app.textViews["terminal"]
        XCTAssertTrue(terminal.waitForExistence(timeout: 10))
        return terminal
    }

    /// A monitor line typed in the terminal, and its answer waited for ("C609: ...").
    private func examine(_ app: XCUIApplication, _ terminal: XCUIElement, _ addr: String) {
        terminal.typeText(addr)
        terminal.typeKey(.return, modifierFlags: [])
        XCTAssertTrue(eventually(10) { self.terminalText(app).contains(addr + ": ") }, terminalText(app))
    }

    /// The kit's monitor's prompt, after its greeting.
    private func atTheMonitor(_ app: XCUIApplication) -> XCUIElement {
        let terminal = openTerminal(app)
        XCTAssertTrue(eventually {
            let t = self.terminalText(app)
            return t.range(of: "BACKPLANE BIOS").map { t[$0.upperBound...].contains("\\") } ?? false
        }, terminalText(app))
        terminal.click()
        return terminal
    }

    /// Drive 1's motor on, its head on a half track or left on track 0, Q7 on for `seconds`, then all off.
    private func writeZeros(_ app: XCUIApplication, _ terminal: XCUIElement, onHalfTrack: Bool, seconds: Double) {
        examine(app, terminal, "C609")
        if onHalfTrack { examine(app, terminal, "C603") }
        examine(app, terminal, "C60F")
        RunLoop.current.run(until: Date().addingTimeInterval(seconds))
        examine(app, terminal, "C60E")
        if onHalfTrack { examine(app, terminal, "C602") }
        examine(app, terminal, "C608")
    }

    /// A DOS-order image whose sectors aren't all one byte.
    private func sectorImage() -> Data {
        var d = Data(count: 143_360)
        for i in 0..<d.count { d[i] = UInt8(truncatingIfNeeded: i / 256 * 7 + i % 251) }
        return d
    }

    private func modified(_ url: URL) -> Date {
        (try? FileManager.default.attributesOfItem(atPath: url.path)[.modificationDate] as? Date) ?? .distantPast
    }

    func testAChangedDiskIsWrittenBackToItsOwnFileWhenThePowerGoesOff() throws {
        let image = sectorImage()
        let disk = support.appendingPathComponent("data.dsk")
        try image.write(to: disk)
        let long = Date(timeIntervalSince1970: 1_000_000_000)
        try FileManager.default.setAttributes([.modificationDate: long], ofItemAtPath: disk.path)

        let app = launch(["OOE_DISK1": disk.path])
        let terminal = atTheMonitor(app)
        writeZeros(app, terminal, onHalfTrack: true, seconds: 0.3)
        XCTAssertEqual(modified(disk), long, "written before the power went off (no automatic saves in this run)")
        menu(app, "Machine", "Power Off") // one of the moments a disk goes back to its file, as eject and quit are
        XCTAssertTrue(eventually(10) { self.modified(disk) > long }, "the disk's file wasn't written")
        // Its own format: a sector image, its sectors as they were (the machine wrote only a half track).
        XCTAssertEqual(try Data(contentsOf: disk), image)
        XCTAssertFalse(app.buttons["OK"].exists, "the power-off save reported a failure")
    }

    func testRefusingAQuitLeavesTheMachinesWindowOpenAndRunning() throws {
        let image = sectorImage()
        let disk = support.appendingPathComponent("data.dsk")
        try image.write(to: disk)

        let app = launch(["OOE_DISK1": disk.path])
        let terminal = atTheMonitor(app)
        // A whole turn of track 0 written over: the disk no longer reads as sectors, so it can't go back as a .dsk.
        writeZeros(app, terminal, onHalfTrack: false, seconds: 1)
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        XCTAssertTrue(main.exists)

        // ⌘Q: the prompt; Don't Quit leaves everything as it was.
        app.typeKey("q", modifierFlags: .command)
        let dont = app.buttons["Don't Quit"]
        XCTAssertTrue(dont.waitForExistence(timeout: 10), "no unsaved-changes prompt")
        dont.click()
        XCTAssertTrue(eventually(5) { !dont.exists })
        XCTAssertEqual(app.state, .runningForeground)
        XCTAssertTrue(main.exists)

        // The machine's window's close button: the same question, and the window stays when it is refused.
        main.buttons[XCUIIdentifierCloseWindow].click()
        XCTAssertTrue(dont.waitForExistence(timeout: 10), "closing the window didn't ask")
        dont.click()
        XCTAssertTrue(eventually(5) { !dont.exists })
        XCTAssertTrue(main.exists, "the machine's window closed though the quit was refused")
        XCTAssertEqual(screen(app), "lit")
        // And the machine runs on: the monitor still answers.
        terminal.click()
        examine(app, terminal, "C680")
        XCTAssertEqual(try Data(contentsOf: disk), image) // nothing was written over the sector image
    }

    func testTheOO2ProofMachineOpensToALitScreenAndItsBanner() {
        let app = launch()
        XCTAssertTrue(eventually { self.screen(app) == "lit" })
        menu(app, "File", "OO-2 Proof Machine")
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        XCTAssertTrue(eventually(10) { main.title.hasPrefix("One Off Emulator — OO-2 proof") }, main.title)
        _ = openTerminal(app)
        XCTAssertTrue(eventually { self.terminalText(app).contains("OO-2 proof ROM") }, terminalText(app))
        XCTAssertTrue(eventually { self.screen(app) == "lit" }, screen(app))
    }

    /// The debugger's window open on its CPU tab.
    private func openDebugger(_ app: XCUIApplication) {
        menu(app, "Machine", "Debugger")
        XCTAssertTrue(app.buttons["dbg-halt"].waitForExistence(timeout: 10))
        let tab = app.radioButtons["CPU"].exists ? app.radioButtons["CPU"] : app.buttons["CPU"]
        tab.click()
    }

    func testThe65816DebuggerHaltsStepsAndRunsTheOO2() {
        let app = launch(["OOE_MACHINE": "oo2-proof"])
        XCTAssertTrue(eventually { self.screen(app) == "lit" }, screen(app))
        openDebugger(app)
        let state = app.staticTexts["dbg-state"]
        XCTAssertTrue(eventually { self.text(state) == "running" }, text(state))
        app.buttons["dbg-halt"].click()
        XCTAssertTrue(eventually(5) { self.text(state) == "halted" }, text(state))
        // The proof ROM has finished its checks and idles (BRA to itself): START while halted puts the CPU back at
        // the reset vector, so the steps walk its code from there.
        menu(app, "Machine", "Reset (START)")
        let pc = app.staticTexts["dbg-pc"]
        XCTAssertTrue(pc.waitForExistence(timeout: 5))
        XCTAssertTrue(app.staticTexts["dbg-dbr"].exists && app.staticTexts["dbg-e"].exists && app.staticTexts["dbg-c"].exists)
        let before = text(pc)
        XCTAssertNotNil(before.range(of: #"^[0-9A-F]{2}:[0-9A-F]{4}$"#, options: .regularExpression), before) // PBR:PC
        var seen: Set<String> = [before]
        for _ in 0..<6 {
            app.buttons["dbg-step"].click()
            RunLoop.current.run(until: Date().addingTimeInterval(0.3))
            seen.insert(text(pc))
        }
        XCTAssertGreaterThan(seen.count, 1, "the PC stayed at \(before)")
        XCTAssertEqual(text(state), "halted")
        app.buttons["dbg-run"].click()
        XCTAssertTrue(eventually(5) { self.text(state) == "running" }, text(state))
    }

    func testTheFrontPanelsLampsAndSwitches() {
        let app = launch()
        XCTAssertTrue(eventually { self.screen(app) == "lit" })
        menu(app, "Machine", "Front Panel")
        // A lamp's label is its name and how it shines: "on", "glowing" or "off".
        let lamp = { (name: String) -> String in
            let e = app.descendants(matching: .any)["lamp-\(name)"]
            return e.exists ? String(e.label.split(separator: " ").last ?? "") : ""
        }
        XCTAssertTrue(app.descendants(matching: .any)["lamp-POWER"].waitForExistence(timeout: 10))
        XCTAssertTrue(eventually(5) { lamp("POWER") == "on" && lamp("RUN") == "on" }, "POWER \(lamp("POWER")), RUN \(lamp("RUN"))")
        // Running, the address lamps glow with the bus's cycles.
        XCTAssertTrue(eventually(5) { (0..<20).contains { lamp("A\($0)") != "off" } })
        // The switch register's bits 0 and 4: the readout says so.
        app.buttons["swr-0"].click()
        app.buttons["swr-4"].click()
        let swr = app.staticTexts["panel-readout-swr"]
        XCTAssertTrue(eventually(5) { self.text(swr) == "00011" }, text(swr))
        // HALT down: the HALT lamp, the RUN lamp out; ENABLE again: running.
        app.buttons["panel-halt"].click()
        XCTAssertTrue(eventually(5) { lamp("HALT") == "on" && lamp("RUN") == "off" }, "HALT \(lamp("HALT")), RUN \(lamp("RUN"))")
        app.buttons["panel-halt"].click()
        app.buttons["panel-cont"].click()
        XCTAssertTrue(eventually(5) { lamp("RUN") == "on" }, "RUN \(lamp("RUN"))")
    }

    /// Not a check: pictures of the OO-2 running and of its debugger, for the record, kept in the result bundle as
    /// attachments. Run only when OOE_SHOTS is set (TEST_RUNNER_OOE_SHOTS=1); skipped otherwise.
    func testOO2ScreenshotsForTheRecord() throws {
        guard let shots = ProcessInfo.processInfo.environment["OOE_SHOTS"], !shots.isEmpty else {
            throw XCTSkip("OOE_SHOTS isn't set")
        }
        func keep(_ shot: XCUIScreenshot, _ name: String) {
            let a = XCTAttachment(screenshot: shot)
            a.name = name
            a.lifetime = .keepAlways
            add(a)
        }
        let app = launch(["OOE_MACHINE": "oo2-proof"])
        XCTAssertTrue(eventually { self.screen(app) == "lit" })
        RunLoop.current.run(until: Date().addingTimeInterval(2))
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        keep(main.screenshot(), "oo2-running")
        _ = openTerminal(app)
        XCTAssertTrue(eventually { self.terminalText(app).contains("OO-2 proof ROM") })
        let terminal = app.windows.containing(.textView, identifier: "terminal").firstMatch
        keep(terminal.screenshot(), "oo2-terminal")
        openDebugger(app)
        app.buttons["dbg-halt"].click()
        app.buttons["dbg-step"].click()
        RunLoop.current.run(until: Date().addingTimeInterval(1))
        let debugger = app.windows.containing(.button, identifier: "dbg-halt").firstMatch
        keep(debugger.screenshot(), "oo2-debugger")
        app.buttons["dbg-run"].click()
    }
}
