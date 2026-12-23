// MachineState.swift — the UI tests wait on the machine, never on the clock (ooe-6502 issue 85). With OOE_TEST_STATE=1
// in its launch environment the app gives its state as the screen's accessibility title (Emulator.swift's
// testState(): the video card's frames, the machine's cycles, the USB card's keys and mouse taken, the SD card and the
// disk, COM1's transmitter, the splash, and whether the screen has the keys and the pointer), read only, when asked. A
// test waits for a condition on it, as the web page's e2e tests wait on their hook (apps/web/ui/e2e/ui.ts).
//
// Each wait has a bound, generous, that only bounds a failure: a wait that reaches it fails the test, saying what it
// waited for. The polls' interval is the poll's, not a wait: nothing is assumed to be ready after it. A span of the
// machine's own time (its frames or its cycles) is used only where a test checks that something does NOT happen and no
// event says it would have by then; each such use says why.

import XCTest

/// The launch environment's entry that turns the app's state on.
let testStateOn = ["OOE_TEST_STATE": "1"]

/// The app's state, read from the screen's accessibility title: `name=value` pairs.
struct MachineState: CustomStringConvertible {
    let fields: [String: String]
    let description: String

    init(_ title: String) {
        description = title
        var f: [String: String] = [:]
        for pair in title.split(separator: " ") {
            let kv = pair.split(separator: "=", maxSplits: 1)
            if kv.count == 2 { f[String(kv[0])] = String(kv[1]) }
        }
        fields = f
    }

    subscript(_ name: String) -> String? { fields[name] }
    func int(_ name: String) -> UInt64? { fields[name].flatMap { UInt64($0) } }
    func flag(_ name: String) -> Bool { fields[name] == "1" }
    /// The app has the state on (OOE_TEST_STATE=1) and the machine open.
    var isOn: Bool { fields["frames"] != nil }
}

@MainActor
extension XCTestCase {
    /// The app's state as it is now.
    func machineState(_ app: XCUIApplication) -> MachineState {
        let screen = app.images["screen"]
        return MachineState(screen.exists ? screen.title : "")
    }

    /// Until `condition` holds; past `bound` seconds a failure, saying `what`. @return whether it held
    @discardableResult
    func until(_ what: @autoclosure () -> String, bound: Double = 60, file: StaticString = #filePath, line: UInt = #line,
               _ condition: () -> Bool) -> Bool {
        let end = Date().addingTimeInterval(bound)
        repeat {
            if condition() { return true }
            RunLoop.current.run(until: Date().addingTimeInterval(0.1)) // the poll's interval
        } while Date() < end
        if condition() { return true }
        XCTFail("waited \(Int(bound)) s for \(what())", file: file, line: line)
        return false
    }

    /// Until every key change the app gave the USB card has been reported to the machine and its character taken: the
    /// card's queue empty and KEY's strobe clear. With `events`, the raw event FIFO empty too (EVCOUNT 0), for software
    /// that takes its events, as OODOS 2.x does; the ROM's monitor reads KEY alone.
    @discardableResult
    func keysTaken(_ app: XCUIApplication, events: Bool = true, file: StaticString = #filePath, line: UInt = #line) -> Bool {
        var s = machineState(app)
        return until("every key reported and taken: \(s)", file: file, line: line) {
            s = machineState(app)
            return s.isOn && s["keys"] == "0" && s["key"] == "0" && (!events || s["events"] == "0")
        }
    }

    /// Until the program has read the mouse where the app last put it (MX and MY latched there), in absolute mode;
    /// at once if the app has put it nowhere, or the card is in relative mode.
    @discardableResult
    func mouseTaken(_ app: XCUIApplication, file: StaticString = #filePath, line: UInt = #line) -> Bool {
        var s = machineState(app)
        return until("the mouse read where it was put: \(s)", file: file, line: line) {
            s = machineState(app)
            return s.isOn && (s["mouse"] == "-" || !s.flag("abs") || s["mouse"] == s["read"])
        }
    }

    /// Until `n` more of the video card's frames are finished (the machine's time, 60 a second).
    @discardableResult
    func framesPass(_ app: XCUIApplication, _ n: UInt64, file: StaticString = #filePath, line: UInt = #line) -> Bool {
        guard let from = machineState(app).int("frames") else {
            XCTFail("no machine state (OOE_TEST_STATE)", file: file, line: line)
            return false
        }
        return until("\(n) frames", file: file, line: line) { (machineState(app).int("frames") ?? 0) >= from + n }
    }

    /// Until the machine has run `seconds` of its own time: the video card's frames, 60 a second of it (the cards keep
    /// the machine's time at any speed the app runs the CPU at).
    @discardableResult
    func machineTime(_ app: XCUIApplication, _ seconds: Double, file: StaticString = #filePath, line: UInt = #line) -> Bool {
        framesPass(app, UInt64((seconds * 60).rounded(.up)), file: file, line: line)
    }

    /// Until the frame loop has run the machine `n` more times (a halt's stop cycle latched by the turn after it).
    @discardableResult
    func turnsPass(_ app: XCUIApplication, _ n: UInt64, file: StaticString = #filePath, line: UInt = #line) -> Bool {
        guard let from = machineState(app).int("turns") else {
            XCTFail("no machine state (OOE_TEST_STATE)", file: file, line: line)
            return false
        }
        return until("\(n) turns of the frame loop", file: file, line: line) { (machineState(app).int("turns") ?? 0) >= from + n }
    }
}
