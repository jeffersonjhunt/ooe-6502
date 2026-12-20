// DebugChannel.swift — OOEKit: OODOS's debug lines, taken out of COM1's bytes for the Debug window (ooe-6502 issue 63).
//
// From OODOS 2.14 a program's debug lines (group $06, DBG_WRITE; oodos's programmer's guide, "Debugging a program")
// come on COM1 between its own lines, each marked, so a program reading COM1 can take them out:
//
// - On a line of its own: the marker `ESC _ d ; L ; pid ; name ESC \` (an APC string, which a terminal drops: L the
//   level's letter, pid the writer's process ID in decimal, name the program's, at most 8 characters, never a `;`;
//   169's first form, without `; name`, is read too), then what a terminal shows: the letter and a space, the level's
//   colour, the text, `ESC [ 0 m` (none for I), and CR LF.
// - While a full-screen program has COM1's terminal: the whole line inside the APC string, `ESC _ d ; L ; pid ; name ;
//   text ESC \` (the text all after the fourth `;`), so the program's screen is untouched.
// - The machine's DEBUG setting (oodos issue 182), at the start and each time it is set: `ESC _ s ; dest ; L ESC \`,
//   dest OFF, COM1, COM2 or FILE and L the level's letter; nothing visible after it. The splitter keeps the last
//   (`setting`) for the Debug window's footer.
//
// DebugSplitter takes COM1's bytes as they come (a line may be cut between two calls anywhere) and gives back what
// COM1's terminal is to show, the debug lines taken out whole, and the lines themselves: level, process and text,
// the escape codes and control characters taken out (a tab kept), stamped with the machine's frame (its own time,
// never the clock's). Every other byte goes to the terminal as it came, another APC string too. A marker that isn't
// a debug line's (an unknown letter, a process that isn't a number) goes to the terminal as it came.
//
// DebugLog keeps the lines (at most `cap`, the oldest going first), and the count of lines OODOS dropped, from its
// own warning line (process 1): `W -- N debug lines dropped`. DebugFilter is the window's choice of levels, process
// and text to find; DebugText writes a line as the window and its Save… do.

import Foundation

/// A debug line's level, 1-5, the most important first: OODOS's DBG_ERROR to DBG_TRACE.
public enum DebugLevel: Int, CaseIterable, Comparable, Sendable {
    case error = 1, warning, info, debug, trace

    public static func < (a: DebugLevel, b: DebugLevel) -> Bool { a.rawValue < b.rawValue }

    /// Its letter on COM1: E W I D T.
    public var letter: Character { Array("EWIDT")[rawValue - 1] }

    public var name: String { ["error", "warning", "info", "debug", "trace"][rawValue - 1] }

    public init?(letter: UInt8) {
        guard let i = Array("EWIDT".utf8).firstIndex(of: letter) else { return nil }
        self.init(rawValue: i + 1)
    }
}

public struct DebugLine: Equatable, Sendable {
    /// The machine's frame when the line had come whole (its 60ths of a second since power-on).
    public var frame: UInt64
    public var level: DebugLevel
    /// The writer's process ID; 1 is OODOS's own.
    public var pid: Int
    public var text: String
    /// The writer's program, as its marker names it (OODOS 2.14, oodos issue 182: "EDIT", OODOS's own "OODOS"); "" if
    /// the marker has none.
    public var name: String

    public init(frame: UInt64, level: DebugLevel, pid: Int, text: String, name: String = "") {
        self.frame = frame
        self.level = level
        self.pid = pid
        self.text = text
        self.name = name
    }

    /// OODOS's process ID: its own lines (the dropped lines' warning).
    public static let oodos = 1

    /// For OODOS's warning, `-- N debug lines dropped`: N.
    public var droppedCount: Int? {
        guard pid == Self.oodos, level == .warning, text.hasPrefix("-- ") else { return nil }
        let words = text.dropFirst(3).split(separator: " ")
        guard words.count >= 3, words[1] == "debug", words[2].hasPrefix("line") else { return nil }
        return Int(words[0])
    }
}

/// The machine's DEBUG setting, from its marker: where the lines go (OFF, COM1, COM2, FILE) and the level let through.
public struct DebugSetting: Equatable, Sendable {
    public var destination: String
    public var level: DebugLevel

    public init(destination: String, level: DebugLevel) {
        self.destination = destination
        self.level = level
    }

    /// As DEBUG would be typed for it: "DEBUG COM1 INFO", or "DEBUG OFF".
    public var command: String {
        destination == "OFF" ? "DEBUG OFF" : "DEBUG \(destination) \(level.name.uppercased())"
    }
}

public final class DebugSplitter {
    private enum State {
        case ground
        /// After ESC.
        case esc
        /// In an APC string (ESC _): `apc` holds it so far.
        case apc
        /// In an APC string, after an ESC.
        case apcEsc
        /// In an APC string that isn't a debug line's: to the terminal as it comes, to its ESC \.
        case pass
        case passEsc
        /// After a marker: the visible line, to its LF.
        case line
    }

