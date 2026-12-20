// DebugView.swift — the Debug window (Machine ▸ Debug Lines or Window ▸ Debug, ⇧⌘L; ooe-6502 issue 63, the owner's
// option A): OODOS's debug lines, which the emulator takes out of COM1's bytes (OOEKit's DebugSplitter), so COM1's
// window shows the shell without them.
//
// Each line is its frame (the machine's own time, its 60ths of a second since power-on: never the clock's), its
// process ("-" for OODOS's own) and program (from OODOS 2.14's marker, oodos issue 182) and its level's letter, then its text, the marker and the escape codes taken out,
// coloured by its level: errors red, warnings yellow, info as it is, debug cyan, trace dim. Above the lines: the
// levels shown (E W I D T, each a toggle), the program (all, or one process), Find (the lines holding the text, case
// not minded), Pause (the lines keep coming, but the view stops following them, so one can be read), Clear (the log)
// and Save… (the lines shown, as text). Every level shows at first: OODOS sends only those its DEBUG lets through.
// Below: the levels shown, the machine's DEBUG setting (as its marker last said it, oodos issue 182), the lines kept
// and the lines OODOS said it dropped.
//
// The log is kept while the window is closed (the Emulator's DebugLog, the newest 20,000 lines). The text view is
// read-only and selectable, so lines can be copied; it takes the new lines as they come and is rebuilt only when
// the choice of lines changes.

import AppKit
import OOEKit
import SwiftUI
import UniformTypeIdentifiers

struct DebugWindow: View {
    @ObservedObject var emulator: Emulator
    @State private var filter = DebugFilter()
    @State private var paused = false

    var body: some View {
        VStack(spacing: 0) {
            controls
            Divider()
            DebugLinesView(emulator: emulator, filter: filter, paused: paused)
            Divider()
            Text(footer)
                .font(.system(size: 11.5))
                .foregroundStyle(.secondary)
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(.horizontal, 12)
                .padding(.vertical, 6)
                .accessibilityIdentifier("debug-footer")
        }
        .frame(minWidth: 520, idealWidth: 760, minHeight: 240, idealHeight: 420)
        .navigationTitle("Debug")
        .navigationSubtitle(emulator.choice?.title ?? "")
    }

    private var controls: some View {
        HStack(spacing: 8) {
            HStack(spacing: 0) {
                ForEach(DebugLevel.allCases, id: \.self) { level in
                    let on = filter.levels.contains(level)
                    Button {
                        if on { filter.levels.remove(level) } else { filter.levels.insert(level) }
                    } label: {
                        Text(String(level.letter))
                            .font(.system(size: 12, weight: .semibold))
                            .frame(width: 26, height: 22)
                            .foregroundStyle(on ? Color.white : Color.primary)
                            .background(on ? DebugColours.button(level) : Color.clear)
                    }
                    .buttonStyle(.plain)
                    .help("\(level.name.capitalized) lines: \(on ? "shown" : "hidden")")
                    .accessibilityIdentifier("debug-level-\(level.letter)")
                    .accessibilityValue(on ? "on" : "off")
                }
            }
            .overlay(RoundedRectangle(cornerRadius: 6).stroke(Color.secondary.opacity(0.6)))
            .clipShape(RoundedRectangle(cornerRadius: 6))
            Picker("Program", selection: $filter.pid) {
                Text("All").tag(Int?.none)
                ForEach(processes, id: \.self) { pid in
                    Text(programTitle(pid)).tag(Int?.some(pid))
                }
            }
            .fixedSize()
            .accessibilityIdentifier("debug-program")
            TextField("Find", text: $filter.find)
                .textFieldStyle(.roundedBorder)
                .frame(minWidth: 100)
                .accessibilityIdentifier("debug-find")
            Button(paused ? "Resume" : "Pause") { paused.toggle() }
                .help(paused ? "Follow the new lines again" : "Stop following the new lines (they keep coming)")
                .accessibilityIdentifier("debug-pause")
            Button("Clear") {
                emulator.debugLog.clear()
                emulator.debugChanged()
            }
            .help("Forget the lines kept")
            .accessibilityIdentifier("debug-clear")
            Button("Save…") { save() }
                .help("Save the lines shown as text")
                .accessibilityIdentifier("debug-save")
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 8)
    }

