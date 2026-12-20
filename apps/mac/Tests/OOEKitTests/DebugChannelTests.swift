// DebugChannelTests.swift — OODOS's debug lines taken out of COM1's bytes (OOEKit's DebugSplitter), the log, the
// Debug window's filter and its rows (the page's src/debug/channel.test.ts, the same cases).

import Testing

@testable import OOEKit

private let esc = "\u{1B}", st = "\u{1B}\\"

/// A debug line on COM1 as OODOS sends it (oodos's test_oo2_debug's line()): marker, letter, colour, text, reset, CR LF.
private func marked(_ l: String, _ pid: Int, _ t: String) -> String {
    let colour = ["E": "[31m", "W": "[33m", "D": "[36m", "T": "[2m"][l]
    return "\(esc)_d;\(l);\(pid)\(st)\(l) " + (colour.map { esc + $0 } ?? "") + t + (colour == nil ? "" : esc + "[0m") + "\r\n"
}

private func bytes(_ s: String) -> [UInt8] { Array(s.utf8) }
private func text(_ b: [UInt8]) -> String { String(decoding: b, as: UTF8.self) }
private func at(_ frame: UInt64, _ level: DebugLevel, _ pid: Int, _ t: String) -> DebugLine {
    DebugLine(frame: frame, level: level, pid: pid, text: t)
}

@Test func aMarkedLineComesOutOfCom1WholeAndTheShellsLinesStay() {
    let got = DebugSplitter().split(bytes("A:\\> DIR\r\n" + marked("E", 5, "write failed") + "NOTICE.TXT\r\n"), frame: 7)
    #expect(text(got.terminal) == "A:\\> DIR\r\nNOTICE.TXT\r\n")
    #expect(got.lines == [at(7, .error, 5, "write failed")])
}

@Test func eachLevelsLetterColourAndResetAreTakenOff() {
    let all = ["E", "W", "I", "D", "T"].enumerated().map { marked($1, 9, "lvl \($0 + 1)") }.joined()
    let got = DebugSplitter().split(bytes(all), frame: 0)
    #expect(got.terminal.isEmpty)
    #expect(got.lines.map { "\($0.level.rawValue) \($0.text)" } == (1...5).map { "\($0) lvl \($0)" })
}

@Test func aLineCutBetweenTwoReadsAnywhereComesOutTheSame() {
    let all = bytes("one\r\n" + marked("W", 12, "line 118 longer than 255, cut") + "two\r\n")
    for cut in 0...all.count {
        let s = DebugSplitter()
        let a = s.split(Array(all[..<cut]), frame: 1), b = s.split(Array(all[cut...]), frame: 2)
        #expect(text(a.terminal + b.terminal) == "one\r\ntwo\r\n")
        #expect((a.lines + b.lines).map { "\($0.level.letter) \($0.pid) \($0.text)" } == ["W 12 line 118 longer than 255, cut"])
    }
}

@Test func aFullScreenProgramsLineIsInsideTheApcStringAndNothingReachesItsScreen() {
    // oodos issue 182's form: the program's name, then the text, all after the fourth ";" (a ";" in it kept).
    let got = DebugSplitter().split(bytes("\(esc)[5;1Hx\(esc)_d;W;7;GAME;tab\there; and more\(st)\(esc)[0m"), frame: 3)
    #expect(text(got.terminal) == "\(esc)[5;1Hx\(esc)[0m")
    #expect(got.lines == [DebugLine(frame: 3, level: .warning, pid: 7, text: "tab\there; and more", name: "GAME")])
}

// Guards the Debug window's program column and footer (oodos issue 182): the line's marker names its program, and the
// setting's marker is taken out of COM1 and kept, the last one the setting now.
@Test func theMarkerNamesTheProgramAndTheSettingMarkerIsKept() {
    let s = DebugSplitter()
    let got = s.split(bytes("A:\\> \(esc)_s;COM1;T\(st)\(esc)_d;W;12;EDIT\(st)W \(esc)[33mlow on memory\(esc)[0m\r\nok\r\n"), frame: 4)
    #expect(text(got.terminal) == "A:\\> ok\r\n")
    #expect(got.lines == [DebugLine(frame: 4, level: .warning, pid: 12, text: "low on memory", name: "EDIT")])
    #expect(s.setting == DebugSetting(destination: "COM1", level: .trace))
    #expect(s.setting?.command == "DEBUG COM1 TRACE")
    _ = s.split(bytes("\(esc)_s;OFF;I\(st)"), frame: 5)
    #expect(s.setting?.command == "DEBUG OFF")
    let log = DebugLog()
    log.append(got.lines)
    #expect(log.names == [12: "EDIT"])
    #expect(DebugText.row(got.lines[0]) == "frame 4  12 EDIT      W  low on memory")
    // Not a setting's: as it came.
    #expect(text(s.split(bytes("\(esc)_s;com1;T\(st)"), frame: 6).terminal) == "\(esc)_s;com1;T\(st)")
}