    private var state = State.ground
    private var apc: [UInt8] = []
    private var line: [UInt8] = []
    private var marker: (level: DebugLevel, pid: Int, name: String)?
    /// The last DEBUG setting the machine said (nil until it says one).
    public private(set) var setting: DebugSetting?

    /// The longest marker or line held back: past it, what is held goes on as it came.
    static let maxHeld = 4_096

    public init() {}

    /// The start again, nothing held (the power cycled).
    public func reset() {
        state = .ground
        apc = []
        line = []
        marker = nil
        setting = nil
    }

    /// COM1's bytes: what its terminal shows, and the debug lines that came whole in them, at `frame`.
    public func split(_ bytes: [UInt8], frame: UInt64) -> (terminal: [UInt8], lines: [DebugLine]) {
        var out: [UInt8] = []
        var lines: [DebugLine] = []
        out.reserveCapacity(bytes.count)
        for b in bytes { put(b, &out, &lines, frame) }
        return (out, lines)
    }

    private func put(_ b: UInt8, _ out: inout [UInt8], _ lines: inout [DebugLine], _ frame: UInt64) {
        switch state {
        case .ground:
            if b == 0x1B { state = .esc } else { out.append(b) }
        case .esc:
            if b == 0x5F { // _
                state = .apc
                apc = []
            } else {
                out.append(0x1B)
                state = .ground
                put(b, &out, &lines, frame)
            }
        case .apc:
            if b == 0x1B {
                state = .apcEsc
                return
            }
            apc.append(b)
            if apc.count == 2 && apc != [0x64, 0x3B] && apc != [0x73, 0x3B] { // not "d;" or "s;": another APC string, as it came
                out += [0x1B, 0x5F] + apc
                apc = []
                state = .pass
            } else if apc.count > Self.maxHeld {
                out += [0x1B, 0x5F] + apc
                apc = []
                state = .pass
            }
        case .apcEsc:
            if b == 0x5C { // ESC \: the string's end
                state = .ground
                ended(&out, &lines, frame)
            } else { // an ESC inside it, kept (no marker has one: it goes on as it came, at the end)
                state = .apc
                apc += [0x1B, b]
                if apc.count > Self.maxHeld {
                    out += [0x1B, 0x5F] + apc
                    apc = []
                    state = .pass
                }
            }
        case .pass:
            out.append(b)
            if b == 0x1B { state = .passEsc }
        case .passEsc:
            out.append(b)
            state = b == 0x1B ? .passEsc : b == 0x5C ? .ground : .pass
        case .line:
            line.append(b)
            if b == 0x0A || line.count > Self.maxHeld {
                if let m = marker {
                    lines.append(DebugLine(frame: frame, level: m.level, pid: m.pid,
                                           text: Self.shown(line, letter: m.level.letter), name: m.name))
                }
                marker = nil
                line = []
                state = .ground
            }
        }
    }

    /// An APC string's end: a debug line's marker (or the whole line, full-screen's form), or another's string.
    private func ended(_ out: inout [UInt8], _ lines: inout [DebugLine], _ frame: UInt64) {
        let terminator: [UInt8] = [0x1B, 0x5C]
        let s = apc
        apc = []
        // d ; L ; pid [; name [; text]], or s ; dest ; L
        let fields = s.split(separator: 0x3B, maxSplits: 4, omittingEmptySubsequences: false)
        if fields.count >= 3, fields[0].elementsEqual([0x73]), fields[2].count == 1, let level = DebugLevel(letter: fields[2].first!),
           !fields[1].isEmpty, fields[1].allSatisfy({ (0x41...0x5A).contains($0) || (0x30...0x39).contains($0) }) {
            setting = DebugSetting(destination: String(decoding: fields[1], as: Unicode.ASCII.self), level: level)
            return
        }
        if fields.count >= 3, fields[0].elementsEqual([0x64]), fields[1].count == 1,
           let level = DebugLevel(letter: fields[1].first!), !fields[2].isEmpty, fields[2].allSatisfy({ (0x30...0x39).contains($0) }),
           let pid = Int(String(decoding: fields[2], as: Unicode.ASCII.self)) {
            let name = fields.count >= 4 ? String(decoding: fields[3], as: UTF8.self) : ""
            if fields.count == 5 {
                lines.append(DebugLine(frame: frame, level: level, pid: pid, text: Self.clean(Array(fields[4])), name: name))
            } else {
                marker = (level, pid, name)
                line = []
                state = .line
            }
            return
        }
        out += [0x1B, 0x5F] + s + terminator
    }

    /// The visible line's text: escape codes and controls out, and its "L " (the letter and a space) off the front.
    static func shown(_ bytes: [UInt8], letter: Character) -> String {
        let text = clean(bytes)
        let prefix = String(letter) + " "
        return text.hasPrefix(prefix) ? String(text.dropFirst(2)) : text
    }