    /// The processes that wrote a line, and the one picked (still in the menu after a Clear).
    private var processes: [Int] {
        _ = emulator.debugCount
        var p = emulator.debugLog.processes
        if let pid = filter.pid, !p.contains(pid) { p.append(pid) }
        return p
    }

    /// A process in the Program menu: its program's name and number ("EDIT (5)"), or as before without a name.
    private func programTitle(_ pid: Int) -> String {
        if let name = emulator.debugLog.names[pid], !name.isEmpty { return "\(name) (\(pid))" }
        return pid == DebugLine.oodos ? "OODOS (1)" : "Process \(pid)"
    }

    private var footer: String {
        _ = emulator.debugCount
        let log = emulator.debugLog
        let shown = log.lines.lazy.filter(filter.matches).count
        let lines = shown == log.lines.count ? "\(DebugText.grouped(UInt64(shown))) lines"
            : "\(DebugText.grouped(UInt64(shown))) of \(DebugText.grouped(UInt64(log.lines.count))) lines"
        let setting = log.setting.map { " · \($0.command) on the machine" } ?? ""
        return "Shown: \(filter.shown)\(setting) · \(lines), \(DebugText.grouped(UInt64(log.dropped))) dropped"
            + (paused ? " · paused" : "")
    }

    private func save() {
        let text = DebugText.file(emulator.debugLog.lines.filter(filter.matches))
        let panel = NSSavePanel()
        panel.allowedContentTypes = [.plainText]
        panel.nameFieldStringValue = "debug.txt"
        guard panel.runModal() == .OK, let url = panel.url else { return }
        do {
            try Data(text.utf8).write(to: url)
        } catch {
            emulator.failure = "Couldn't save the debug lines: \(error.localizedDescription)"
        }
    }
}

/// The levels' colours: the lines' on a dark background, and the level buttons' while on.
enum DebugColours {
    static func text(_ level: DebugLevel) -> NSColor {
        switch level {
        case .error: return NSColor(red: 0.99, green: 0.65, blue: 0.65, alpha: 1)
        case .warning: return NSColor(red: 0.99, green: 0.83, blue: 0.30, alpha: 1)
        case .info: return NSColor(white: 0.89, alpha: 1)
        case .debug: return NSColor(red: 0.40, green: 0.91, blue: 0.98, alpha: 1)
        case .trace: return NSColor(white: 0.50, alpha: 1)
        }
    }

    static func letter(_ level: DebugLevel) -> NSColor {
        level == .info ? NSColor(red: 0.58, green: 0.77, blue: 0.99, alpha: 1) : text(level)
    }

    static func button(_ level: DebugLevel) -> Color {
        switch level {
        case .error: return Color(red: 0.73, green: 0.11, blue: 0.11)
        case .warning: return Color(red: 0.71, green: 0.33, blue: 0.04)
        case .info: return Color(red: 0.11, green: 0.31, blue: 0.85)
        case .debug: return Color(red: 0.05, green: 0.45, blue: 0.56)
        case .trace: return Color(red: 0.32, green: 0.32, blue: 0.36)
        }
    }

    static var prefix: NSColor { NSColor(white: 0.63, alpha: 1) }
}

struct DebugLinesView: NSViewRepresentable {
    @ObservedObject var emulator: Emulator
    let filter: DebugFilter
    let paused: Bool

    func makeNSView(context: Context) -> NSScrollView {
        let scroll = DebugTextView.scrollableTextView()
        scroll.hasVerticalScroller = true
        scroll.backgroundColor = DebugTextView.background
        if let text = scroll.documentView as? DebugTextView {
            text.emulator = emulator
            text.show(filter: filter, paused: paused)
        }
        return scroll
    }

