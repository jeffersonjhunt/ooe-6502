// OOEOO2CardUITests.swift — an OODOS card's full-screen programs driven through the app's window with the Mac's own
// mouse and keys (oocs docs/releases.md, step 6, "The real Mac app"; docs/mac-releasing.md, "An OODOS card in the real
// app"). The OO-2 boots the card; EDIT opens a file of the test's making, and the checks run, each numbered in its
// failures and its screenshots:
//
//   1. the pointer follows the Mac's: hovered over three cells, the OO-2's pointer is drawn at each;
//   2. a click lands where the Mac's pointer is: on File, the menu opens; in the text, the cursor goes there (the
//      character typed next is at that cell);
//   3. the shortcuts after the mouse: after the moves and after the click, Alt+F opens File, Escape closes it, and
//      a typed key lands (the status line's Line and Col change);
//   4. a click in the text doesn't redraw the screen: the menu bar and the status line's left end stay as they were
//      in every screenshot for 2.5 s after it;
//   5. the time per key, reported: from a typed key, and from a cursor move, to the first screenshot showing it,
//      against a limit (`keyLimit`, below) that only catches gross regressions;
//   6. with BASIC.APP on the card (OODOS 2.7 on): BASIC, two lines typed, F5, a key back, and checks 1 to 4 there;
//   7. the Mac's Command shortcuts as EDIT's Control keys (Settings ▸ Keyboard, on): ⌘F opens Find, Escape closes it;
//   8. from OODOS 2.7, in EDIT and BASIC: two words typed, ⌘Z twice takes them back and ⇧⌘Z twice makes them again
//      (Ctrl+Z and Ctrl+Y: Undo and Redo of many steps), then ⌘F finds the first line's word from the end, round the
//      top (the Wrap around box, on at first): the status line's left end says so;
//   9. the Mac's Command- and Option-arrows in EDIT (Settings ▸ Keyboard, on by default): on a line of text, ⌘→
//      moves the cursor to the line's end and ⌘← back to its start, each as the real End and Home keys do (the
//      status line's Line and Col the same); ⌥→ a word right, the menu bar not lit, and ⌥← back; ⇧⌘→ selects to the end as Shift+End does;
//      in a text longer than the window, ⌘↑ and ⌘↓ do what Page Up and Page Down do.
//  10. from the shell 8 (OODOS 2.8; VER says "the shell N", from 2.9 "OOShell N" on a line of its own), at the
//      shell's prompt on the OO-2's own keyboard: two commands typed, Up twice and Return runs the first again, Down
//      never runs a half-typed line, Left, Home, End and Right edit a line, Esc takes one back, ^L clears the screen
//      keeping the line, and CLS clears it: all read from the picture's rows (what ran, each output line's glyphs
//      against the same letters as each command line showed them when typed), and the window kept at each step.
//  11. ⌥⇧→ in EDIT's Compare (Settings ▸ Keyboard): two one-line files made at the shell, differing in a word, compared
//      side by side (Window, Compare); with the defaults ⌥⇧→ is Alt+Shift+→, Copy to the right: the right window's
//      line changes and the menu bar stays shut; with ⌥⇧→ set to Ctrl+Shift+→ in the pane, it selects a word in the
//      left window and the right one stays as it was. A card whose EDIT has no Compare skips it.
//  12. Shift with the arrows marks text in EDIT (issue 19): Shift held over three presses of → and of ←, and Shift with a
//      single →, each mark typed over (replaced, the rest of the line where it was); Shift+Home selects the line as ⇧⌘←
//      does.
//
// The card: OOE_UI_CARD, a path or URL (file: or https:) of an OODOS card image, `.img` or `.img.gz` as a release
// makes it, with OOE_UI_CARD_SHA256, that file's sha256; the test checks the sum, unzips a gzip and puts the image
// in (OOE_SD_IMAGE, from the run's own support folder, so the file named is never written). With none, the card the
// app opens with for a person, the published pointer's (else the app's own pin, OODOS 2.12's from 1.5): that needs the
// network. OOE_UI_APP may name another app bundle to drive in place of the one built (the release people have).
// From xcodebuild each is passed with TEST_RUNNER_ in front (TEST_RUNNER_OOE_UI_CARD=...).
//
// The OO-2's picture is read from the screen's screenshots, at its own 640 x 480 in 8 x 16 cells (80 x 30): what
// changes between two, cell by cell. The cells that change at rest (the text cursor's blink, the clock's colon) are
// found first and left out. No pixel is pinned: each check compares the program with itself, before and after.
//
// They run in the scheme OODOSCard, a Release build (the app's own scheme, Debug, skips them: under a Debug core the
// OO-2 runs too slowly, its keys lagging by seconds and some lost). The skill's macOS rules hold as in OOEUITests.swift (click, launchEnvironment, -ApplePersistenceIgnoreState), and
// the Mac must be awake, unlocked and idle (Automation Mode on).

import AppKit
import CryptoKit
import XCTest

/// A cell of the OO-2's 80 x 30 text screen.
struct Cell: Hashable, CustomStringConvertible {
    var col: Int, row: Int
    init(_ col: Int, _ row: Int) { self.col = col; self.row = row }
    var description: String { "(\(col),\(row))" }
}

/// A frame of the OO-2's picture, from a screenshot of the app's screen, at the picture's own 640 x 480.
struct Picture {
    static let width = 640, height = 480, cols = 80, rows = 30
    let shot: XCUIScreenshot
    let rgba: [UInt8]
    /// When the screenshot was taken, in seconds since the test's clock started.
    let at: Double

    @MainActor
    init(_ shot: XCUIScreenshot, at: Double) {
        self.shot = shot
        self.at = at
        var px = [UInt8](repeating: 0, count: Self.width * Self.height * 4)
        if let cg = shot.image.cgImage(forProposedRect: nil, context: nil, hints: nil) {
            // The picture is the largest 4:3 rectangle in the screen's view, letterboxed (README.md, "The screen").
            let w = CGFloat(cg.width), h = CGFloat(cg.height)
            let pw = min(w, h * 4 / 3), ph = pw * 3 / 4
            let ox = (w - pw) / 2, oy = (h - ph) / 2, k = CGFloat(Self.width) / pw
            px.withUnsafeMutableBytes { buf in
                guard let ctx = CGContext(data: buf.baseAddress, width: Self.width, height: Self.height, bitsPerComponent: 8,
                                          bytesPerRow: Self.width * 4, space: CGColorSpaceCreateDeviceRGB(),
                                          bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return }
                ctx.interpolationQuality = .none
                ctx.draw(cg, in: CGRect(x: -ox * k, y: -(h - oy - ph) * k, width: w * k, height: h * k))
            }
        }
        rgba = px
    }

    /// The cells in `rows` x `cols` where this and `other` differ (a few pixels at least), less `ignoring`.
    func changed(from other: Picture, rows: ClosedRange<Int> = 0...29, cols: ClosedRange<Int> = 0...79,
                 ignoring: Set<Cell> = []) -> Set<Cell> {
        var out = Set<Cell>()
        rgba.withUnsafeBufferPointer { a in
            other.rgba.withUnsafeBufferPointer { b in
                for row in rows {
                    for col in cols where !ignoring.contains(Cell(col, row)) {
                        var n = 0
                        for y in row * 16..<row * 16 + 16 {
                            var i = (y * Self.width + col * 8) * 4
                            for _ in 0..<8 {
                                if abs(Int(a[i]) - Int(b[i])) > 40 || abs(Int(a[i + 1]) - Int(b[i + 1])) > 40
                                    || abs(Int(a[i + 2]) - Int(b[i + 2])) > 40 { n += 1 }
                                i += 4
                            }
                        }
                        if n >= 2 { out.insert(Cell(col, row)) }
                    }
                }
            }
        }
        return out
    }

    /// A cell's pixels inside its outer ring, each lit or not (not black, as `lit` counts them). The ring is left out:
    /// at the picture's edges it holds the 1-pixel frame lines the element's screenshot has there.
    func mask(_ cell: Cell) -> [Bool] {
        var out = [Bool]()
        out.reserveCapacity(84)
        for y in cell.row * 16 + 1..<cell.row * 16 + 15 {
            var i = (y * Self.width + cell.col * 8 + 1) * 4
            for _ in 1..<7 {
                out.append(Int(rgba[i]) + Int(rgba[i + 1]) + Int(rgba[i + 2]) > 60)
                i += 4
            }
        }
        return out
    }

    /// The share of the row's pixels that aren't black (a full-screen program's title and status lines are lit).
    func lit(row: Int) -> Double {
        var n = 0
        for y in row * 16..<row * 16 + 16 {
            for x in 0..<Self.width {
                let i = (y * Self.width + x) * 4
                if Int(rgba[i]) + Int(rgba[i + 1]) + Int(rgba[i + 2]) > 60 { n += 1 }
            }
        }
        return Double(n) / Double(Self.width * 16)
    }
}

/// A test's own failure, saying why.
struct CardTestError: Error, CustomStringConvertible {
    let description: String
    init(_ s: String) { description = s }
}

