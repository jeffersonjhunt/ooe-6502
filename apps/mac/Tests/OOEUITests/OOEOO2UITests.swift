// OOEOO2UITests.swift — the OO-2 driven as a person drives it (docs/plans/oo2-mac.md, M7): File ▸ OO-2 opens the 0.11
// kit, its OODOS card is fetched from the site into the run's own support folder and checked, and the machine boots
// OODOS 2.1 to SYSTEM:/>, where VER answers; and the 65816's debugger halts, steps and runs it.
//
// The card is the real one, fetched by the app as a person's first run fetches it: these tests need the network, as
// the catalog's does, and fail (never skip) without it. Each run has its own support folder (OOE_SUPPORT_DIR), so
// each fetches afresh. The skill's macOS rules hold as in OOEUITests.swift (click, launchEnvironment,
// -ApplePersistenceIgnoreState).

import AppKit
import XCTest

@MainActor
final class OOEOO2UITests: XCTestCase {
    private var support: URL!

    /// OODOS 2.x's shell prompt at the system volume's root (the terminal's text has no trailing spaces).
    private let prompt = "SYSTEM:/>"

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
        app.launchEnvironment = ["OOE_SUPPORT_DIR": support.path, "OOE_CRT": "0"].merging(environment) { $1 }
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

    private func menu(_ app: XCUIApplication, _ bar: String, _ item: String) {
        let m = app.menuBars.menuBarItems[bar]
        m.click()
        let i = m.menuItems[item] // the bar's own: the Window menu lists the windows' titles too
        XCTAssertTrue(i.waitForExistence(timeout: 5), "no menu item \(item)")
        i.click()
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

    /// The terminal open, and OODOS's prompt on it: the card fetched, checked and booted (60 s: the fetch's too).
    private func atThePrompt(_ app: XCUIApplication) -> XCUIElement {
        let terminal = openTerminal(app)
        XCTAssertTrue(eventually(60) { self.terminalText(app).contains(self.prompt) },
                      "no prompt (this test needs the network for the OODOS card): \(terminalText(app))")
        return terminal
    }

    func testFileOO2BootsOODOSFromItsFetchedCardToThePromptAndVERAnswers() {
        let app = launch()
        XCTAssertTrue(eventually { self.screen(app) == "lit" })
        menu(app, "File", "OO-2")
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        // The title, then the subtitle's clock and card.
        XCTAssertTrue(eventually(10) { main.title.hasPrefix("One Off Emulator — OO-2 ") }, main.title)
        let terminal = atThePrompt(app)
        XCTAssertTrue(terminalText(app).contains("OO-2 BIOS 0.11"), terminalText(app))
        // The card was kept in the support folder, where it goes in from next time.
        XCTAssertTrue(FileManager.default.fileExists(atPath: support.appendingPathComponent("Cards/oodos2-2.1.img").path))
        // VER at the prompt: COM1 is a console of OODOS's as the keyboard is (Caps types capitals).
        terminal.click()
        terminal.typeText("ver")
        terminal.typeKey(.return, modifierFlags: [])
        XCTAssertTrue(eventually(20) {
            let t = self.terminalText(app)
            return t.range(of: self.prompt + " VER", options: .backwards).map { t[$0.upperBound...].contains("OODOS 2.1") } ?? false
        }, terminalText(app))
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
        let app = launch(["OOE_MACHINE": "oo2"])
        _ = atThePrompt(app)
        openDebugger(app)
        let state = app.staticTexts["dbg-state"]
        XCTAssertTrue(eventually { self.text(state) == "running" }, text(state))
        app.buttons["dbg-halt"].click()
        XCTAssertTrue(eventually(5) { self.text(state) == "halted" }, text(state))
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

    /// Not a check: pictures of the OO-2 at OODOS's prompt and of its debugger, for the record, kept in the result
    /// bundle as attachments. Run only when OOE_SHOTS is set (TEST_RUNNER_OOE_SHOTS=1); skipped otherwise.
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
        let app = launch(["OOE_MACHINE": "oo2"])
        _ = atThePrompt(app)
        RunLoop.current.run(until: Date().addingTimeInterval(6)) // the splash out of the way
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        keep(main.screenshot(), "oo2-prompt")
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