@Test func aProgramsOwnColourInItsTextIsTakenOut() {
    let got = DebugSplitter().split(bytes("\(esc)_d;I;4\(st)I \(esc)[35mpink\(esc)[0m plain\r\n"), frame: 0)
    #expect(got.lines.first?.text == "pink plain")
}

@Test func otherApcStringsEscapeCodesAndANonDebugMarkerReachCom1AsTheyCame() {
    let keep = "\(esc)_hello\(st)\(esc)[31mred\(esc)[0m\(esc)_d;X;5\(st)\(esc)_d;I;x\(st)\(esc)7\(esc)8\\"
    let got = DebugSplitter().split(bytes(keep), frame: 0)
    #expect(text(got.terminal) == keep)
    #expect(got.lines.isEmpty)
}

@Test func utf8InALineIsReadAsSuch() {
    #expect(DebugSplitter().split(bytes(marked("I", 5, "menu File ▸ Save")), frame: 0).lines.first?.text == "menu File ▸ Save")
}

@Test func theLogCountsWhatOodosSaidItDropped() {
    let log = DebugLog()
    log.append([at(1, .warning, 1, "-- 3 debug lines dropped"), at(2, .warning, 5, "-- 4 debug lines dropped"),
                at(3, .warning, 1, "-- 1 debug line dropped")])
    #expect(log.dropped == 4) // process 5's is a program's line, not OODOS's
    #expect(at(0, .info, 1, "-- 3 debug lines dropped").droppedCount == nil) // not a warning
}

@Test func theLogKeepsItsCapOldestFirstAndKnowsTheProcesses() {
    let log = DebugLog(cap: 3)
    log.append([at(1, .info, 5, "a"), at(2, .info, 7, "b"), at(3, .info, 5, "c"), at(4, .info, 1, "d")])
    #expect(log.lines.map(\.text) == ["b", "c", "d"])
    #expect(log.removed == 1)
    #expect(log.processes == [5, 7, 1])
    log.clear()
    #expect(log.lines.isEmpty && log.removed == 0 && log.dropped == 0 && log.processes.isEmpty)
}

@Test func theFilterPicksByLevelProcessAndTextFoundCaseNotMinded() {
    let lines = [at(1, .error, 5, "Write failed"), at(2, .info, 5, "opened NOTICE.TXT"), at(3, .debug, 7, "level 2 loaded"),
                 at(4, .trace, 7, "tick")]
    func shown(_ levels: Set<DebugLevel>, _ pid: Int?, _ find: String) -> [UInt64] {
        lines.filter(DebugFilter(levels: levels, pid: pid, find: find).matches).map(\.frame)
    }
    #expect(shown([.error, .warning, .info], nil, "") == [1, 2])
    #expect(shown(Set(DebugLevel.allCases), 7, "") == [3, 4])
    #expect(shown(Set(DebugLevel.allCases), nil, "WRITE") == [1])
    #expect(shown([.debug], 5, "").isEmpty)
}

@Test func theFooterSaysWhichLevelsShow() {
    #expect(DebugFilter().shown == "every level")
    #expect(DebugFilter(levels: [.error, .warning, .info]).shown == "info and above")
    #expect(DebugFilter(levels: [.error]).shown == "errors only")
    #expect(DebugFilter(levels: [.error, .debug]).shown == "E D")
    #expect(DebugFilter(levels: []).shown == "none")
}

@Test func aRowIsTheFrameTheProcessTheLetterAndTheText() {
    #expect(DebugText.row(at(4812, .info, 5, "opened NOTICE.TXT, 212 lines")) == "frame 4,812  5   I  opened NOTICE.TXT, 212 lines")
    #expect(DebugText.row(at(4906, .warning, 1, "-- 3 debug lines dropped")) == "frame 4,906  -   W  -- 3 debug lines dropped")
    #expect(DebugText.file([at(1, .error, 12, "x"), at(1_234_567, .trace, 123, "y")])
        == "frame 1  12  E  x\nframe 1,234,567  123 T  y\n")
}

@Test func theFrameIsTheMachines60thsOfASecondFromItsCycles() {
    #expect(DebugText.frame(cycles: 0, hz: 8_000_000) == 0)
    #expect(DebugText.frame(cycles: 8_000_000, hz: 8_000_000) == 60)
    #expect(DebugText.frame(cycles: 133_334, hz: 8_000_000) == 1)
    #expect(DebugText.frame(cycles: 5, hz: 0) == 0)
}
