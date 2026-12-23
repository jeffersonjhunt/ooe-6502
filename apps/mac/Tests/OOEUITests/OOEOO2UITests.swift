// OOEOO2UITests.swift — the OO-2 driven as a person drives it (docs/plans/oo2-mac.md, M7, M8 and "The latest OODOS"):
// the app opens the 0.14 kit at launch, its OODOS card is fetched from the site into the run's own support folder and
// checked, and the machine boots the app's own OODOS card to SYSTEM:/>, where VER answers, and File ▸ OO-1 1.0 Kit
// and OO-2 0.14 Kit switch machines; a pointer naming OODOS 2.3.1 has that card fetched and booted at launch instead; Break (F15, ⌘.) twice is the ROM's monitor; the 65816's debugger
// halts, steps and runs it, and a 24-bit breakpoint at the ROM's putc stops it when the monitor echoes a key; MKDIR
// changes the card, which Save SD Card As… copies and Eject writes back to its own file. At the ROM's monitor (a blank
// card: "boot: no FAT volume on the card"), with no fetch: the front panel's 24 switches and lamps, DEP and EXAM at
// $123456 (A20 lit, TOPRAM dark) seen by the monitor, and a letter typed on the screen coming in the Mac's case (the
// app keeps no Caps Lock and shows no CAPS lamp: ooe-6502 issue 73).
//
// The OODOS card is the real one, fetched by the app as a person's first run fetches it: those tests need the
// network, as the catalog's does, and fail (never skip) without it. Each run has its own support folder
// (OOE_SUPPORT_DIR), so each fetches afresh. No test reads the published pointer (OOE_OODOS_LATEST empty: the app's
// own card, oo2-card.json's), so a later OODOS published doesn't change what they boot; the pointer's test writes its own. The skill's macOS rules hold as in OOEUITests.swift (click, launchEnvironment,
// -ApplePersistenceIgnoreState). They wait on the machine, never on the clock (MachineState.swift).

import AppKit
import CryptoKit
import XCTest

@MainActor
final class OOEOO2UITests: XCTestCase {
    private var support: URL!
    /// The support folder's cards, where the app keeps the card it fetched.
    private var cards: URL { support.appendingPathComponent("Cards") }

    /// OODOS 2.x's shell prompt at the system volume's root (the terminal's text has no trailing spaces).
    private let prompt = "SYSTEM:/>"
    /// The machine's window's title before the machine's name: the app's name, and a pre-release's label after it
    /// ("One Off Emulator beta — "; Kit/AppVersion.swift), from this bundle's Info.plist, built with the app's.
    private let titled: String = {
        let label = (Bundle(for: OOEOO2UITests.self).object(forInfoDictionaryKey: "OOEPrerelease") as? String ?? "")
            .trimmingCharacters(in: .whitespacesAndNewlines)
        return "One Off Emulator" + (label.isEmpty ? "" : " " + label) + " — "
    }()
    /// The ROM's monitor's line before its prompt.
    private let monitor = "monitor: ? for its commands"
    /// The app's own card's version, read from its pointer (OneOffEmulator/oo2-card.json, beside these tests in the
    /// repository), not typed again here: "" if it can't be read, which fails the tests that use it.
    private let appCard: String = {
        let file = URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent()
            .deletingLastPathComponent().appendingPathComponent("OneOffEmulator/oo2-card.json")
        let json = (try? Data(contentsOf: file))
            .flatMap { try? JSONSerialization.jsonObject(with: $0) as? [String: Any] }
        return json?["version"] as? String ?? ""
    }()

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
        app.launchEnvironment = ["OOE_SUPPORT_DIR": support.path, "OOE_CRT": "0", "OOE_OODOS_LATEST": ""]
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

