// TerminalView.swift — the COM1 Terminal window (Machine ▸ COM1 Terminal, ⇧⌘T; ooe-6502 issue 64, the owner's
// option A): COM1's output (the emulator's Terminal) as monospaced text with its scrollback, what is typed, pasted or
// clicked there sent to COM1's input, and a status bar.
//
// On the OO-2 the terminal is an xterm (OOEKit's Terminal, `xterm`): its 16 colours, UTF-8 and line drawing, the
// second screen, the keys a terminal sends (OOEKit's SerialKeys.xterm: the arrows, Home, End, Help as Insert, Forward
// Delete, Page Up and Down, F1-F12, with xterm's modifiers, and Option as Alt, Escape before the key), and the
// mouse's reports when a program asks for them (?1000, ?1002, their SGR form ?1006: a click, a drag, the wheel; with
// Shift held the mouse selects text as usual). The window is the terminal's size: resizing it gives the terminal as
// many cells as fit, which OODOS learns when it asks (ESC [ 18 t; D-Flat's programs ask again on Ctrl+L). ⌘. (Machine
// ▸ Send Break while this window is in front, or its toolbar's Send Break) sends a break on COM1's line, which OODOS
// 2.14 takes as Break for COM1's program (oodos issue 174). The status bar says the line's speed, the terminal's
// character set and colours, whether a program has the mouse, that sixel images aren't drawn here (the terminal says
// so when asked: no 4 in its answer to ESC [ c, so OODOS sends a placeholder), and what has COM1: the title a program
// gave the window (OSC 0 or 2), or a full-screen program while the second screen is on. OODOS's debug lines never
// reach it: the emulator takes them out first, to the Debug window (DebugView.swift).
//
// On the OO-1 it is the serial terminal it was: plain text, 80 x 30, the keys a serial terminal sends.
//
// The text view is read-only to the Mac (selectable, so text can be copied) and takes the keys itself, and Paste
// sends the pasteboard's text (SerialKeys.paste). Letters go exactly as the Mac types them: no case is changed. The
// emulator drains the serial line on its frame loop whether or not this window is open, and tells the view when the
// terminal changed; the view appends what scrolled off the screen and redraws only the screen's lines, so a long
// scrollback costs nothing per frame. It keeps to the bottom unless it has been scrolled up. The second screen
// shows alone, as an xterm's does.

import AppKit
import OOEKit
import SwiftUI

/// The COM1 window is the key window: Machine ▸ Break (⌘.) is its Send Break.
struct Com1FocusKey: FocusedValueKey {
    typealias Value = Bool
}

extension FocusedValues {
    var com1Terminal: Bool? {
        get { self[Com1FocusKey.self] }
        set { self[Com1FocusKey.self] = newValue }
    }
}

struct TerminalWindow: View {
    @ObservedObject var emulator: Emulator

    var body: some View {
        VStack(spacing: 0) {
            TerminalView(emulator: emulator)
            Divider()
            HStack(spacing: 16) {
                ForEach(Array(status.enumerated()), id: \.offset) { Text($0.element) }
                Spacer(minLength: 0)
                Text(owner)
            }
            .font(.system(size: 11.5))
            .foregroundStyle(.secondary)
            .lineLimit(1)
            .padding(.horizontal, 12)
            .padding(.vertical, 5)
            .accessibilityElement(children: .combine)
            .accessibilityIdentifier("com1-status")
        }
        .frame(minWidth: 480, idealWidth: 700, minHeight: 240, idealHeight: 520)
        .toolbar {
            ToolbarItemGroup(placement: .primaryAction) {
                Button { emulator.sendSerialBreak() } label: { Label("Send Break", systemImage: "pause.circle") }
                    .help("Send a break on COM1's line (⌘.): OODOS's Break for COM1's program")
                    .disabled(!emulator.powered)
                Button { emulator.clearTerminal() } label: { Label("Clear", systemImage: "clear") }
                    .help("Clear the terminal and its scrollback")
            }
        }
        .navigationTitle(title)
        .focusedSceneValue(\.com1Terminal, true)
    }

    private var title: String {
        let c = emulator.com1
        var t = "COM1: \(emulator.choice?.title ?? "OO-2")"
        if c.xterm { t += " · \(c.columns) × \(c.rows)" }
        return emulator.powered ? t : t + " · off"
    }