@MainActor
final class OOEOO2CardUITests: XCTestCase {
    private var support: URL!
    private var clock0 = Date()
    /// What each check found, attached to the result as text at the end (and printed to the log).
    private var notes: [String] = []

    private let prompt = "SYSTEM:/>"
    /// The menu bar's File, its first item (both D-Flat programs' bars start "File" at the fifth column).
    private let fileMenu = Cell(5, 1)
    /// Where the File menu drops: below the bar, at its left.
    private let menuArea = (rows: 2...12, cols: 2...30)
    /// The status line's left end, "F1=Help" and the like: it changes only when the program redraws it.
    private let statusLeft = (row: 29, cols: 0...20)
    /// The status line without its clock (Line and Col are in it: BASIC's Col reaches column 68).
    private let statusLine = (row: 29, cols: 0...69)
    /// The clock's cells, at the status line's right end (from column 71 in both): the minute can turn over during
    /// any check.
    private let clockCells = Set((70...79).map { Cell($0, 29) })
    /// The limit on a key's time to the screen (check 5), in seconds. The investigation (2026-12-10, the app 1.2 with
    /// OODOS 2.6) saw XCUITest's typeKey take about 0.31 s a key, a screenshot about 0.45 s, and a 30-key burst on the
    /// screen 0.42 s after the last was sent: a key's time to the first screenshot showing it is under 1 s. The limit
    /// is 2.5 times that, for gross regressions only; the times are reported, not pinned.
    private let keyLimit = 2.5

    override func setUp() async throws {
        support = FileManager.default.temporaryDirectory.appendingPathComponent("ooe-ui-\(UUID().uuidString)")
        try FileManager.default.createDirectory(at: support, withIntermediateDirectories: true)
    }

    override func tearDown() async throws {
        try? FileManager.default.removeItem(at: support)
    }

    // MARK: the card and the app

    private func now() -> Double { Date().timeIntervalSince(clock0) }

    private func note(_ s: String) {
        let line = String(format: "%7.2f ", now()) + s
        notes.append(line)
        print("OOE-UI " + line)
    }

    private func keepNotes(_ name: String) {
        let a = XCTAttachment(string: notes.joined(separator: "\n"))
        a.name = name
        a.lifetime = .keepAlways
        add(a)
    }

    private static func sha256(_ data: Data) -> String {
        SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
    }

    /// A gzip file's contents (RFC 1952: its header, then raw DEFLATE, then CRC and length).
    private static func gunzip(_ gz: Data) throws -> Data {
        let b = [UInt8](gz)
        guard b.count > 18, b[0] == 0x1F, b[1] == 0x8B, b[2] == 8 else { throw CardTestError("not a gzip file") }
        let flags = b[3]
        var i = 10
        if flags & 4 != 0 { i += 2 + (Int(b[i]) | Int(b[i + 1]) << 8) }
        if flags & 8 != 0 { while i < b.count && b[i] != 0 { i += 1 }; i += 1 }
        if flags & 16 != 0 { while i < b.count && b[i] != 0 { i += 1 }; i += 1 }
        if flags & 2 != 0 { i += 2 }
        guard i < b.count - 8 else { throw CardTestError("a gzip file with no data") }
        let out = try (Data(b[i..<(b.count - 8)]) as NSData).decompressed(using: .zlib) as Data
        let size = b[(b.count - 4)...].reversed().reduce(0) { $0 << 8 | Int($1) }
        guard out.count & 0xFFFF_FFFF == size else { throw CardTestError("the gzip's length doesn't match") }
        return out
    }

    /// OOE_UI_CARD's image, its sum checked, in the support folder; nil with none named (the app's own choice).
    private func namedCard() throws -> URL? {
        let env = ProcessInfo.processInfo.environment
        guard let named = env["OOE_UI_CARD"], !named.isEmpty else { return nil }
        guard let sum = env["OOE_UI_CARD_SHA256"]?.lowercased(),
              sum.range(of: "^[0-9a-f]{64}$", options: .regularExpression) != nil else {
            throw CardTestError("OOE_UI_CARD needs OOE_UI_CARD_SHA256, the sha256 of \(named)")
        }
        guard let url = named.contains("://") ? URL(string: named) : URL(fileURLWithPath: named) else {
            throw CardTestError("OOE_UI_CARD isn't a path or a URL: \(named)")
        }
        let bytes: Data
        do { bytes = try Data(contentsOf: url) } catch { throw CardTestError("can't read \(named): \(error.localizedDescription)") }
        guard Self.sha256(bytes) == sum else { throw CardTestError("\(named)'s sha256 isn't OOE_UI_CARD_SHA256") }
        var name = url.lastPathComponent
        var image = bytes
        if name.lowercased().hasSuffix(".gz") {
            image = try Self.gunzip(bytes)
            name = String(name.dropLast(3))
        }
        let file = support.appendingPathComponent(name)
        try image.write(to: file)
        note("card: \(named), sha256 \(sum) checked; \(image.count) bytes in")
        return file
    }

    private func launch() throws -> XCUIApplication {
        continueAfterFailure = true
        clock0 = Date()
        let env = ProcessInfo.processInfo.environment
        let app = env["OOE_UI_APP"].flatMap { $0.isEmpty ? nil : XCUIApplication(url: URL(fileURLWithPath: $0)) } ?? XCUIApplication()
        app.launchArguments += ["-ApplePersistenceIgnoreState", "YES"]
        // OOE_CMD_KEYS: Settings ▸ Keyboard's defaults, on (check 7), whatever the Mac's user has set.
        var setup = ["OOE_SUPPORT_DIR": support.path, "OOE_CRT": "0", "OOE_MACHINE": "oo2", "OOE_CMD_KEYS": "1"]
        if let card = try namedCard() {
            setup["OOE_SD_IMAGE"] = card.path
            setup["OOE_OODOS_LATEST"] = "" // nothing fetched
        } else {
            note("card: the one the app opens with (the published pointer's)")
        }
        app.launchEnvironment = setup
        app.launch()
        addTeardownBlock { @MainActor in app.terminate() }
        return app
    }

    private func pause(_ s: Double) { RunLoop.current.run(until: Date().addingTimeInterval(s)) }

    private func eventually(_ timeout: Double = 20, _ condition: () -> Bool) -> Bool {
        let end = Date().addingTimeInterval(timeout)
        while Date() < end {
            if condition() { return true }
            pause(0.25)
        }
        return condition()
    }

    private func menu(_ app: XCUIApplication, _ bar: String, _ item: String) {
        let m = app.menuBars.menuBarItems[bar]
        m.click()
        let i = m.menuItems[item]
        XCTAssertTrue(i.waitForExistence(timeout: 5), "no menu item \(item)")
        i.click()
    }

    private func terminalText(_ app: XCUIApplication) -> String { app.textViews["terminal"].value as? String ?? "" }

    /// `command` typed at the shell's prompt on the terminal (COM1); what it printed before the next prompt.
    private func shell(_ app: XCUIApplication, _ command: String) -> String {
        let terminal = app.textViews["terminal"]
        terminal.click()
        terminal.typeText(command)
        terminal.typeKey(.return, modifierFlags: [])
        var out = ""
        _ = eventually(20) {
            let t = self.terminalText(app)
            guard let r = t.range(of: self.prompt + " " + command.uppercased(), options: .backwards),
                  let end = t[r.upperBound...].range(of: self.prompt) else { return false }
            out = String(t[r.upperBound..<end.lowerBound])
            return true
        }
        return out
    }

    /// What the card has, from its shell: (VER's answer, EDIT.APP there, BASIC.APP there).
    private struct CardHas { var version: String; var edit: Bool; var basic: Bool }