    /// The debugger's Step clicked, and taken: the machine's cycles moved, and the PC readout showing the PC the
    /// machine has now.
    private func step(_ app: XCUIApplication, _ pc: XCUIElement) {
        let before = machineState(app).int("cycles")
        app.buttons["dbg-step"].click()
        until("the step taken and shown: \(text(pc)), \(machineState(app))") {
            let s = self.machineState(app)
            return s.int("cycles") != before && s["pc"] == self.text(pc)
        }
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
        menu(app, "Machine", "COM1 Terminal")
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

    /// A blank card, so the BIOS finds nothing to boot and goes on to its monitor, with no fetch.
    private func blankCard() throws -> URL {
        let card = support.appendingPathComponent("blank.img")
        try Data(count: 64 * 512).write(to: card)
        return card
    }

    /// The OO-2 at its ROM's monitor, from a blank card; the terminal open.
    private func atTheMonitor(_ environment: [String: String] = [:]) throws -> (XCUIApplication, XCUIElement) {
        let app = launch(["OOE_MACHINE": "oo2", "OOE_SD_IMAGE": try blankCard().path].merging(environment) { $1 })
        let terminal = openTerminal(app)
        XCTAssertTrue(eventually { self.terminalText(app).contains(self.monitor) && self.terminalText(app).hasSuffix("*") }, terminalText(app))
        return (app, terminal)
    }

    /// Machine ▸ Break's key, ⌘., twice, from the machine's own window. OODOS takes two Breaks within a second
    /// (BREAK_MS) as the ROM's monitor, and with the debugger's window in front each typeKey took XCUITest about a
    /// second (its look for interrupting elements): two came 1.05 s apart, and OODOS rightly took each as a first.
    /// From the screen they come about 0.6 s apart. (Typing ".." with ⌘ held types the dots, not the shortcut.)
    private func breakTwice(_ app: XCUIApplication) {
        app.images["screen"].click()
        app.typeKey(".", modifierFlags: .command)
        app.typeKey(".", modifierFlags: .command)
    }

    /// The terminal ends with the monitor's prompt, `*`, after `after`.
    private func atStar(_ app: XCUIApplication, after: String) -> Bool {
        let t = terminalText(app)
        guard let r = t.range(of: after, options: .backwards) else { return false }
        return t[r.upperBound...].contains(monitor) && t.hasSuffix("*")
    }

    /// VER at the prompt answers as OODOS: COM1 is a console of OODOS's as the keyboard is (the command echoed as
    /// typed). Not its version: how OODOS words that is OODOS's business, and the card's checks name the card.
    private func verAnswers(_ app: XCUIApplication, _ terminal: XCUIElement) {
        terminal.click()
        terminal.typeText("ver")
        terminal.typeKey(.return, modifierFlags: [])
        XCTAssertTrue(eventually(20) {
            let t = self.terminalText(app)
            return t.range(of: self.prompt + " ver", options: .backwards).map { t[$0.upperBound...].contains("OODOS") } ?? false
        }, terminalText(app))
    }

    func testTheAppOpensTheOO2AndBootsOODOSFromItsFetchedCardToThePromptAndVERAnswers() {
        let app = launch()
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        // The title, then the subtitle's clock and card.
        XCTAssertTrue(eventually(10) { main.title.hasPrefix(self.titled + "OO-2 ") }, main.title)
        let terminal = atThePrompt(app)
        XCTAssertNotNil(terminalText(app).range(of: #"OO-2 BIOS \d+\.\d+"#, options: .regularExpression),
                        terminalText(app))
        // The card was kept in the support folder, with its record, where it goes in from next time.
        XCTAssertFalse(appCard.isEmpty, "the app's oo2-card.json not read")
        XCTAssertTrue(FileManager.default.fileExists(atPath: cards.appendingPathComponent("oodos2-\(appCard).img").path))
        XCTAssertTrue(FileManager.default.fileExists(atPath: cards.appendingPathComponent("oodos2-\(appCard).img.json").path))
        verAnswers(app, terminal)
        XCTAssertTrue(eventually { self.screen(app) == "lit" }, screen(app))
        // File has the way to the OO-1, and back.
        menu(app, "File", "OO-1 1.0 Kit")
        XCTAssertTrue(eventually(10) { main.title.hasPrefix(self.titled + "OO-1 ") }, main.title)
        menu(app, "File", "OO-2 0.14 Kit")
        XCTAssertTrue(eventually(10) { main.title.hasPrefix(self.titled + "OO-2 ") }, main.title)
    }

    /// OOE_UI_CARD's card for kit oo2/0.14 (OOEOO2CardUITests' variable: a path or URL of an `oodos2-<version>.img`
    /// or `.img.gz`, with OOE_UI_CARD_SHA256 its sha256), its image and version; nil with none named.
    private func cardFor014() throws -> (image: Data, version: String)? {
        let env = ProcessInfo.processInfo.environment
        guard let named = env["OOE_UI_CARD"], !named.isEmpty else { return nil }
        guard let url = named.contains("://") ? URL(string: named) : URL(fileURLWithPath: named) else {
            XCTFail("OOE_UI_CARD isn't a path or a URL: \(named)")
            return nil
        }
        let bytes = try Data(contentsOf: url)
        let sum = SHA256.hash(data: bytes).map { String(format: "%02x", $0) }.joined()
        XCTAssertEqual(sum, env["OOE_UI_CARD_SHA256"]?.lowercased(), "OOE_UI_CARD_SHA256")
        let file = url.lastPathComponent
        guard let r = file.range(of: #"^oodos2-([0-9]+(\.[0-9]+)*)\.img(\.gz)?$"#, options: .regularExpression) else {
            throw XCTSkip("OOE_UI_CARD's name says no version (oodos2-<version>.img.gz): \(file)")
        }
        let version = String(file[r].dropFirst("oodos2-".count).prefix { $0.isNumber || $0 == "." })
        let image = file.hasSuffix(".gz") ? try Self.gunzip(bytes) : bytes
        return (image, version.hasSuffix(".") ? String(version.dropLast()) : version)
    }

    /// A gzip file's contents (RFC 1952: its header, then raw DEFLATE, then CRC and length).
    private static func gunzip(_ gz: Data) throws -> Data {
        let b = [UInt8](gz)
        guard b.count > 18, b[0] == 0x1F, b[1] == 0x8B, b[2] == 8 else { throw XCTSkip("OOE_UI_CARD: not a gzip file") }
        let flags = b[3]
        var i = 10
        if flags & 4 != 0 { i += 2 + (Int(b[i]) | Int(b[i + 1]) << 8) }
        if flags & 8 != 0 { while i < b.count && b[i] != 0 { i += 1 }; i += 1 }
        if flags & 16 != 0 { while i < b.count && b[i] != 0 { i += 1 }; i += 1 }
        if flags & 2 != 0 { i += 2 }
        return try (Data(b[i..<(b.count - 8)]) as NSData).decompressed(using: .zlib) as Data
    }

    func testAPointerNamingAnotherOODOSHasItsCardBootedAtLaunch() throws {
        // A pointer of the test's naming another OODOS for the app's kit, oo2/0.14, has that card booted in place of
        // the app's own. Until OODOS 2.14's card is published (oodos issue 183), the card is OOE_UI_CARD's, one built
        // from oodos main for 0.14, kept in the support folder's Cards beforehand as a fetched card is kept (so no
        // fetch: the app's own card's test fetches). Without one, skipped.
        guard let card = try cardFor014() else {
            throw XCTSkip("needs OOE_UI_CARD: a card for kit oo2/0.14 until OODOS 2.14's is published")
        }
        let name = "oodos2-\(card.version).img"
        try FileManager.default.createDirectory(at: cards, withIntermediateDirectories: true)
        try card.image.write(to: cards.appendingPathComponent(name))
        let gzSum = String(repeating: "0", count: 64) // not fetched: kept already
        let imageSum = SHA256.hash(data: card.image).map { String(format: "%02x", $0) }.joined()
        let pointer = support.appendingPathComponent("latest.json")
        try Data("""
            {"version": "\(card.version)", "kit": "oo2/0.14",
             "url": "https://assets.oneoffendeavors.com/oo-2/oodos/\(card.version)/\(name).gz",
             "gzipSha256": "\(gzSum)", "imageSha256": "\(imageSum)"}
            """.utf8).write(to: pointer)
        let app = launch(["OOE_OODOS_LATEST": pointer.absoluteString])
        let terminal = atThePrompt(app)
        // The pointer's card is the one kept and booted: the app's own was never fetched.
        XCTAssertTrue(FileManager.default.fileExists(atPath: cards.appendingPathComponent(name).path))
        XCTAssertFalse(FileManager.default.fileExists(atPath: cards.appendingPathComponent("oodos2-\(appCard).img").path))
        verAnswers(app, terminal)
    }

    /// The debugger's window open on a tab (CPU's by default).
    private func openDebugger(_ app: XCUIApplication, tab: String = "CPU") {
        menu(app, "Machine", "Debugger")
        XCTAssertTrue(app.buttons["dbg-halt"].waitForExistence(timeout: 10))
        let button = app.radioButtons[tab].exists ? app.radioButtons[tab] : app.buttons[tab]
        button.click()
    }

    func testBreakTwiceLeavesOODOSForTheROMsMonitor() {
        let app = launch(["OOE_MACHINE": "oo2"])
        _ = atThePrompt(app)
        // F15 on the machine's screen: the USB keyboard's Pause, OODOS's Break once, which OODOS reports on COM1.
        // Where its shell's prompt comes back is OODOS's business (its own tests'), so no wait for it here.
        app.images["screen"].click()
        app.typeKey(.F15, modifierFlags: [])
        XCTAssertTrue(eventually(20) { self.terminalText(app).contains("OODOS: Break") }, terminalText(app))
        // Machine ▸ Break's key, ⌘., twice within a second: the ROM's monitor.
        breakTwice(app)
        XCTAssertTrue(eventually(20) { self.atStar(app, after: "OODOS: Break twice") }, terminalText(app))
    }

    func testThe65816DebuggerHaltsStepsAndRunsTheOO2AndABreakpointAtPutcStopsIt() {
        let app = launch(["OOE_MACHINE": "oo2"])
        let terminal = atThePrompt(app)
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
            step(app, pc)
            seen.insert(text(pc))
        }
        XCTAssertGreaterThan(seen.count, 1, "the PC stayed at \(before)")
        XCTAssertEqual(text(state), "halted")
        app.buttons["dbg-run"].click()
        XCTAssertTrue(eventually(5) { self.text(state) == "running" }, text(state))

        // To the ROM's monitor (Break twice), whose echo is the ROM's putc, in bank $FF: a breakpoint there.
        breakTwice(app)
        XCTAssertTrue(eventually(20) { self.atStar(app, after: "OODOS: Break twice") }, terminalText(app))
        openDebugger(app, tab: "Breakpoints")
        let field = app.textFields["dbg-bp-field"]
        XCTAssertTrue(field.waitForExistence(timeout: 5))
        field.click()
        field.typeText("putc")
        app.buttons["dbg-bp-add"].click() // the newest is armed
        XCTAssertFalse(app.staticTexts["dbg-bp-error"].exists, text(app.staticTexts["dbg-bp-error"]))
        openTerminal(app).click() // to the front: breakTwice() put the machine's window over it
        terminal.typeText("A")
        XCTAssertTrue(eventually(10) { self.text(state) == "halted" }, text(state))
        let hit = app.staticTexts["dbg-hit"]
        XCTAssertTrue(hit.waitForExistence(timeout: 5))
        // The hit is a fetch at a 24-bit address above $FFFFF, and the PC is there.
        let at = text(hit).firstMatch(of: /Breakpoint: (FF[0-9A-F]{4}) fetch/).map { String($0.1) }
        XCTAssertNotNil(at, text(hit))
        openDebugger(app)
        XCTAssertTrue(eventually(5) { self.text(pc).replacingOccurrences(of: ":", with: "") == at }, "\(text(pc)) \(text(hit))")
    }

    func testTheOO2sFrontPanelHas24BitsAndDepAndExamAt123456AreSeenByTheMonitor() throws {
        let (app, terminal) = try atTheMonitor()
        menu(app, "Machine", "Front Panel")
        let lamp = { (name: String) -> String in
            let e = app.descendants(matching: .any)["lamp-\(name)"]
            return e.exists ? String(e.label.split(separator: " ").last ?? "") : ""
        }
        XCTAssertTrue(app.descendants(matching: .any)["lamp-TOPRAM"].waitForExistence(timeout: 10))
        XCTAssertTrue(app.descendants(matching: .any)["lamp-A23"].exists && app.buttons["swr-23"].exists)
        XCTAssertFalse(app.buttons["swr-24"].exists)
        app.buttons["panel-halt"].click()
        XCTAssertTrue(eventually(5) { lamp("HALT") == "on" && lamp("RUN") == "off" }, "HALT \(lamp("HALT")), RUN \(lamp("RUN"))")
        // The halt's stop cycle latched before EXAM: the machine run once more, halted (OO2WindowTests' one cycle).
        until("the machine halted: \(machineState(app))") { self.machineState(app).flag("halted") }
        turnsPass(app, 2)
        let swr = app.staticTexts["panel-readout-swr"], addr = app.staticTexts["panel-readout-addr"]
        let data = app.staticTexts["panel-readout-data"]
        func setSwitches(_ value: UInt32) {
            for bit in 0..<24 {
                let paddle = app.buttons["swr-\(bit)"]
                if ((paddle.value as? String) == "up") != ((value >> UInt32(bit)) & 1 == 1) { paddle.click() }
            }
            let want = String(format: "%06X", value)
            XCTAssertTrue(eventually(5) { self.text(swr) == want }, "\(text(swr)), not \(want)")
        }
        // LOAD ADRS $123456 (A20 set: past the OO-1's 20 bits), then DEP $A5 twice: it steps on.
        setSwitches(0x12_3456)
        app.buttons["panel-load"].click()
        setSwitches(0x00_00A5)
        app.buttons["panel-dep"].click()
        XCTAssertTrue(eventually(5) { self.text(addr) == "123456" && self.text(data) == "A5" }, "\(text(addr)) \(text(data))")
        app.buttons["panel-dep"].click()
        XCTAssertTrue(eventually(5) { self.text(addr) == "123457" }, text(addr))
        // EXAM at $123456: the deposit read back, A20 lit; one EXAM there can't light TOPRAM.
        setSwitches(0x12_3456)
        app.buttons["panel-load"].click()
        app.buttons["panel-exam"].click()
        XCTAssertTrue(eventually(5) { self.text(addr) == "123456" && self.text(data) == "A5" }, "\(text(addr)) \(text(data))")
        XCTAssertEqual(lamp("A20"), "on")
        XCTAssertEqual(lamp("A21"), "off")
        XCTAssertEqual(lamp("TOPRAM"), "off")
        // ENABLE and CONT: running again, and the monitor sees both bytes.
        app.buttons["panel-halt"].click()
        app.buttons["panel-cont"].click()
        XCTAssertTrue(eventually(5) { lamp("RUN") == "on" }, "RUN \(lamp("RUN"))")
        terminal.click()
        terminal.typeText("123456.123457")
        terminal.typeKey(.return, modifierFlags: [])
        XCTAssertTrue(eventually(10) { self.terminalText(app).contains("123456: A5 A5") }, terminalText(app))
    }

    /// A program at $10000, run by the monitor's C: BIOS_GETC (wait for a key), BIOS_PUTHEX (the key's code in hex),
    /// RTL. What it prints after `10000 C` is the code of the first key the USB card (or COM1) gave.
    private func keyCodeProgram(_ app: XCUIApplication, _ terminal: XCUIElement) {
        terminal.click()
        terminal.typeText("10000: 22 0C 00 FF 22 14 00 FF 6B")
        terminal.typeKey(.return, modifierFlags: [])
        XCTAssertTrue(eventually(10) { self.terminalText(app).hasSuffix("*") }, terminalText(app))
        terminal.typeText("10000 C")
        terminal.typeKey(.return, modifierFlags: [])
        // C taken: the monitor shows the address ("010000: 22"), then runs the program, which waits in BIOS_GETC
        // (a key typed before it gets there waits in KEY, the card's latch, until GETC takes it).
        until("the monitor's C taken: \(terminalText(app).suffix(200))") {
            let t = self.terminalText(app)
            return t.range(of: "10000 C", options: .backwards).map { t[$0.upperBound...].contains(":") } ?? false
        }
    }

    /// What the program printed after the last `10000 C`, up to the monitor's prompt (nil while it waits; "" for
    /// nothing).
    private func keyCode(_ app: XCUIApplication) -> String? {
        let t = terminalText(app)
        guard let r = t.range(of: "10000 C", options: .backwards) else { return nil }
        let after = t[r.upperBound...]
        guard after.hasSuffix("*") else { return nil }
        // The monitor shows the address first ("010000: 22"), then the program prints on the next line.
        let lines = after.dropLast().split(whereSeparator: \.isNewline).map { $0.trimmingCharacters(in: .whitespaces) }
        return lines.last { !$0.isEmpty && !$0.contains(":") } ?? ""
    }

    /// Settings ▸ Keyboard (apps/mac/README.md): with the setting on, ⌘Z on the OO-2's screen reaches its USB card as
    /// Ctrl+Z, the code $1A; turned off in the pane, ⌘Z sends nothing (the next key typed is the first the program
    /// gets). The pane shows the app's own shortcuts as the app's, the arrows' switches, on, and ⌥⇧← and ⌥⇧→ as Alt+Shift.
    func testCommandZOnTheScreenArrivesAsControlZUntilTheSettingIsOff() throws {
        // The setting on (OOE_CMD_KEYS: the defaults, the master switch on, nothing kept).
        let (app, terminal) = try atTheMonitor(["OOE_CMD_KEYS": "1"])
        let screen = app.images["screen"]
        keyCodeProgram(app, terminal)
        screen.click() // the screen has the keys
        app.typeKey("z", modifierFlags: .command)
        XCTAssertTrue(eventually(10) { self.keyCode(app) != nil }, terminalText(app))
        XCTAssertEqual(keyCode(app), "1A", "⌘Z didn't arrive as Ctrl+Z: \(terminalText(app).suffix(200))")

        // Settings ▸ Keyboard: the app's own shortcuts shown as the app's; the master switch turned off there.
        app.typeKey(",", modifierFlags: .command)
        // Its tab: Settings opens on the one last shown, which may be Controllers.
        let keyboardTab = app.toolbars.buttons["Keyboard"]
        XCTAssertTrue(keyboardTab.waitForExistence(timeout: 10), "no Settings window")
        keyboardTab.click()
        let master = app.checkBoxes["cmdkeys-on"]
        XCTAssertTrue(master.waitForExistence(timeout: 10), "no Keyboard pane")
        XCTAssertTrue(app.checkBoxes["cmdkey-z"].exists && app.checkBoxes["cmdkey-shift-z"].exists)
        XCTAssertFalse(app.checkBoxes["cmdkey-s"].exists, "⌘S is offered for mapping")
        XCTAssertTrue(app.descendants(matching: .any)["cmdkey-app-⌘S"].exists, "⌘S isn't shown as the app's")
        // The arrows (⌘← Home and the rest), each on by default.
        for id in ["cmd-left", "cmd-right", "cmd-up", "cmd-down", "opt-left", "opt-right", "cmd-shift-up", "cmd-shift-down"] {
            let arrow = app.checkBoxes["arrowkey-\(id)"]
            XCTAssertTrue(arrow.exists, "no switch for \(id)")
            XCTAssertEqual(arrow.value as? Int, 1, "\(id) isn't on by default")
        }
        // ⌥⇧← and ⌥⇧→, a choice each: Alt+Shift with the arrow by default.
        for (id, arrow) in [("opt-shift-left", "←"), ("opt-shift-right", "→")] {
            let choice = app.popUpButtons["arrowkey-\(id)"]
            XCTAssertTrue(choice.exists, "no choice for \(id)")
            XCTAssertEqual(choice.value as? String, "Alt+Shift+\(arrow) (as on a PC keyboard)", "\(id) isn't Alt+Shift by default")
        }
        let settings = app.windows.containing(.checkBox, identifier: "cmdkeys-on").firstMatch
        let shot = XCTAttachment(screenshot: settings.screenshot())
        shot.name = "settings-keyboard"
        shot.lifetime = .keepAlways
        add(shot)
        settings.scrollViews.firstMatch.scroll(byDeltaX: 0, deltaY: -2000) // to the app's own, at the end
        let end = XCTAttachment(screenshot: settings.screenshot())
        end.name = "settings-keyboard-apps-own"
        end.lifetime = .keepAlways
        add(end)
        XCTAssertEqual(master.value as? Int, 1)
        master.click()
        XCTAssertTrue(eventually(5) { master.value as? Int == 0 }, "the master switch didn't turn off")
        settings.typeKey("w", modifierFlags: .command) // Settings closed: ⌘W is the app's, never mapped

        // The setting off: ⌘Z sends nothing, so the program's first key is the Q typed after it. (The terminal to the
        // front again: the screen's window is over it.)
        keyCodeProgram(app, openTerminal(app))
        screen.click()
        app.typeKey("z", modifierFlags: .command)
        // Whatever ⌘Z gave the card reported and its character taken (the ROM's GETC reads KEY alone, not the event
        // FIFO), then the frame loop round twice more, so anything the program printed is in the terminal.
        keysTaken(app, events: false)
        turnsPass(app, 2)
        XCTAssertNil(keyCode(app), "⌘Z reached the machine with the setting off: \(terminalText(app).suffix(200))")
        app.typeKey("q", modifierFlags: [])
        XCTAssertTrue(eventually(10) { self.keyCode(app) != nil }, terminalText(app))
        XCTAssertTrue(["51", "71"].contains(keyCode(app) ?? ""), "the first key wasn't Q: \(keyCode(app) ?? "none")")
    }

    /// A letter typed on the OO-2's screen comes in the Mac's case: Q as $71 with the Mac's Caps Lock off, $51 with it
    /// on (kit oo2/0.14's card keeps no Caps Lock; the app sends Shift as the Mac's character needs).
    func testALetterOnTheScreenComesInTheMacsCase() throws {
        let code = NSEvent.modifierFlags.contains(.capsLock) ? "51" : "71"
        let (app, terminal) = try atTheMonitor()
        keyCodeProgram(app, terminal)
        app.images["screen"].click()
        app.typeKey("q", modifierFlags: [])
        XCTAssertTrue(eventually(10) { self.keyCode(app) != nil }, terminalText(app))
        XCTAssertEqual(keyCode(app), code, "Q with the Mac's Caps Lock \(code == "51" ? "on" : "off")")
    }

    /// The prompt again after `command`, typed at it (and echoed as typed).
    private func typeCommand(_ app: XCUIApplication, _ terminal: XCUIElement, _ command: String) {
        terminal.click()
        terminal.typeText(command)
        terminal.typeKey(.return, modifierFlags: [])
        XCTAssertTrue(eventually(20) {
            let t = self.terminalText(app)
            return t.range(of: self.prompt + " " + command, options: .backwards).map { t[$0.upperBound...].contains(self.prompt) } ?? false
        }, terminalText(app))
    }

    func testMkdirChangesTheCardWhichSaveAsCopiesAndEjectWritesBack() throws {
        // No writing back while it runs (OOE_SD_AUTOSAVE 0): the card's file changes when it is saved or comes out.
        let app = launch(["OOE_MACHINE": "oo2", "OOE_SD_AUTOSAVE": "0"])
        let terminal = atThePrompt(app)
        let kept = support.appendingPathComponent("Cards/oodos2-\(appCard).img")
        let original = try Data(contentsOf: kept)
        typeCommand(app, terminal, "mkdir m8a")
        // MKDIR's writes in the card (changed since its file had it), and the card idle a frame.
        until("MKDIR's writes on the card: \(machineState(app))") {
            let s = self.machineState(app)
            return s.flag("sd") && !s.flag("sdbusy")
        }
        XCTAssertEqual(try Data(contentsOf: kept), original, "written before it was saved")

        // Save SD Card As…: a copy with the folder in it, put in the support folder through the save panel.
        menu(app, "Machine", "Save SD Card As…")
        let save = app.buttons["Save"]
        XCTAssertTrue(save.waitForExistence(timeout: 10), "no save panel")
        let name = app.textFields["saveAsNameTextField"]
        // Go to Folder: its field shows (one field more than the panel had), takes the path, and goes.
        let fields = { app.textFields.count + app.comboBoxes.count }
        let had = fields()
        app.typeKey("g", modifierFlags: [.command, .shift])
        until("the Go to Folder field") { fields() > had }
        app.typeText(support.path + "\n")
        until("the Go to Folder field gone") { fields() <= had }
        XCTAssertTrue(name.waitForExistence(timeout: 5))
        name.click()
        name.typeKey("a", modifierFlags: .command)
        name.typeText("copy.img")
        save.click()
        let copy = support.appendingPathComponent("copy.img")
        XCTAssertTrue(eventually(10) { FileManager.default.fileExists(atPath: copy.path) }, "no copy")
        let copied = try Data(contentsOf: copy)
        XCTAssertEqual(copied.count, original.count)
        XCTAssertNotEqual(copied, original, "the copy hasn't MKDIR's change")
        XCTAssertEqual(try Data(contentsOf: kept), copied, "the card's own file isn't what was copied")

        // Another change, and Eject: the card's own file gets it.
        typeCommand(app, terminal, "mkdir m8b")
        until("MKDIR's writes on the card: \(machineState(app))") {
            let s = self.machineState(app)
            return s.flag("sd") && !s.flag("sdbusy")
        }
        menu(app, "Machine", "Eject SD Card")
        XCTAssertTrue(eventually(10) { (try? Data(contentsOf: kept)).map { $0 != copied } ?? false }, "Eject didn't write MKDIR's change")
        XCTAssertFalse(app.buttons["OK"].exists, "a save reported a failure")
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
        until("the splash over: \(machineState(app))") { self.machineState(app)["splash"] == "0" }
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        keep(main.screenshot(), "oo2-prompt")
        let terminal = app.windows.containing(.textView, identifier: "terminal").firstMatch
        keep(terminal.screenshot(), "oo2-terminal")
        openDebugger(app)
        app.buttons["dbg-halt"].click()
        XCTAssertTrue(eventually(5) { self.text(app.staticTexts["dbg-state"]) == "halted" })
        step(app, app.staticTexts["dbg-pc"])
        let debugger = app.windows.containing(.button, identifier: "dbg-halt").firstMatch
        keep(debugger.screenshot(), "oo2-debugger")
        app.buttons["dbg-run"].click()
        // M8's: a 24-bit breakpoint on the list, the bus trace with its banks, and the front panel's 24 bits.
        openDebugger(app, tab: "Breakpoints")
        let field = app.textFields["dbg-bp-field"]
        if field.waitForExistence(timeout: 5) {
            field.click()
            field.typeText("123456")
            app.buttons["dbg-bp-add"].click()
            until("the breakpoint listed") { !app.descendants(matching: .any)["dbg-bp-none"].exists }
        }
        keep(debugger.screenshot(), "oo2-debugger-breakpoint")
        openDebugger(app, tab: "Trace")
        until("the trace shown") { app.descendants(matching: .any)["dbg-trace"].exists }
        keep(debugger.screenshot(), "oo2-debugger-trace")
        menu(app, "Machine", "Front Panel")
        let panel = app.windows.containing(.button, identifier: "panel-halt").firstMatch
        _ = panel.waitForExistence(timeout: 10)
        until("the panel's POWER lamp lit") { app.descendants(matching: .any)["lamp-POWER"].label.hasSuffix(" on") }
        keep(panel.screenshot(), "oo2-panel")
        keep(main.screenshot(), "oo2-window")
    }
}