    func updateNSView(_ nsView: NSScrollView, context: Context) {
        (nsView.documentView as? DebugTextView)?.show(filter: filter, paused: paused)
    }
}

final class DebugTextView: NSTextView {
    weak var emulator: Emulator?
    static let background = NSColor(red: 0.094, green: 0.094, blue: 0.106, alpha: 1)
    private static let font = NSFont.monospacedSystemFont(ofSize: 12, weight: .regular)

    private var filter = DebugFilter()
    private var paused = false
    /// What the storage shows: the log's lines up to this one (counted from the first ever kept, so a line that went
    /// off the top of the log doesn't move it), and the log's `removed` when it was built.
    private var shownTo = 0, builtRemoved = -1
    /// The storage's lines, each's length, oldest first, to drop them from the top as the log does.
    private var shownLengths: [(index: Int, length: Int)] = []

    override class func scrollableTextView() -> NSScrollView {
        let scroll = NSScrollView()
        let text = DebugTextView(frame: .zero)
        text.minSize = .zero
        text.maxSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: CGFloat.greatestFiniteMagnitude)
        text.isVerticallyResizable = true
        text.isHorizontallyResizable = false
        text.autoresizingMask = [.width]
        text.textContainer?.widthTracksTextView = true
        text.isEditable = false
        text.isSelectable = true
        text.isRichText = true
        text.drawsBackground = true
        text.backgroundColor = background
        text.textContainerInset = NSSize(width: 8, height: 8)
        text.setAccessibilityIdentifier("debug-lines")
        text.setAccessibilityLabel("The debug lines")
        scroll.documentView = text
        return scroll
    }

    /// The lines `filter` picks, the new ones added, the view at the bottom unless paused or scrolled up.
    func show(filter: DebugFilter, paused: Bool) {
        guard let log = emulator?.debugLog, let storage = textStorage else { return }
        let follow = !paused && isAtBottom
        let rebuild = filter != self.filter || log.removed < builtRemoved || shownTo < log.removed
            || shownTo > log.removed + log.lines.count
        self.filter = filter
        self.paused = paused
        storage.beginEditing()
        if rebuild {
            storage.setAttributedString(NSAttributedString())
            shownLengths = []
            shownTo = log.removed
        } else if let first = shownLengths.first, first.index < log.removed { // gone off the top of the log
            var cut = 0
            while let f = shownLengths.first, f.index < log.removed {
                cut += f.length
                shownLengths.removeFirst()
            }
            storage.deleteCharacters(in: NSRange(location: 0, length: cut))
        }
        builtRemoved = log.removed
        let end = log.removed + log.lines.count
        if shownTo < end {
            let add = NSMutableAttributedString()
            for i in shownTo..<end {
                let line = log.lines[i - log.removed]
                guard filter.matches(line) else { continue }
                let row = Self.row(line)
                shownLengths.append((i, row.length))
                add.append(row)
            }
            storage.append(add)
            shownTo = end
        }
        storage.endEditing()
        if follow || rebuild && !paused { scrollToEndOfDocument(nil) }
    }

    private static func row(_ l: DebugLine) -> NSAttributedString {
        let s = NSMutableAttributedString(string: DebugText.prefix(l), attributes: [.font: font, .foregroundColor: DebugColours.prefix])
        s.append(NSAttributedString(string: "\(l.level.letter)  ",
                                    attributes: [.font: font, .foregroundColor: DebugColours.letter(l.level)]))
        s.append(NSAttributedString(string: l.text + "\n", attributes: [.font: font, .foregroundColor: DebugColours.text(l.level)]))
        return s
    }

    private var isAtBottom: Bool {
        guard let clip = enclosingScrollView?.contentView else { return true }
        return clip.bounds.maxY >= bounds.maxY - 4
    }
}