    /// The app launched on the card and at OODOS's prompt; the card's programs listed; then the machine's window to
    /// the front, the keys to its picture, and the Mac's pointer off the picture.
    private func boot() throws -> (XCUIApplication, XCUIElement, CardHas) {
        let app = try launch()
        let screen = app.images["screen"]
        XCTAssertTrue(screen.waitForExistence(timeout: 20), "no screen")
        app.activate()
        menu(app, "Machine", "Serial Terminal")
        if !app.textViews["terminal"].waitForExistence(timeout: 10) {
            // Once more: XCUITest's first launch of a run can leave the app behind another, its menu not taken.
            app.activate()
            menu(app, "Machine", "Serial Terminal")
        }
        XCTAssertTrue(app.textViews["terminal"].waitForExistence(timeout: 10), "no terminal")
        guard eventually(90, { self.terminalText(app).contains(self.prompt) }) else {
            throw CardTestError("no OODOS prompt (the published card needs the network): \(terminalText(app).suffix(400))")
        }
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        note("at the prompt: \(main.title)")
        pause(2) // the shell settled before the commands
        let version = shell(app, "ver").trimmingCharacters(in: .whitespacesAndNewlines)
        let commands = shell(app, "dir /system/commands").uppercased()
        let has = CardHas(version: version, edit: commands.contains("EDIT.APP"), basic: commands.contains("BASIC.APP"))
        note("VER: \(version.replacingOccurrences(of: "\n", with: " ")); EDIT.APP \(has.edit ? "on the card" : "not on it"); BASIC.APP \(has.basic ? "on the card" : "not on it")")
        // The terminal closed; the machine's window to the front by its title bar; a click on the picture at the
        // shell's prompt, so the picture has the keys; the pointer off it, above, before a program starts.
        let tw = app.windows["terminal"]
        if tw.exists { tw.buttons[XCUIIdentifierCloseWindow].click() }
        pause(1)
        main.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0)).withOffset(CGVector(dx: 0, dy: 12)).click()
        pause(0.5)
        screen.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).click()
        pause(0.5)
        offThePicture(app)
        // MODE 0: the screen these tests read, 640 x 480 in 80 x 30 cells, whatever the card's /System/Startup set
        // (OODOS 2.13's sets MODE 1, 800 x 600, and FONT VGA, whose cell is 8 x 16 as the tests' is). Typed on the
        // OO-2's own keyboard: on COM1's terminal MODE changes nothing (the modes are the main screen's). Done when
        // the picture has changed, the shell's prompt line lit on it, and two screenshots agree.
        let quiet = noise(screen)
        app.typeText("mode 0")
        let typed = settled(screen, noise: quiet)
        app.typeKey(.return, modifierFlags: [])
        var promptRow: Int?
        let back = eventually(20) {
            let p = self.picture(screen)
            promptRow = (0..<Picture.rows).last { p.lit(row: $0) > 0.01 }
            return !p.changed(from: typed, ignoring: quiet).isEmpty && promptRow != nil
        }
        let moded = settled(screen, noise: quiet.union(self.noise(screen)))
        promptRow = (0..<Picture.rows).last { moded.lit(row: $0) > 0.01 }
        keep(moded, "boot-mode-0")
        note("MODE 0 typed on the picture: the prompt's line \(promptRow.map(String.init) ?? "none") lit")
        guard back else { throw CardTestError("MODE 0 typed on the picture: the screen didn't change, or no prompt line lit") }
        return (app, screen, has)
    }

    private func offThePicture(_ app: XCUIApplication) {
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        main.coordinate(withNormalizedOffset: CGVector(dx: 0.9, dy: 0)).withOffset(CGVector(dx: 0, dy: 30)).hover()
        pause(0.5)
    }

    // MARK: the picture

    private func picture(_ screen: XCUIElement) -> Picture {
        let t = now()
        return Picture(screen.screenshot(), at: t)
    }

    /// The screen once two screenshots in a row agree (outside `noise`), or after `timeout` seconds.
    private func settled(_ screen: XCUIElement, noise: Set<Cell>, timeout: Double = 6) -> Picture {
        var last = picture(screen)
        let end = Date().addingTimeInterval(timeout)
        while Date() < end {
            pause(0.25)
            let next = picture(screen)
            if next.changed(from: last, ignoring: noise).isEmpty { return next }
            last = next
        }
        return last
    }

    /// The cells that change with nothing happening (the cursor's blink, the clock), over about 3 s, with the clock's.
    private func noise(_ screen: XCUIElement) -> Set<Cell> {
        var shots = [picture(screen)]
        for _ in 0..<6 {
            pause(0.2)
            shots.append(picture(screen))
        }
        var cells = clockCells
        for s in shots.dropFirst() { cells.formUnion(s.changed(from: shots[0])) }
        for (a, b) in zip(shots, shots.dropFirst()) { cells.formUnion(b.changed(from: a)) }
        return cells
    }

    private func keep(_ p: Picture, _ name: String) {
        let a = XCTAttachment(screenshot: p.shot)
        a.name = name
        a.lifetime = .keepAlways
        add(a)
    }

    /// The app's machine window, whole (its title, toolbar and picture), as a person sees it: for the release's record.
    private func keepWindow(_ app: XCUIApplication, _ name: String) {
        let a = XCTAttachment(screenshot: app.windows.containing(.image, identifier: "screen").firstMatch.screenshot())
        a.name = name
        a.lifetime = .keepAlways
        add(a)
    }

    /// A cell's middle on the screen element, as XCUITest's normalized offset (the picture letterboxed in the view).
    private func at(_ screen: XCUIElement, _ cell: Cell) -> XCUICoordinate {
        let f = screen.frame
        let pw = min(f.width, f.height * 4 / 3), ph = pw * 3 / 4
        let x = ((f.width - pw) / 2 + (CGFloat(cell.col * 8) + 4) * pw / 640) / f.width
        let y = ((f.height - ph) / 2 + (CGFloat(cell.row * 16) + 8) * ph / 480) / f.height
        return screen.coordinate(withNormalizedOffset: CGVector(dx: x, dy: y))
    }

    /// The cells a pointer at `cell` covers: an arrow from the cell's middle, right and down.
    private func pointerBox(_ cell: Cell) -> Set<Cell> {
        var s = Set<Cell>()
        for r in (cell.row - 1)...(cell.row + 2) { for c in (cell.col - 1)...(cell.col + 2) { s.insert(Cell(c, r)) } }
        return s
    }

    /// A program started by name at the shell, from the picture's keys; its screen up (the title and status lines lit
    /// and settled).
    private func start(_ app: XCUIApplication, _ screen: XCUIElement, _ command: String, _ name: String) throws {
        app.typeText(command)
        app.typeKey(.return, modifierFlags: [])
        let up = eventually(40) {
            let p = self.picture(screen)
            return p.lit(row: 0) > 0.6 && p.lit(row: 29) > 0.6
        }
        let p = settled(screen, noise: clockCells, timeout: 8)
        keep(p, "\(name)-0-up")
        note("\(name) up: \(app.windows.containing(.image, identifier: "screen").firstMatch.title)")
        guard up else { throw CardTestError("\(name) didn't come up on the screen") }
    }

    /// Lines typed into the program, each ended with Return.
    private func typeLines(_ app: XCUIApplication, _ lines: [String]) {
        for l in lines {
            app.typeText(l)
            app.typeKey(.return, modifierFlags: [])
        }
        pause(1.5)
    }

    /// The File menu open in `after` and not in `before` (many cells changed where it drops).
    private func menuOpen(_ before: Picture, _ after: Picture, noise: Set<Cell>) -> Int {
        after.changed(from: before, rows: menuArea.rows, cols: menuArea.cols, ignoring: noise).count
    }

    /// The status line (Line and Col, without the clock) changed: the program took a key.
    private func statusChanged(_ before: Picture, _ after: Picture, noise: Set<Cell>) -> Bool {
        !after.changed(from: before, rows: statusLine.row...statusLine.row, cols: statusLine.cols, ignoring: noise).isEmpty
    }

    /// Check 3's shortcuts: Alt+F opens File, Escape closes it, and a typed key lands. The pointer stays where it is.
    private func shortcuts(_ app: XCUIApplication, _ screen: XCUIElement, _ name: String, _ check: String, noise: inout Set<Cell>) {
        let before = settled(screen, noise: noise)
        app.typeKey("f", modifierFlags: .option)
        let open = settled(screen, noise: noise)
        keep(open, "\(name)-\(check)-alt-f")
        let opened = menuOpen(before, open, noise: noise)
        XCTAssertGreaterThanOrEqual(opened, 12, "[\(check)] \(name): Alt+F didn't open the File menu (\(opened) cells changed where it drops)")
        app.typeKey(.escape, modifierFlags: [])
        let closed = settled(screen, noise: noise)
        keep(closed, "\(name)-\(check)-escape")
        let left = menuOpen(before, closed, noise: noise)
        XCTAssertEqual(left, 0, "[\(check)] \(name): Escape didn't close the File menu (\(left) cells still changed)")
        app.typeText("a")
        let typed = settled(screen, noise: noise)
        keep(typed, "\(name)-\(check)-typed")
        let landed = statusChanged(closed, typed, noise: noise)
        XCTAssertTrue(landed, "[\(check)] \(name): a typed key didn't land (the status line's Line and Col didn't change)")
        note("[\(check)] \(name): Alt+F changed \(opened) cells where File drops; after Escape \(left); a typed key \(landed ? "landed" : "didn't land")")
        noise = self.noise(screen) // the cursor has moved: its blink is elsewhere
    }

    /// Checks 1 to 4 in a program whose text holds the lines typed (rows 3 on, 40 columns at least).
    private func mouseChecks(_ app: XCUIApplication, _ screen: XCUIElement, _ name: String) {
        var noise = self.noise(screen)
        let rest = settled(screen, noise: noise)
        keep(rest, "\(name)-0-rest")
        note("\(name): the cells that change at rest: \(noise.subtracting(clockCells).sorted { ($0.row, $0.col) < ($1.row, $1.col) })")

        // Before the mouse: Alt+F and Escape, for comparison.
        shortcuts(app, screen, name, "0", noise: &noise)

        // 1. The pointer follows the Mac's.
        XCTContext.runActivity(named: "\(name) 1: the pointer follows the Mac's") { _ in
            let cells = [Cell(30, 14), Cell(60, 20), Cell(12, 24)]
            var shots: [Picture] = []
            for c in cells {
                at(screen, c).hover()
                pause(0.6)
                let p = settled(screen, noise: noise)
                keep(p, "\(name)-1-pointer-at-\(c.col)x\(c.row)")
                shots.append(p)
            }
            for i in cells.indices {
                let j = (i + 1) % cells.count
                let diff = shots[i].changed(from: shots[j], rows: 3...28, ignoring: noise)
                let here = diff.intersection(pointerBox(cells[i])), there = diff.intersection(pointerBox(cells[j]))
                let elsewhere = diff.subtracting(pointerBox(cells[i])).subtracting(pointerBox(cells[j]))
                note("[1] \(name): hovered at \(cells[i]), then \(cells[j]): \(diff.count) cells changed, \(here.count) at the first, \(there.count) at the second, \(elsewhere.count) elsewhere \(elsewhere.sorted { ($0.row, $0.col) < ($1.row, $1.col) }.prefix(8))")
                XCTAssertFalse(here.isEmpty, "[1] \(name): the OO-2's pointer isn't at \(cells[i]) when the Mac's is (nothing there changed as the Mac's moved on to \(cells[j]))")
                XCTAssertTrue(elsewhere.isEmpty, "[1] \(name): with the Mac's pointer moving from \(cells[i]) to \(cells[j]), cells changed elsewhere: \(elsewhere.sorted { ($0.row, $0.col) < ($1.row, $1.col) }.prefix(12))")
            }
        }

        // 3, after the moves.
        XCTContext.runActivity(named: "\(name) 3: the shortcuts after the mouse moves") { _ in
            shortcuts(app, screen, name, "3a", noise: &noise)
        }

        // 2. A click on File opens the menu.
        XCTContext.runActivity(named: "\(name) 2: a click on File opens it") { _ in
            at(screen, fileMenu).hover()
            pause(0.6)
            let before = settled(screen, noise: noise)
            keep(before, "\(name)-2-before-file-click")
            at(screen, fileMenu).click()
            let open = settled(screen, noise: noise)
            keep(open, "\(name)-2-file-clicked")
            let opened = menuOpen(before, open, noise: noise)
            note("[2] \(name): a click on File \(fileMenu) changed \(opened) cells where its menu drops")
            XCTAssertGreaterThanOrEqual(opened, 12, "[2] \(name): a click on File \(fileMenu) didn't open its menu (\(opened) cells changed where it drops)")
            app.typeKey(.escape, modifierFlags: [])
            let closed = settled(screen, noise: noise)
            XCTAssertEqual(menuOpen(before, closed, noise: noise), 0, "[2] \(name): Escape didn't close the menu the click opened")
        }

        // 2 and 4. A click in the text: no redraw, and the cursor there. The cursor's blink moves with it: the cells
        // at rest are found again after the click, and the typed key's check keeps the ones from before it, so the
        // clicked cell counts.
        let target = Cell(20, 5)
        let noiseBeforeClick = noise
        XCTContext.runActivity(named: "\(name) 4: a click in the text doesn't redraw the screen") { _ in
            at(screen, target).hover()
            pause(0.6)
            let before = settled(screen, noise: noise)
            keep(before, "\(name)-4-before-text-click")
            at(screen, target).click()
            let t0 = now()
            var redrawn: [(Double, Int)] = []
            var worst: Picture?
            while now() - t0 < 2.5 {
                let p = picture(screen)
                let bars = p.changed(from: before, rows: 0...1, ignoring: noise)
                    .union(p.changed(from: before, rows: statusLeft.row...statusLeft.row, cols: statusLeft.cols, ignoring: noise))
                if !bars.isEmpty {
                    redrawn.append((p.at - t0, bars.count))
                    if worst == nil { worst = p }
                }
            }
            if let worst { keep(worst, "\(name)-4-redrawn") }
            keep(settled(screen, noise: noise), "\(name)-4-after-text-click")
            noise = self.noise(screen)
            note("[4] \(name): after a click in the text at \(target), the menu bar and status line changed in \(redrawn.count) screenshots \(redrawn.map { String(format: "%.2fs:%d", $0.0, $0.1) })")
            XCTAssertTrue(redrawn.isEmpty, "[4] \(name): a click in the text redrew the screen: the menu bar or the status line's left end changed (\(redrawn.count) screenshots in 2.5 s, up to \(redrawn.map(\.1).max() ?? 0) cells)")
        }

        // 3, after the click.
        XCTContext.runActivity(named: "\(name) 3: the shortcuts after a click in the text") { _ in
            // Alt+F and Escape only: the typed key is the cursor's check, below.
            let before = settled(screen, noise: noise)
            app.typeKey("f", modifierFlags: .option)
            let open = settled(screen, noise: noise)
            keep(open, "\(name)-3b-alt-f")
            let opened = menuOpen(before, open, noise: noise)
            XCTAssertGreaterThanOrEqual(opened, 12, "[3] \(name): after a click in the text, Alt+F didn't open the File menu (\(opened) cells)")
            app.typeKey(.escape, modifierFlags: [])
            let closed = settled(screen, noise: noise)
            let left = menuOpen(before, closed, noise: noise)
            XCTAssertEqual(left, 0, "[3] \(name): after a click in the text, Escape didn't close the File menu (\(left) cells)")
            note("[3b] \(name): after the click, Alt+F changed \(opened) cells; after Escape \(left)")
        }

        // 2 and 3. The key typed after the click lands at the clicked cell.
        XCTContext.runActivity(named: "\(name) 2: the cursor is where the click was") { _ in
            let away = Cell(70, 24)
            at(screen, away).hover()
            pause(0.6)
            let before = settled(screen, noise: noise)
            app.typeText("#")
            let after = settled(screen, noise: noise)
            keep(after, "\(name)-2-typed-after-click")
            let text = after.changed(from: before, rows: 3...28, ignoring: noiseBeforeClick.union(pointerBox(away)))
            let first = text.min { ($0.row, $0.col) < ($1.row, $1.col) }
            let rows = Set(text.map(\.row))
            note("[2] \(name): a key typed after the click at \(target) changed \(text.count) text cells, the first \(first.map { "\($0)" } ?? "none"), on rows \(rows.sorted()); the status line \(statusChanged(before, after, noise: noise) ? "changed" : "didn't change")")
            XCTAssertEqual(first, target, "[2] \(name): the key typed after a click at \(target) landed at \(first.map { "\($0)" } ?? "no cell"), not there")
            XCTAssertEqual(rows, [target.row], "[2] \(name): the key typed after the click changed rows \(rows.sorted()), not just \(target.row)")
            XCTAssertTrue(statusChanged(before, after, noise: noise), "[3] \(name): after a click in the text, a typed key didn't land (the status line didn't change)")
        }
    }

    /// Check 8 in a program whose text holds the lines typed, the cursor at its end: ⌘Z twice takes back two words
    /// typed (a word a step), ⇧⌘Z twice makes them again, and ⌘F finds `word` (on the first line) round the top.
    private func undoRedoWrap(_ app: XCUIApplication, _ screen: XCUIElement, _ name: String, find word: String) {
        let noise = self.noise(screen)
        let before = settled(screen, noise: noise)
        keep(before, "\(name)-8-before")
        app.typeText("undo me")
        let typed = settled(screen, noise: noise)
        keep(typed, "\(name)-8-typed")
        let made = typed.changed(from: before, rows: 3...27, ignoring: noise).count
        XCTAssertGreaterThanOrEqual(made, 5, "[8] \(name): the two words typed changed only \(made) cells")
        app.typeKey("z", modifierFlags: .command)
        pause(0.5)
        app.typeKey("z", modifierFlags: .command)
        let undone = settled(screen, noise: noise)
        keep(undone, "\(name)-8-cmd-z-twice")
        let left = undone.changed(from: before, rows: 3...27, ignoring: noise).count
        XCTAssertLessThanOrEqual(left, 1, "[8] \(name): ⌘Z twice didn't take back the two words (\(left) cells differ from before them)")
        app.typeKey("z", modifierFlags: [.command, .shift])
        pause(0.5)
        app.typeKey("z", modifierFlags: [.command, .shift])
        let redone = settled(screen, noise: noise)
        keep(redone, "\(name)-8-shift-cmd-z-twice")
        keepWindow(app, "\(name)-8-window-redone")
        // (the cursor is after the words again: its blink there may differ by a cell)
        let differ = redone.changed(from: typed, rows: 3...27, ignoring: noise).count
        XCTAssertLessThanOrEqual(differ, 1, "[8] \(name): ⇧⌘Z twice didn't make the two words again (\(differ) cells differ from them typed)")
        note("[8] \(name): two words typed changed \(made) cells; after ⌘Z twice \(left) differ from before; after ⇧⌘Z twice \(differ) from typed")

        let found = settled(screen, noise: noise)
        app.typeKey("f", modifierFlags: .command)
        let dialog = settled(screen, noise: noise)
        keep(dialog, "\(name)-8-find")
        app.typeText(word)
        app.typeKey(.return, modifierFlags: [])
        let wrapped = settled(screen, noise: noise)
        keep(wrapped, "\(name)-8-wrapped")
        keepWindow(app, "\(name)-8-window")
        // The wrap's message ("Search wrapped to the top", 25 characters) where Line and Col were, or beside them: a
        // find that doesn't wrap changes only Line's and Col's digits, a few cells.
        let said = wrapped.changed(from: found, rows: statusLine.row...statusLine.row, cols: statusLine.cols, ignoring: noise).count
        let shut = wrapped.changed(from: found, rows: 4...27, cols: 10...70, ignoring: noise).count
        note("[8] \(name): ⌘F, \"\(word)\", Return: \(said) cells of the status line changed (the wrap's message); \(shut) cells of the text area differ from before Find")
        XCTAssertGreaterThanOrEqual(said, 12, "[8] \(name): finding \"\(word)\" from the end said nothing on the status line (\(said) cells): no wrap")
    }

    /// The status line's Line and Col (without the clock) are the same in both: the cursor is in the same place.
    private func sameStatus(_ a: Picture, _ b: Picture) -> Bool { !statusChanged(a, b, noise: clockCells) }

    /// A key typed to the picture, the screen settled after it, kept as `name`.
    private func after(_ app: XCUIApplication, _ screen: XCUIElement, _ key: XCUIKeyboardKey,
                       _ mods: XCUIElement.KeyModifierFlags, _ name: String, check: Int = 9) -> Picture {
        app.typeKey(key, modifierFlags: mods)
        pause(1) // the key on the screen (well under 1 s, check 5), then the cursor's blink where it now is left out
        let p = settled(screen, noise: noise(screen))
        keep(p, "EDIT-\(check)-\(name)")
        return p
    }

    /// Lines of the test's own, 40 columns and more, so the clicks land in text whatever the card's files hold.
    private func lines(_ n: Int, numbered: Bool) -> [String] {
        (1...n).map { numbered ? "\($0)0 REM the quick brown fox jumps over the lazy dog" : "line \($0): the quick brown fox jumps over the lazy dog" }
    }

    // MARK: the tests

    /// Checks 1 to 4 in EDIT, on a file of the test's naming (new: it is never saved).
    func testEditFollowsTheMouseAndKeepsItsKeysAfterIt() throws {
        let (app, screen, has) = try boot()
        defer { keepNotes("EDIT-notes") }
        guard has.edit else { throw CardTestError("the card has no EDIT.APP (OODOS 2.5 or later has)") }
        try start(app, screen, "edit uitest.txt", "EDIT")
        typeLines(app, lines(6, numbered: false))
        mouseChecks(app, screen, "EDIT")
    }

    /// Check 7: Settings ▸ Keyboard's defaults in EDIT: ⌘F is Ctrl+F, Find, whose dialog opens over the text (many
    /// cells change in its middle rows), and Escape closes it.
    func testEditTakesCommandShortcutsAsItsControlKeys() throws {
        let (app, screen, has) = try boot()
        defer { keepNotes("EDIT-command-keys") }
        guard has.edit else { throw CardTestError("the card has no EDIT.APP (OODOS 2.5 or later has)") }
        try start(app, screen, "edit uitest.txt", "EDIT")
        typeLines(app, lines(6, numbered: false))
        let noise = self.noise(screen)
        let before = settled(screen, noise: noise)
        keep(before, "EDIT-7-before")
        app.typeKey("f", modifierFlags: .command)
        let open = settled(screen, noise: noise)
        keep(open, "EDIT-7-cmd-f")
        let opened = open.changed(from: before, rows: 3...27, ignoring: noise).count
        XCTAssertGreaterThanOrEqual(opened, 40, "[7] EDIT: ⌘F didn't open Find (\(opened) cells changed)")
        app.typeKey(.escape, modifierFlags: [])
        let closed = settled(screen, noise: noise)
        keep(closed, "EDIT-7-escape")
        let left = closed.changed(from: before, rows: 3...27, ignoring: noise).count
        XCTAssertLessThan(left, 4, "[7] EDIT: Escape didn't close Find (\(left) cells still changed)")
        note("[7] EDIT: ⌘F changed \(opened) cells (Find); after Escape \(left)")
    }

    /// Check 9: the Command- and Option-arrows (Settings ▸ Keyboard's defaults) in EDIT, each compared with the key
    /// it stands for, by the status line's Line and Col, on a line of text (line 7, 51 characters).
    func testEditTakesCommandAndOptionArrowsAsHomeEndAndThePageKeys() throws {
        let (app, screen, has) = try boot()
        defer { keepNotes("EDIT-arrows") }
        guard has.edit else { throw CardTestError("the card has no EDIT.APP (OODOS 2.5 or later has)") }
        try start(app, screen, "edit uitest.txt", "EDIT")
        typeLines(app, lines(7, numbered: false))
        let start = after(app, screen, .upArrow, [], "start") // line 7, column 1

        let cmdRight = after(app, screen, .rightArrow, .command, "cmd-right")
        XCTAssertFalse(sameStatus(start, cmdRight), "[9] EDIT: ⌘→ didn't move the cursor (Line and Col as before)")
        let cmdLeft = after(app, screen, .leftArrow, .command, "cmd-left")
        XCTAssertTrue(sameStatus(start, cmdLeft), "[9] EDIT: ⌘← didn't bring the cursor back to the line's start")
        let end = after(app, screen, .end, [], "end")
        XCTAssertTrue(sameStatus(cmdRight, end), "[9] EDIT: ⌘→ and End left the cursor in different places")
        let home = after(app, screen, .home, [], "home")
        XCTAssertTrue(sameStatus(start, home), "[9] EDIT: Home didn't bring the cursor back to the line's start")
        note("[9] EDIT: ⌘→ \(sameStatus(cmdRight, end) ? "as End" : "not as End"); ⌘← \(sameStatus(start, cmdLeft) ? "as Home" : "not as Home")")

        let word = after(app, screen, .rightArrow, .option, "opt-right")
        XCTAssertFalse(sameStatus(start, word), "[9] EDIT: ⌥→ didn't move the cursor")
        XCTAssertFalse(sameStatus(cmdRight, word), "[9] EDIT: ⌥→ went to the line's end, not a word right")
        // Option's own Alt let go with nothing between would be a tap, which lights the menu bar (as F10).
        let bar = word.changed(from: start, rows: 1...1, ignoring: clockCells).count
        XCTAssertEqual(bar, 0, "[9] EDIT: ⌥→ lit the menu bar (\(bar) cells changed): Alt reached EDIT as a tap")
        let wordBack = after(app, screen, .leftArrow, .option, "opt-left")
        XCTAssertTrue(sameStatus(start, wordBack), "[9] EDIT: ⌥← didn't come back a word, to the line's start")
        note("[9] EDIT: ⌥→ \(sameStatus(start, word) || sameStatus(cmdRight, word) ? "didn't move a word" : "moved a word"); ⌥← \(sameStatus(start, wordBack) ? "came back" : "didn't come back")")

        // ⇧⌘→ selects to the end as Shift+End does: many cells of line 7 change, the same as Shift+End's.
        let selected = after(app, screen, .rightArrow, [.command, .shift], "shift-cmd-right")
        let lit = selected.changed(from: start, rows: 3...27, ignoring: noise(screen)).count
        XCTAssertGreaterThanOrEqual(lit, 20, "[9] EDIT: ⇧⌘→ selected nothing (\(lit) cells changed)")
        XCTAssertTrue(sameStatus(cmdRight, selected), "[9] EDIT: ⇧⌘→ didn't leave the cursor at the line's end")
        _ = after(app, screen, .home, [], "home-again")
        let shiftEnd = after(app, screen, .end, .shift, "shift-end")
        let differ = shiftEnd.changed(from: selected, rows: 3...27, ignoring: noise(screen)).count
        XCTAssertLessThanOrEqual(differ, 2, "[9] EDIT: ⇧⌘→ and Shift+End selected differently (\(differ) cells differ)")
        note("[9] EDIT: ⇧⌘→ changed \(lit) cells of the text; \(differ) differ from Shift+End's")
        _ = after(app, screen, .home, [], "home-last")

        // ⌘↑ and ⌘↓ as Page Up and Page Down, in a text longer than the window (30 short lines more, the cursor at
        // its end): each pair from where the last left the cursor, the same places.
        _ = after(app, screen, .downArrow, [], "line-8")
        typeLines(app, Array(repeating: "x", count: 30))
        let bottom = after(app, screen, .end, [], "bottom")
        let cmdUp = after(app, screen, .upArrow, .command, "cmd-up")
        XCTAssertFalse(sameStatus(bottom, cmdUp), "[9] EDIT: ⌘↑ didn't move the cursor a page up")
        let cmdDown = after(app, screen, .downArrow, .command, "cmd-down")
        let pageUp = after(app, screen, .pageUp, [], "page-up")
        let pageDown = after(app, screen, .pageDown, [], "page-down")
        XCTAssertTrue(sameStatus(cmdUp, pageUp), "[9] EDIT: ⌘↑ and Page Up left the cursor in different places")
        XCTAssertTrue(sameStatus(cmdDown, pageDown), "[9] EDIT: ⌘↓ and Page Down left the cursor in different places")
        note("[9] EDIT: ⌘↑ \(sameStatus(cmdUp, pageUp) ? "as" : "not as") Page Up (it \(sameStatus(bottom, cmdUp) ? "didn't move" : "moved") the cursor); ⌘↓ \(sameStatus(cmdDown, pageDown) ? "as" : "not as") Page Down (it \(sameStatus(cmdUp, cmdDown) ? "didn't move" : "moved") the cursor)")
        keepWindow(app, "EDIT-9-window")
    }

    /// Check 12: Shift with the arrows marks text in EDIT (issue 19), each mark judged by typing over it as many
    /// letters as it holds: a marked block is replaced, so only those cells of the line change; with nothing marked
    /// the letters go in and the rest of the line moves right (forty cells and more). The cells shown marked are said,
    /// not checked (after ← the cursor's blink sits on one of them). Shift held over three presses of → and of ←, as a
    /// person holds it (XCUIElement.perform(withKeyModifiers:): Shift goes down once); Shift pressed with a single →
    /// (XCUITest's typeKey presses and lets go of Shift around its key, so each such press starts a block of its own,
    /// as on any PC keyboard); and Shift+Home from a line's end, as ⇧⌘← selects.
    func testEditMarksTextByShiftWithTheArrows() throws {
        let (app, screen, has) = try boot()
        defer { keepNotes("EDIT-shift-arrows") }
        guard has.edit else { throw CardTestError("the card has no EDIT.APP (OODOS 2.5 or later has)") }
        try start(app, screen, "edit uitest.txt", "EDIT")
        typeLines(app, lines(7, numbered: false))
        /// The cells of line n's row (the text starts at row 3) that differ between two pictures.
        func changed(_ a: Picture, _ b: Picture, line: Int) -> Int {
            b.changed(from: a, rows: (line + 2)...(line + 2), ignoring: noise(screen)).count
        }
        /// `key` pressed n times with Shift held throughout, the screen settled after them, kept as `name`.
        func held(_ key: XCUIKeyboardKey, _ n: Int, _ name: String) -> Picture {
            XCUIElement.perform(withKeyModifiers: .shift) { for _ in 0..<n { app.typeKey(key, modifierFlags: .shift) } }
            pause(1)
            let p = settled(screen, noise: noise(screen))
            keep(p, "EDIT-12-\(name)")
            return p
        }
        /// `text` typed over what is marked; how many cells of line n changed.
        func over(_ marked: Picture, _ text: String, line: Int, _ name: String) -> Int {
            app.typeText(text)
            pause(1)
            let p = settled(screen, noise: noise(screen))
            keep(p, "EDIT-12-\(name)")
            return changed(marked, p, line: line)
        }

        // Shift held over → three times from line 7's start: "lin" marked, then typed over.
        let start7 = after(app, screen, .upArrow, [], "line-7", check: 12)
        let right = held(.rightArrow, 3, "shift-right")
        keepWindow(app, "EDIT-12-shift-right-window")
        let lit = changed(start7, right, line: 7)
        let overRight = over(right, "xyz", line: 7, "shift-right-typed")
        XCTAssertLessThanOrEqual(overRight, 4, "[12] EDIT: Shift+→ three times marked nothing: typed over, \(overRight) cells of the line changed (the letters went in)")
        note("[12] EDIT: Shift held, → x3: \(lit) cells shown marked; \"xyz\" over it changed \(overRight) cells of line 7")

        // Shift held over ← three times from line 6's seventh column: "e 6" marked, then typed over.
        _ = after(app, screen, .upArrow, [], "line-6", check: 12)
        _ = after(app, screen, .home, [], "home-6", check: 12)
        for _ in 0..<5 { app.typeKey(.rightArrow, modifierFlags: []) }
        let start6 = after(app, screen, .rightArrow, [], "col-7", check: 12)
        let left = held(.leftArrow, 3, "shift-left")
        let litLeft = changed(start6, left, line: 6)
        let overLeft = over(left, "xyz", line: 6, "shift-left-typed")
        XCTAssertLessThanOrEqual(overLeft, 4, "[12] EDIT: Shift+← three times marked nothing: typed over, \(overLeft) cells of the line changed (the letters went in)")
        note("[12] EDIT: Shift held, ← x3: \(litLeft) cells shown marked; \"xyz\" over it changed \(overLeft) cells of line 6")

        // Shift+→ once, as typeKey presses it (Shift down and up around the arrow) from line 5's start: "l" marked.
        _ = after(app, screen, .upArrow, [], "line-5", check: 12)
        _ = after(app, screen, .home, [], "home-5", check: 12)
        let once = after(app, screen, .rightArrow, .shift, "shift-right-once", check: 12)
        let overOnce = over(once, "x", line: 5, "shift-right-once-typed")
        XCTAssertLessThanOrEqual(overOnce, 2, "[12] EDIT: Shift+→ marked nothing: typed over, \(overOnce) cells of the line changed (the letter went in)")
        note("[12] EDIT: Shift+→ once, \"x\" over it changed \(overOnce) cells of line 5")

        // Shift+Home from line 4's end selects the line, and ⇧⌘← does the same.
        _ = after(app, screen, .upArrow, [], "line-4", check: 12)
        let end = after(app, screen, .end, [], "end-4", check: 12)
        let shiftHome = after(app, screen, .home, .shift, "shift-home", check: 12)
        let litHome = changed(end, shiftHome, line: 4)
        XCTAssertGreaterThanOrEqual(litHome, 20, "[12] EDIT: Shift+Home selected nothing (\(litHome) cells of the line changed)")
        _ = after(app, screen, .end, [], "end-4-again", check: 12)
        let cmdShiftLeft = after(app, screen, .leftArrow, [.command, .shift], "shift-cmd-left", check: 12)
        let differ = cmdShiftLeft.changed(from: shiftHome, rows: 3...27, ignoring: noise(screen)).count
        XCTAssertLessThanOrEqual(differ, 2, "[12] EDIT: ⇧⌘← and Shift+Home selected differently (\(differ) cells differ)")
        note("[12] EDIT: Shift+Home changed \(litHome) cells of line 4; ⇧⌘← differs from it in \(differ)")
        keepWindow(app, "EDIT-12-window")
    }

    /// Check 5: each key's time from being sent to the first screenshot showing it, typed and cursor moves, the mouse
    /// never over the picture.
    func testEditTimePerKey() throws {
        let (app, screen, has) = try boot()
        defer { keepNotes("EDIT-timing") }
        guard has.edit else { throw CardTestError("the card has no EDIT.APP (OODOS 2.5 or later has)") }
        try start(app, screen, "edit uitest.txt", "EDIT")
        typeLines(app, lines(7, numbered: false)) // the cursor on line 8: five Ups stay in the text
        var noise = self.noise(screen)
        func timed(_ what: String, _ send: () -> Void) -> (send: Double, screen: Double) {
            let before = settled(screen, noise: noise)
            let t0 = now()
            send()
            let sent = now() - t0
            var seen = Double.infinity
            while now() - t0 < 10 {
                let p = picture(screen)
                if statusChanged(before, p, noise: noise) {
                    seen = now() - t0
                    break
                }
            }
            noise = self.noise(screen)
            return (sent, seen)
        }
        var typed: [(send: Double, screen: Double)] = [], moves: [(send: Double, screen: Double)] = []
        for ch in ["x", "y", "z", "x", "y"] { typed.append(timed("key \(ch)") { app.typeKey(ch, modifierFlags: []) }) }
        for _ in 0..<5 { moves.append(timed("up") { app.typeKey(.upArrow, modifierFlags: []) }) }
        keep(settled(screen, noise: noise), "EDIT-5-after-keys")
        func fmt(_ t: [(send: Double, screen: Double)]) -> String {
            t.map { String(format: "%.2f (sent %.2f)", $0.screen, $0.send) }.joined(separator: ", ")
        }
        note("[5] EDIT: a typed key to the screen, s: \(fmt(typed)); max \(String(format: "%.2f", typed.map(\.screen).max() ?? 0)); limit \(keyLimit)")
        note("[5] EDIT: a cursor move (Up) to the screen, s: \(fmt(moves)); max \(String(format: "%.2f", moves.map(\.screen).max() ?? 0)); limit \(keyLimit)")
        for (i, t) in typed.enumerated() {
            XCTAssertLessThanOrEqual(t.screen, keyLimit, "[5] EDIT: typed key \(i + 1) took \(t.screen) s to reach the screen (limit \(keyLimit) s)")
        }
        for (i, t) in moves.enumerated() {
            XCTAssertLessThanOrEqual(t.screen, keyLimit, "[5] EDIT: cursor move \(i + 1) took \(t.screen) s to reach the screen (limit \(keyLimit) s)")
        }
    }

    /// Check 8 in EDIT, from OODOS 2.7: Undo and Redo by ⌘Z and ⇧⌘Z, and Find round the top.
    func testEditUndoesAndRedoesByCommandKeysAndFindWraps() throws {
        let (app, screen, has) = try boot()
        defer { keepNotes("EDIT-undo") }
        guard has.basic else { throw XCTSkip("Undo and Redo of many steps and the wrap come with OODOS 2.7 (BASIC.APP's card): \(has.version)") }
        try start(app, screen, "edit uitest.txt", "EDIT")
        typeLines(app, lines(6, numbered: false))
        undoRedoWrap(app, screen, "EDIT", find: "line")
    }

    /// Check 8 in BASIC, from OODOS 2.7.
    func testBasicUndoesAndRedoesByCommandKeysAndFindWraps() throws {
        let (app, screen, has) = try boot()
        defer { keepNotes("BASIC-undo") }
        guard has.basic else { throw XCTSkip("the card has no BASIC.APP (OODOS 2.7 and later have): \(has.version)") }
        try start(app, screen, "basic", "BASIC")
        typeLines(app, ["10 PRINT \"HELLO FROM THE MAC\""] + (2...6).map { "\($0)0 REM the quick brown fox jumps over the lazy dog" })
        undoRedoWrap(app, screen, "BASIC", find: "PRINT")
    }

    /// Check 6: BASIC, from OODOS 2.7: two lines typed, F5 runs them on OOBASIC's screen, a key comes back, and
    /// checks 1 to 4 there.
    func testBasicRunsAProgramAndFollowsTheMouse() throws {
        let (app, screen, has) = try boot()
        defer { keepNotes("BASIC-notes") }
        guard has.basic else { throw XCTSkip("the card has no BASIC.APP (OODOS 2.7 and later have): \(has.version)") }
        try start(app, screen, "basic", "BASIC")
        // Two lines to run, then REM lines for the clicks (40 columns and more, rows 3 on).
        typeLines(app, ["10 PRINT \"HELLO FROM THE MAC\"", "20 PRINT 6*7"] + (3...8).map { "\($0)0 REM the quick brown fox jumps over the lazy dog" })
        let noise = self.noise(screen)
        let before = settled(screen, noise: noise)
        keep(before, "BASIC-6-program")
        app.typeKey(.F5, modifierFlags: [])
        let ran = eventually(20) { self.picture(screen).changed(from: before, ignoring: noise).count > 200 }
        let run = settled(screen, noise: clockCells, timeout: 8)
        keep(run, "BASIC-6-run")
        XCTAssertTrue(ran, "[6] BASIC: F5 didn't give the screen to OOBASIC")
        app.typeKey(.space, modifierFlags: [])
        let back = eventually(20) { self.picture(screen).changed(from: before, rows: 0...28, ignoring: noise).count < 12 }
        let after = settled(screen, noise: noise)
        keep(after, "BASIC-6-back")
        note("[6] BASIC: F5 \(ran ? "ran the program on OOBASIC's screen" : "didn't run it"); a key \(back ? "came back to the IDE" : "didn't come back")")
        XCTAssertTrue(back, "[6] BASIC: a key after the run didn't bring the IDE back as it was")
        mouseChecks(app, screen, "BASIC")
    }

    // MARK: check 11, ⌥⇧→ in Compare

    /// The machine's window to the front by its title bar, a click on the picture (at the shell's prompt), the
    /// pointer off it: the picture has the keys, as boot() leaves it.
    private func keysToThePicture(_ app: XCUIApplication, _ screen: XCUIElement) {
        let main = app.windows.containing(.image, identifier: "screen").firstMatch
        main.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0)).withOffset(CGVector(dx: 0, dy: 12)).click()
        pause(0.5)
        screen.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).click()
        pause(0.5)
        offThePicture(app)
    }

    /// Check 11: two files compared in EDIT, the cursor in their one difference (line 1, the left window's), then
    /// ⌥⇧→. With `ctrlShift`, Settings ▸ Keyboard's ⌥⇧→ is set to Ctrl+Shift+→ first, in the pane.
    private func compareOptionShiftRight(ctrlShift: Bool) throws {
        let name = ctrlShift ? "compare-ctrl-shift" : "compare-alt-shift"
        let (app, screen, has) = try boot()
        defer { keepNotes("EDIT-\(name)") }
        guard has.edit else { throw XCTSkip("the card has no EDIT.APP (OODOS 2.5 or later has)") }
        // Two files a word apart, made at the shell (COM1's terminal): the left (cmpb, compared from) has "fox".
        menu(app, "Machine", "Serial Terminal")
        XCTAssertTrue(app.textViews["terminal"].waitForExistence(timeout: 10), "[11] no terminal")
        _ = shell(app, "echo the quick brown cat jumps over the lazy dog > cmpa.txt")
        _ = shell(app, "echo the quick brown fox jumps over the lazy dog > cmpb.txt")
        let tw = app.windows["terminal"]
        if tw.exists { tw.buttons[XCUIIdentifierCloseWindow].click() }
        pause(1)

        let pick = app.popUpButtons["arrowkey-opt-shift-right"]
        app.typeKey(",", modifierFlags: .command)
        // Its tab: Settings opens on the one last shown, which may be Controllers.
        let keyboardTab = app.toolbars.buttons["Keyboard"]
        XCTAssertTrue(keyboardTab.waitForExistence(timeout: 10), "[11] no Settings window")
        keyboardTab.click()
        XCTAssertTrue(pick.waitForExistence(timeout: 10), "[11] no ⌥⇧→ choice in Settings ▸ Keyboard")
        XCTAssertEqual(pick.value as? String, "Alt+Shift+→ (as on a PC keyboard)", "[11] ⌥⇧→ isn't Alt+Shift+→ by default")
        let settings = app.windows.containing(.popUpButton, identifier: "arrowkey-opt-shift-right").firstMatch
        if ctrlShift {
            pick.click()
            let item = app.menuItems["Ctrl+Shift+→ (select by word)"]
            XCTAssertTrue(item.waitForExistence(timeout: 5), "[11] no Ctrl+Shift+→ choice")
            item.click()
            XCTAssertTrue(eventually(5) { pick.value as? String == "Ctrl+Shift+→ (select by word)" },
                          "[11] ⌥⇧→ didn't change to Ctrl+Shift+→: \(pick.value ?? "none")")
        }
        let shot = XCTAttachment(screenshot: settings.screenshot())
        shot.name = "\(name)-settings-keyboard"
        shot.lifetime = .keepAlways
        add(shot)
        settings.typeKey("w", modifierFlags: .command)
        pause(1)
        keysToThePicture(app, screen)

        try start(app, screen, "edit cmpa.txt cmpb.txt", "EDIT")
        pause(3) // the second file loaded, its window (cmpb) in front
        var noise = self.noise(screen)
        let loaded = settled(screen, noise: noise)
        keep(loaded, "EDIT-11-\(name)-loaded")
        app.typeKey("w", modifierFlags: .option) // Window
        let windowMenu = settled(screen, noise: noise)
        app.typeKey("m", modifierFlags: []) // Compare...
        let dialog = settled(screen, noise: noise)
        keep(dialog, "EDIT-11-\(name)-dialog")
        let opened = dialog.changed(from: windowMenu, rows: 3...27, ignoring: noise).count
        guard opened >= 40 else {
            keepWindow(app, "EDIT-11-\(name)-no-compare")
            throw XCTSkip("[11] the card's EDIT has no Compare (Window, Compare... opened nothing: \(opened) cells changed): \(has.version)")
        }
        pause(1) // the dialog's focus set, the other window chosen
        app.typeKey(.return, modifierFlags: [])
        pause(2)
        noise = self.noise(screen)
        let compared = settled(screen, noise: noise)
        keep(compared, "EDIT-11-\(name)-compared")
        keepWindow(app, "EDIT-11-\(name)-compared-window")
        let tiled = compared.changed(from: loaded, rows: 2...27, ignoring: noise).count
        XCTAssertGreaterThanOrEqual(tiled, 40, "[11] Compare didn't put the windows side by side (\(tiled) cells changed)")

        app.typeKey(.rightArrow, modifierFlags: [.option, .shift])
        pause(1)
        let after = settled(screen, noise: noise.union(self.noise(screen)))
        keep(after, "EDIT-11-\(name)-opt-shift-right")
        keepWindow(app, "EDIT-11-\(name)-opt-shift-right-window")
        let quiet = noise.union(self.noise(screen))
        let right = after.changed(from: compared, rows: 2...28, cols: 41...78, ignoring: quiet).count
        let left = after.changed(from: compared, rows: 2...28, cols: 2...38, ignoring: quiet).count
        let bar = after.changed(from: compared, rows: 1...1, ignoring: quiet).count
        note("[11] \(name): Compare changed \(tiled) cells; ⌥⇧→ changed \(right) cells of the right window, \(left) of the left, \(bar) of the menu bar")
        XCTAssertEqual(bar, 0, "[11] \(name): ⌥⇧→ lit the menu bar (\(bar) cells): Alt reached EDIT as a tap")
        if ctrlShift {
            // Ctrl+Shift+→: a word selected in the left window; nothing copied.
            XCTAssertEqual(right, 0, "[11] ⌥⇧→ as Ctrl+Shift+→ changed the right window (\(right) cells): it copied")
            XCTAssertGreaterThanOrEqual(left, 3, "[11] ⌥⇧→ as Ctrl+Shift+→ selected nothing in the left window (\(left) cells)")
        } else {
            // Alt+Shift+→: Copy to the right, the left's "fox" over the right's "cat" (and its marks gone).
            XCTAssertGreaterThanOrEqual(right, 3, "[11] ⌥⇧→ as Alt+Shift+→ didn't copy to the right (\(right) cells of the right window changed)")
        }
    }

    /// Check 11 with Settings ▸ Keyboard's defaults: ⌥⇧→ is Alt+Shift+→, Compare's Copy to the right.
    func testEditCompareCopiesToTheRightByOptionShiftRight() throws {
        try compareOptionShiftRight(ctrlShift: false)
    }

    /// Check 11 with ⌥⇧→ set to Ctrl+Shift+→ in the pane: it selects a word, and copies nothing.
    func testEditCompareSelectsAWordByOptionShiftRightSetToCtrlShift() throws {
        try compareOptionShiftRight(ctrlShift: true)
    }

    // MARK: check 10, the shell's line (the shell 8)

    /// Two cells' masks the same glyph: at most a few pixels apart (the screenshot's scaling).
    private static func sameGlyph(_ a: [Bool], _ b: [Bool]) -> Bool {
        zip(a, b).filter { $0 != $1 }.count <= 4
    }

    /// The picture's last row with anything on it (the line being typed).
    private static func lastLine(_ p: Picture) -> Int? {
        (0..<Picture.rows).last { row in (0..<Picture.cols).contains { p.mask(Cell($0, row)).contains(true) } }
    }

    /// The glyphs check 10 has seen, by the character typed: learnt from each command line as it was typed at a
    /// fresh prompt (the prompt, a space, then the text as typed), so an output line is read against the screen's own
    /// letters and no pixel is pinned. In the case typed: the OO-2's Caps Lock, which follows the Mac's, changes both
    /// alike.
    private var glyphs: [Character: [Bool]] = [:]

    /// The text just typed at a fresh prompt, once the picture shows it, its letters learnt; the picture.
    @discardableResult
    private func learn(_ screen: XCUIElement, _ text: String, noise: Set<Cell>) -> Picture {
        let start = prompt.count + 1
        var row = 0
        _ = eventually(10) {
            let p = self.picture(screen)
            guard let r = Self.lastLine(p) else { return false }
            row = r
            return p.mask(Cell(start + text.count - 1, r)).contains(true)
        }
        let p = settled(screen, noise: noise)
        row = Self.lastLine(p) ?? row
        for (i, ch) in text.enumerated() where ch != " " && glyphs[ch] == nil {
            glyphs[ch] = p.mask(Cell(start + i, row))
        }
        return p
    }

    /// How many of the picture's rows are `line` alone: its letters from column 0, each as learnt, the rest blank.
    private func count(_ p: Picture, _ line: String) -> Int {
        let want = line.map { glyphs[$0] }
        guard !want.contains(where: { $0 == nil }) else { return 0 }
        return (0..<Picture.rows).filter { row in
            for (col, g) in want.enumerated() where !Self.sameGlyph(p.mask(Cell(col, row)), g!) { return false }
            return (line.count..<Picture.cols).allSatisfy { !p.mask(Cell($0, row)).contains(true) }
        }.count
    }

    /// Keys to the picture (the USB keyboard): text, then the keys given.
    private func keys(_ app: XCUIApplication, _ text: String, _ then: [XCUIKeyboardKey] = []) {
        if !text.isEmpty { app.typeText(text) }
        for k in then { app.typeKey(k, modifierFlags: []) }
    }

    /// Check 10: the shell's line keys on the OO-2's own keyboard, all read from the picture. Not from COM1's
    /// terminal: from OODOS 2.13 (oodos issue 95) the USB keyboard and the screen are a terminal of their own, and
    /// COM1 no longer echoes what ran there.
    func testShellLineKeysOnTheOO2Keyboard() throws {
        let (app, screen, has) = try boot()
        defer { keepNotes("shell-notes") }
        // The shell's version: OODOS 2.9 on says it on a line of its own ("OOShell 12"); before, VER's one line
        // ended "the shell 11".
        guard let r = has.version.range(of: "OOShell ") ?? has.version.range(of: "the shell "),
              let v = Int(has.version[r.upperBound...].prefix(while: { $0.isNumber })), v >= 8 else {
            throw XCTSkip("[10] the card's shell is before 8 (\(has.version)): no line editing to check")
        }
        let quiet = self.noise(screen)
        func ran(_ line: String, _ times: Int = 1) -> Bool { eventually(15) { self.count(self.picture(screen), line) >= times } }
        /// The lit pixels in rows 2-28, columns 1-78: below the top row (whose glyphs reach a pixel or two into row
        /// 1 as the screenshot is scaled) and inside the 1-pixel frame lines the element's screenshot has at its
        /// edges.
        func litBelowTop(_ p: Picture) -> Int {
            var n = 0
            for y in 2 * 16..<29 * 16 {
                for x in 8..<79 * 8 {
                    let i = (y * Picture.width + x) * 4
                    if Int(p.rgba[i]) + Int(p.rgba[i + 1]) + Int(p.rgba[i + 2]) > 60 { n += 1 }
                }
            }
            return n
        }

        // Two commands, then Up twice and Return: the first again.
        keys(app, "echo first")
        learn(screen, "echo first", noise: quiet)
        keys(app, "", [.return])
        keys(app, "echo second")
        learn(screen, "echo second", noise: quiet)
        keys(app, "", [.return])
        XCTAssertTrue(ran("first") && ran("second"), "[10] the two commands didn't run")
        keepWindow(app, "shell-10-1-two-commands")
        keys(app, "", [.upArrow, .upArrow])
        pause(1)
        keepWindow(app, "shell-10-2-up-twice")
        keys(app, "", [.return])
        let again = ran("first", 2)
        XCTAssertTrue(again, "[10] Up twice and Return didn't run the first command again")
        note("[10] Up twice, Return: \(again ? "the first command ran again" : "not run again")")

        // Down at a half-typed line does nothing; Return runs it.
        keys(app, "echo half")
        learn(screen, "echo half", noise: quiet)
        keys(app, "", [.downArrow])
        pause(2)
        let early = count(picture(screen), "half")
        keepWindow(app, "shell-10-3-down-at-a-half-line")
        keys(app, "", [.return])
        let half = ran("half")
        XCTAssertEqual(early, 0, "[10] Down ran a half-typed line")
        XCTAssertTrue(half, "[10] Return didn't run the line after Down")
        note("[10] Down at a half-typed line: \(early == 0 ? "nothing ran" : "it ran"); Return: \(half ? "ran" : "didn't run")")

        // Left, Home, Right and End edit a line: echo bd -> echo abcde.
        keys(app, "echo bd")
        learn(screen, "echo bd", noise: quiet)
        keys(app, "", [.leftArrow])
        keys(app, "c", [.home, .rightArrow, .rightArrow, .rightArrow, .rightArrow, .rightArrow])
        keys(app, "a", [.end])
        keys(app, "e")
        pause(1)
        keepWindow(app, "shell-10-4-edited-line")
        keys(app, "", [.rightArrow, .return]) // Right at the end: nothing, never the line erased
        let edited = ran("abcde")
        XCTAssertTrue(edited, "[10] Left, Home, Right and End didn't edit the line to abcde")
        note("[10] Left/Home/Right/End: \(edited ? "echo abcde ran" : "not as edited")")

        // Esc takes back the line.
        keys(app, "echo gone")
        learn(screen, "echo gone", noise: quiet)
        keys(app, "", [.escape])
        pause(0.5)
        keys(app, "echo kept")
        learn(screen, "echo kept", noise: quiet)
        keys(app, "", [.return])
        let kept = ran("kept")
        let gone = count(picture(screen), "gone")
        XCTAssertTrue(kept && gone == 0, "[10] Esc didn't take back the line")
        note("[10] Esc: \(kept && gone == 0 ? "the line taken back, the next ran" : "not taken back")")

        // ^L: the screen cleared, the prompt and the line at its top; then the line finished.
        let noise = self.noise(screen)
        keys(app, "echo ab")
        learn(screen, "echo ab", noise: noise)
        app.typeKey("l", modifierFlags: .control)
        let cleared = settled(screen, noise: noise)
        keep(cleared, "shell-10-5-ctrl-l")
        keepWindow(app, "shell-10-5-ctrl-l-window")
        let rest = litBelowTop(cleared)
        XCTAssertGreaterThan(cleared.lit(row: 0), 0.001, "[10] ^L: no prompt and line at the top")
        XCTAssertEqual(rest, 0, "[10] ^L: the screen below the line isn't blank")
        keys(app, "c", [.return])
        let abc = ran("abc")
        XCTAssertTrue(abc, "[10] ^L lost the line typed")
        note("[10] ^L: \(rest) pixels lit below the top row; the line went on to \(abc ? "abc" : "something else")")

        // CLS: the screen cleared, the prompt at its top.
        keys(app, "cls", [.return])
        pause(1)
        let cls = settled(screen, noise: noise)
        keep(cls, "shell-10-6-cls")
        keepWindow(app, "shell-10-6-cls-window")
        let below = litBelowTop(cls)
        XCTAssertGreaterThan(cls.lit(row: 0), 0.001, "[10] CLS: no prompt at the top")
        XCTAssertEqual(below, 0, "[10] CLS: the screen isn't blank below the prompt")
        note("[10] CLS: the prompt at the top, \(below) pixels lit below it")
    }
}