    /// The status bar's left side: the line and the terminal.
    private var status: [String] {
        let c = emulator.com1
        guard c.xterm else { return ["ASCII", "80 × 30"] }
        return ["19,200 baud", "UTF-8", "16 colours", "Mouse: \(c.mouse ? "on" : "off")", "Sixel: no"]
    }

    /// Its right side: what has COM1, as far as the terminal can tell.
    private var owner: String {
        let c = emulator.com1
        if !c.title.isEmpty { return "\(c.title) has COM1" }
        return c.fullScreen ? "A full-screen program has COM1" : ""
    }
}

struct TerminalView: NSViewRepresentable {
    let emulator: Emulator

    func makeNSView(context: Context) -> TerminalScrollView {
        let scroll = TerminalScrollView(emulator: emulator)
        emulator.onSerial = { [weak scroll] in scroll?.text.refresh() }
        return scroll
    }

    func updateNSView(_ nsView: TerminalScrollView, context: Context) {}

    static func dismantleNSView(_ nsView: TerminalScrollView, coordinator: ()) {
        nsView.text.emulator?.onSerial = nil
    }
}

/// The terminal's scroll view: its size in cells is the terminal's.
final class TerminalScrollView: NSScrollView {
    let text = TerminalTextView(frame: .zero)

    init(emulator: Emulator) {
        super.init(frame: .zero)
        hasVerticalScroller = true
        backgroundColor = .black
        text.minSize = .zero
        text.maxSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: CGFloat.greatestFiniteMagnitude)
        text.isVerticallyResizable = true
        text.isHorizontallyResizable = false
        text.autoresizingMask = [.width]
        // No wrapping: a row is as wide as the terminal, which is as wide as fits.
        text.textContainer?.widthTracksTextView = false
        text.textContainer?.containerSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: CGFloat.greatestFiniteMagnitude)
        text.setUp()
        documentView = text
        text.emulator = emulator
        text.refresh()
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("init(coder:) is not used") }

    override func tile() {
        super.tile()
        text.fit(contentSize)
    }
}

final class TerminalTextView: NSTextView {
    weak var emulator: Emulator?

    /// What the storage holds: the lines that scrolled off (each with its newline), then the screen; or, while the
    /// second screen is on, the screen alone.
    private var shownScrolled = 0, shownDropped = 0, shownAlternate = false
    /// The length of the scrolled-off part (in UTF-16 units).
    private var committedLength = 0
    /// Each scrolled-off line's length with its newline, oldest first, to drop them from the top.
    private var committedLines: [Int] = []
    /// The mouse button held while a program has the mouse (its press was reported), and the cell last reported.
    private var reporting: (button: Int, column: Int, row: Int)?

    private static let font = NSFont(name: "Menlo", size: 13) ?? NSFont.monospacedSystemFont(ofSize: 13, weight: .regular)
    private static let normalForeground = NSColor(white: 0.85, alpha: 1)
    private static let attributes: [NSAttributedString.Key: Any] = [.font: font, .foregroundColor: normalForeground]
    private static let colours: [NSColor] = Terminal.palette.map {
        NSColor(srgbRed: CGFloat($0.r) / 255, green: CGFloat($0.g) / 255, blue: CGFloat($0.b) / 255, alpha: 1)
    }
    /// A cell's size: the font's advance and its line's height.
    private static let cell = NSSize(width: ("M" as NSString).size(withAttributes: [.font: font]).width,
                                     height: NSLayoutManager().defaultLineHeight(for: font))

    func setUp() {
        isEditable = false
        isSelectable = true
        isRichText = false
        drawsBackground = true
        backgroundColor = .black
        font = Self.font
        textContainerInset = NSSize(width: 6, height: 6)
        setAccessibilityIdentifier("terminal")
        setAccessibilityLabel("The COM1 terminal")
    }