    /// Bytes as text: an escape code (ESC and the character after it, or all of an ESC [ sequence to its final
    /// character) and control characters taken out, but a tab; UTF-8, anything that isn't read as U+FFFD.
    static func clean(_ bytes: [UInt8]) -> String {
        var kept: [UInt8] = []
        var i = 0
        while i < bytes.count {
            let b = bytes[i]
            if b == 0x1B {
                i += 1
                if i < bytes.count && bytes[i] == 0x5B { // ESC [ ... final
                    i += 1
                    while i < bytes.count && !(0x40...0x7E).contains(bytes[i]) { i += 1 }
                }
                i += 1
                continue
            }
            if (b < 0x20 && b != 0x09) || b == 0x7F {
                i += 1
                continue
            }
            kept.append(b)
            i += 1
        }
        return String(decoding: kept, as: UTF8.self)
    }
}

/// The lines kept, and what OODOS said it dropped.
public final class DebugLog {
    public let cap: Int
    public private(set) var lines: [DebugLine] = []
    /// Lines that went off the top of the log (past `cap`), ever.
    public private(set) var removed = 0
    /// The lines OODOS said it dropped (its own warnings' counts) since the log was cleared.
    public private(set) var dropped = 0
    /// The processes that wrote a line, in the order each first did.
    public private(set) var processes: [Int] = []
    /// Each process's program, as its latest line named it.
    public private(set) var names: [Int: String] = [:]
    /// The machine's DEBUG setting, as it last said it (kept through Clear: it is the machine's).
    public var setting: DebugSetting?

    public init(cap: Int = 20_000) {
        self.cap = cap
    }

    public func append(_ new: [DebugLine]) {
        guard !new.isEmpty else { return }
        for l in new {
            if let n = l.droppedCount { dropped += n }
            if !processes.contains(l.pid) { processes.append(l.pid) }
            if !l.name.isEmpty { names[l.pid] = l.name }
        }
        lines += new
        if lines.count > cap {
            let over = lines.count - cap
            lines.removeFirst(over)
            removed += over
        }
    }

    public func clear() {
        lines = []
        removed = 0
        dropped = 0
        processes = []
        names = [:]
    }
}

/// What the window shows: the levels on, a process (nil: all), and text to find (case not minded; empty: all).
public struct DebugFilter: Equatable, Sendable {
    public var levels: Set<DebugLevel>
    public var pid: Int?
    public var find: String

    public init(levels: Set<DebugLevel> = Set(DebugLevel.allCases), pid: Int? = nil, find: String = "") {
        self.levels = levels
        self.pid = pid
        self.find = find
    }

    public func matches(_ line: DebugLine) -> Bool {
        levels.contains(line.level) && (pid == nil || line.pid == pid)
            && (find.isEmpty || line.text.range(of: find, options: .caseInsensitive) != nil)
    }

    /// The levels shown, as the footer says them: "every level", "info and above", "none", or the letters.
    public var shown: String {
        if levels.isEmpty { return "none" }
        let top = levels.max()!
        if levels.count == top.rawValue { return top == .trace ? "every level" : top == .error ? "errors only" : "\(top.name) and above" }
        return DebugLevel.allCases.filter(levels.contains).map { String($0.letter) }.joined(separator: " ")
    }
}

public enum DebugText {
    /// A number with its thousands marked by commas, whatever the Mac's locale: "4,812".
    public static func grouped(_ n: UInt64) -> String {
        let digits = Array(String(n))
        var out = ""
        for (i, d) in digits.enumerated() {
            if i > 0 && (digits.count - i) % 3 == 0 { out.append(",") }
            out.append(d)
        }
        return out
    }

    /// The process as the window shows it: its ID, or "-" for OODOS's own.
    public static func process(_ pid: Int) -> String { pid == DebugLine.oodos ? "-" : String(pid) }

    /// The process and its program as the window shows them: "5 EDIT", or "5" for a line whose marker named none.
    public static func program(_ l: DebugLine) -> String { l.name.isEmpty ? process(l.pid) : "\(process(l.pid)) \(l.name)" }

    /// A line as the window shows it and Save… writes it: "frame 4,812  5 EDIT       I  text" (the program's column
    /// 12 wide), or, a line with no program named, "frame 4,812  5   I  text".
    public static func row(_ l: DebugLine) -> String { "\(prefix(l))\(l.level.letter)  \(l.text)" }

    /// A row's start, to its letter: the frame and the program's column.
    public static func prefix(_ l: DebugLine) -> String {
        let p = program(l)
        return "frame \(grouped(l.frame))  \(p)\(String(repeating: " ", count: max(1, (l.name.isEmpty ? 4 : 13) - p.count)))"
    }

    /// The lines as a file: one a line, LF-ended.
    public static func file(_ lines: [DebugLine]) -> String { lines.map { row($0) + "\n" }.joined() }

    /// The machine's frame at `cycles` on a machine of `hz`: its 60ths of a second since power-on.
    public static func frame(cycles: UInt64, hz: UInt32) -> UInt64 {
        hz == 0 ? 0 : cycles * 60 / UInt64(hz)
    }
}