    override var acceptsFirstResponder: Bool { true }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        window?.makeFirstResponder(self)
    }

    /// The scroll view's content is `size`: the terminal gets as many cells as fit in it.
    /// Told after the scroll view's layout, not during it: the new size redraws the text.
    func fit(_ size: NSSize) {
        guard emulator != nil, size.width > 0, size.height > 0 else { return }
        let pad = textContainer?.lineFragmentPadding ?? 0
        let columns = Int((size.width - 2 * textContainerInset.width - 2 * pad) / Self.cell.width)
        let rows = Int((size.height - 2 * textContainerInset.height) / Self.cell.height)
        Task { @MainActor [weak self] in
            self?.emulator?.resizeTerminal(columns: max(20, columns), rows: max(5, rows))
        }
    }

    // MARK: the text

    /// Bring the storage up to the emulator's terminal.
    func refresh() {
        guard let terminal = emulator?.terminal, let storage = textStorage else { return }
        guard terminal.takeChanged() || storage.length == 0 else { return }
        let atBottom = isAtBottom
        storage.beginEditing()
        let newly = terminal.scrolled - shownScrolled, gone = terminal.dropped - shownDropped
        if terminal.alternate {
            // The second screen: alone, no scrollback.
            storage.setAttributedString(NSAttributedString())
            committedLines = []
            committedLength = 0
        } else if shownAlternate || newly < 0 || gone < 0 || gone > committedLines.count || newly > terminal.top {
            // Back from the second screen, cleared, or more than the scrollback went at once: start again.
            storage.setAttributedString(NSAttributedString())
            committedLines = []
            committedLength = 0
            add(lines: max(0, terminal.top - terminal.scrollback)..<terminal.top, of: terminal, to: storage)
        } else {
            if gone > 0 {
                let cut = committedLines.prefix(gone).reduce(0, +)
                storage.deleteCharacters(in: NSRange(location: 0, length: cut))
                committedLines.removeFirst(gone)
                committedLength -= cut
            }
            storage.deleteCharacters(in: NSRange(location: committedLength, length: storage.length - committedLength))
            add(lines: (terminal.top - newly)..<terminal.top, of: terminal, to: storage)
        }
        shownScrolled = terminal.scrolled
        shownDropped = terminal.dropped
        shownAlternate = terminal.alternate
        storage.append(screen(of: terminal))
        storage.endEditing()
        needsDisplay = true // the cursor, drawn over the text
        if atBottom { scrollToEndOfDocument(nil) }
    }

    private func add(lines range: Range<Int>, of terminal: Terminal, to storage: NSTextStorage) {
        guard !range.isEmpty else { return }
        let text = NSMutableAttributedString()
        for i in range {
            let line = styled(terminal.cells(i), xterm: terminal.xterm)
            line.append(NSAttributedString(string: "\n", attributes: Self.attributes))
            committedLines.append(line.length)
            text.append(line)
        }
        committedLength += text.length
        storage.append(text)
    }

    /// The screen: on the first, its rows to the cursor's and any after it with something in them; on the second,
    /// all of its rows but the blank ones at the end.
    private func screen(of terminal: Terminal) -> NSAttributedString {
        var end = terminal.height
        let last = terminal.alternate ? 0 : terminal.row
        while end > last + 1 && Self.isBlank(terminal.screenRow(end - 1)) && !(terminal.alternate && terminal.row == end - 1) {
            end -= 1
        }
        let out = NSMutableAttributedString()
        for r in 0..<end {
            if r > 0 { out.append(NSAttributedString(string: "\n", attributes: Self.attributes)) }
            out.append(styled(terminal.screenRow(r), xterm: terminal.xterm))
        }
        return out
    }

    /// The screen's top, in the text container: where its first row starts.
    private func screenTop() -> CGFloat? {
        guard let terminal = emulator?.terminal, let layout = layoutManager, let container = textContainer else { return nil }
        let start = terminal.alternate ? 0 : committedLength
        if start < (textStorage?.length ?? 0) {
            return layout.lineFragmentRect(forGlyphAt: layout.glyphIndexForCharacter(at: start), effectiveRange: nil).minY
        }
        layout.ensureLayout(for: container)
        return layout.extraLineFragmentRect.minY
    }

    /// The xterm's cursor, drawn over its cell as the cell reversed: not a character of the text, so the text is
    /// the screen's alone (as it is read, copied and tested).
    override func draw(_ dirtyRect: NSRect) {
        super.draw(dirtyRect)
        guard let terminal = emulator?.terminal, terminal.xterm, terminal.cursorShown, emulator?.powered == true,
              let top = screenTop(), let container = textContainer else { return }
        let origin = textContainerOrigin
        let rect = NSRect(x: origin.x + container.lineFragmentPadding + CGFloat(min(terminal.col, terminal.width - 1)) * Self.cell.width,
                          y: origin.y + top + CGFloat(terminal.row) * Self.cell.height,
                          width: Self.cell.width, height: Self.cell.height)
        guard rect.intersects(dirtyRect) else { return }
        NSColor.white.set()
        rect.fill(using: .difference)
    }

    private static func isBlank(_ cells: [TermCell]) -> Bool {
        cells.allSatisfy { $0.ch == 0x20 && $0.attr.bg == TermAttr.normal && $0.attr.flags & TermAttr.reverse == 0 }
    }

    /// A row's cells as text in their colours, to the last that shows.
    private func styled(_ cells: [TermCell], xterm: Bool) -> NSMutableAttributedString {
        var end = cells.count
        while end > 0 && cells[end - 1].ch == 0x20 && cells[end - 1].attr.bg == TermAttr.normal
            && cells[end - 1].attr.flags & TermAttr.reverse == 0 {
            end -= 1
        }
        let out = NSMutableAttributedString()
        guard xterm else {
            var s = String.UnicodeScalarView()
            for c in cells[..<end] { s.append(Unicode.Scalar(c.ch) ?? " ") }
            out.append(NSAttributedString(string: String(s), attributes: Self.attributes))
            return out
        }
        var i = 0
        while i < end {
            let attr = cells[i].attr
            var s = String.UnicodeScalarView()
            var j = i
            while j < end {
                guard cells[j].attr == attr else { break }
                s.append(Unicode.Scalar(cells[j].ch) ?? "\u{FFFD}")
                j += 1
            }
            out.append(NSAttributedString(string: String(s), attributes: Self.look(attr)))
            i = j
        }
        return out
    }

    /// A cell's attributes as text's: its colours (bold brightens the first eight, dim fades), reversed, underlined.
    private static func look(_ a: TermAttr) -> [NSAttributedString.Key: Any] {
        var fg = a.fg == TermAttr.normal ? normalForeground : colours[Int(a.fg & 15)]
        if a.flags & TermAttr.bold != 0 && a.fg < 8 { fg = colours[Int(a.fg) + 8] }
        var bg: NSColor? = a.bg == TermAttr.normal ? nil : colours[Int(a.bg & 15)]
        if a.flags & TermAttr.reverse != 0 {
            let back = bg ?? .black
            bg = fg
            fg = back
        }
        if a.flags & TermAttr.dim != 0 { fg = fg.withAlphaComponent(0.6) }
        if a.flags & TermAttr.hidden != 0 { fg = bg ?? .black }
        var out: [NSAttributedString.Key: Any] = [.font: font, .foregroundColor: fg]
        if let bg { out[.backgroundColor] = bg }
        if a.flags & TermAttr.underline != 0 { out[.underlineStyle] = NSUnderlineStyle.single.rawValue }
        return out
    }

    private var isAtBottom: Bool {
        guard let clip = enclosingScrollView?.contentView else { return true }
        return clip.bounds.maxY >= bounds.maxY - 4
    }

    // MARK: the keys

    override func keyDown(with event: NSEvent) {
        guard let emulator else { return super.keyDown(with: event) }
        var m: KeyModifiers = []
        if event.modifierFlags.contains(.shift) { m.insert(.shift) }
        if event.modifierFlags.contains(.control) { m.insert(.control) }
        if event.modifierFlags.contains(.option) { m.insert(.option) }
        if event.modifierFlags.contains(.command) { m.insert(.command) }
        let terminal = emulator.terminal
        let bytes: [UInt8]?
        if terminal.xterm {
            // Control's and Option's letters by the key, not what they made of it; otherwise the character as typed.
            let chars = (m.contains(.control) || m.contains(.option) ? event.charactersIgnoringModifiers : event.characters) ?? ""
            bytes = SerialKeys.xterm(keyCode: event.keyCode, characters: chars, modifiers: m, appCursor: terminal.appCursor)
        } else {
            let chars = (m.contains(.control) ? event.charactersIgnoringModifiers : event.characters) ?? ""
            bytes = SerialKeys.bytes(keyCode: event.keyCode, characters: chars, modifiers: m)
        }
        if let bytes {
            emulator.sendSerial(bytes)
        } else {
            super.keyDown(with: event)
        }
    }

    override func paste(_ sender: Any?) {
        guard let emulator, let text = NSPasteboard.general.string(forType: .string) else { return }
        emulator.sendSerial(SerialKeys.paste(text))
    }

    override func validateUserInterfaceItem(_ item: any NSValidatedUserInterfaceItem) -> Bool {
        item.action == #selector(paste(_:)) ? NSPasteboard.general.string(forType: .string) != nil
            : super.validateUserInterfaceItem(item)
    }

    // MARK: the mouse

    /// Whether the mouse is the program's for this event: it asked (and the power is on), and Shift isn't held.
    private func mouseReported(_ event: NSEvent) -> Bool {
        guard let emulator, emulator.powered, emulator.terminal.mouse != .off else { return false }
        return !event.modifierFlags.contains(.shift)
    }

    /// The screen's cell under the event, from (0, 0) at its top left.
    private func cellAt(_ event: NSEvent) -> (column: Int, row: Int)? {
        guard let terminal = emulator?.terminal, let container = textContainer, let top = screenTop() else { return nil }
        let p = convert(event.locationInWindow, from: nil)
        let origin = textContainerOrigin
        let row = Int(((p.y - origin.y - top) / Self.cell.height).rounded(.down))
        let column = Int(((p.x - origin.x - container.lineFragmentPadding) / Self.cell.width).rounded(.down))
        return (min(max(column, 0), terminal.width - 1), min(max(row, 0), terminal.height - 1))
    }

    private func modifiers(_ event: NSEvent) -> KeyModifiers {
        var m: KeyModifiers = []
        if event.modifierFlags.contains(.option) { m.insert(.option) }
        if event.modifierFlags.contains(.control) { m.insert(.control) }
        return m
    }

    private func report(_ button: Int, _ kind: SerialKeys.Mouse.Kind, _ event: NSEvent) {
        guard let emulator, let at = cellAt(event) else { return }
        let terminal = emulator.terminal
        let e = SerialKeys.Mouse(button: button, kind: kind, column: at.column, row: at.row, modifiers: modifiers(event))
        if let bytes = SerialKeys.mouse(e, tracking: terminal.mouse, sgr: terminal.mouseSGR) { emulator.sendSerial(bytes) }
        reporting = kind == .release ? nil : (button, at.column, at.row)
    }

    private func pressed(_ button: Int, _ event: NSEvent) -> Bool {
        guard mouseReported(event) else { return false }
        window?.makeFirstResponder(self)
        report(button, .press, event)
        return true
    }

    private func dragged(_ event: NSEvent) -> Bool {
        guard let held = reporting else { return false }
        if let at = cellAt(event), at.column != held.column || at.row != held.row { report(held.button, .drag, event) }
        return true
    }

    private func released(_ event: NSEvent) -> Bool {
        guard let held = reporting else { return false }
        report(held.button, .release, event)
        return true
    }

    override func mouseDown(with event: NSEvent) { if !pressed(0, event) { super.mouseDown(with: event) } }
    override func mouseDragged(with event: NSEvent) { if !dragged(event) { super.mouseDragged(with: event) } }
    override func mouseUp(with event: NSEvent) { if !released(event) { super.mouseUp(with: event) } }
    override func rightMouseDown(with event: NSEvent) { if !pressed(2, event) { super.rightMouseDown(with: event) } }
    override func rightMouseDragged(with event: NSEvent) { if !dragged(event) { super.rightMouseDragged(with: event) } }
    override func rightMouseUp(with event: NSEvent) { if !released(event) { super.rightMouseUp(with: event) } }
    override func otherMouseDown(with event: NSEvent) { if !pressed(1, event) { super.otherMouseDown(with: event) } }
    override func otherMouseDragged(with event: NSEvent) { if !dragged(event) { super.otherMouseDragged(with: event) } }
    override func otherMouseUp(with event: NSEvent) { if !released(event) { super.otherMouseUp(with: event) } }

    override func menu(for event: NSEvent) -> NSMenu? { mouseReported(event) ? nil : super.menu(for: event) }

    /// The wheel's turn not yet reported: a report a line (a trackpad's points counted in rows).
    private var wheel: CGFloat = 0

    override func scrollWheel(with event: NSEvent) {
        guard mouseReported(event) else {
            wheel = 0
            return super.scrollWheel(with: event)
        }
        wheel += event.hasPreciseScrollingDeltas ? event.scrollingDeltaY / Self.cell.height : event.scrollingDeltaY
        while abs(wheel) >= 1 {
            report(wheel > 0 ? 64 : 65, .press, event)
            wheel -= wheel > 0 ? 1 : -1
        }
        reporting = nil
    }
}
