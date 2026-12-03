// TerminalView.swift — the serial terminal's window: COM1's output (the emulator's Terminal) as monospaced text
// with its scrollback, and what is typed or pasted there sent to COM1's input.
//
// The text view is read-only to the Mac (selectable, so text can be copied) and takes the keys itself: each one
// becomes the bytes a serial terminal sends (OOEKit's SerialKeys, the page's crt/keyboard.ts), and Paste sends
// the pasteboard's text the same way. The emulator drains the serial line on its frame loop whether or not this
// window is open, and tells the view when the text changed; the view appends what scrolled off the screen and
// redraws only the screen's lines, so a long scrollback costs nothing per frame. It keeps to the bottom unless
// it has been scrolled up.

import AppKit
import OOEKit
import SwiftUI

struct TerminalWindow: View {
    @ObservedObject var emulator: Emulator

    var body: some View {
        TerminalView(emulator: emulator)
            .frame(minWidth: 480, idealWidth: 700, minHeight: 240, idealHeight: 520)
            .toolbar {
                ToolbarItemGroup(placement: .primaryAction) {
                    Toggle(isOn: $emulator.serialCaps) { Label("Caps", systemImage: "capslock") }
                        .help("Type capitals, as the monitors expect")
                    Button { emulator.terminal.clear(); emulator.onSerial?() } label: {
                        Label("Clear", systemImage: "clear")
                    }
                    .help("Clear the terminal and its scrollback")
                }
            }
            .navigationTitle("Serial Terminal")
            .navigationSubtitle(emulator.powered ? "COM1" : "COM1 · off")
    }
}

struct TerminalView: NSViewRepresentable {
    let emulator: Emulator

    func makeNSView(context: Context) -> NSScrollView {
        let scroll = TerminalTextView.scrollableTextView()
        scroll.hasVerticalScroller = true
        scroll.backgroundColor = .black
        guard let text = scroll.documentView as? TerminalTextView else { return scroll }
        text.emulator = emulator
        text.refresh()
        emulator.onSerial = { [weak text] in text?.refresh() }
        return scroll
    }

    func updateNSView(_ nsView: NSScrollView, context: Context) {}

    static func dismantleNSView(_ nsView: NSScrollView, coordinator: ()) {
        (nsView.documentView as? TerminalTextView)?.emulator?.onSerial = nil
    }
}

final class TerminalTextView: NSTextView {
    weak var emulator: Emulator?

    /// What the storage holds: the lines that scrolled off (each with its newline), then the screen.
    private var shownScrolled = 0, shownDropped = 0
    /// The length of the scrolled-off part (in UTF-16 units: the text is ASCII, so characters).
    private var committedLength = 0
    /// Each scrolled-off line's length with its newline, oldest first, to drop them from the top.
    private var committedLines: [Int] = []

    private static let font = NSFont.monospacedSystemFont(ofSize: 13, weight: .regular)
    private static let attributes: [NSAttributedString.Key: Any] = [
        .font: font, .foregroundColor: NSColor(white: 0.85, alpha: 1),
    ]

    override class func scrollableTextView() -> NSScrollView {
        let scroll = NSScrollView()
        let text = TerminalTextView(frame: .zero)
        text.minSize = .zero
        text.maxSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: CGFloat.greatestFiniteMagnitude)
        text.isVerticallyResizable = true
        text.isHorizontallyResizable = false
        text.autoresizingMask = [.width]
        text.textContainer?.widthTracksTextView = true
        text.setUp()
        scroll.documentView = text
        return scroll
    }

    private func setUp() {
        isEditable = false
        isSelectable = true
        isRichText = false
        drawsBackground = true
        backgroundColor = .black
        font = Self.font
        textContainerInset = NSSize(width: 6, height: 6)
        setAccessibilityIdentifier("terminal")
        setAccessibilityLabel("The serial terminal")
    }

    override var acceptsFirstResponder: Bool { true }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        window?.makeFirstResponder(self)
    }

    // MARK: the text

    /// Bring the storage up to the emulator's terminal.
    func refresh() {
        guard let terminal = emulator?.terminal, let storage = textStorage else { return }
        guard terminal.takeChanged() || storage.length == 0 else { return }
        let atBottom = isAtBottom
        storage.beginEditing()
        let newly = terminal.scrolled - shownScrolled, gone = terminal.dropped - shownDropped
        if newly < 0 || gone < 0 || gone > committedLines.count || newly > terminal.top {
            // Cleared, or more than the scrollback went at once: start again.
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
        // The screen: its lines to the cursor's, and any after it with text.
        var end = terminal.lines.count
        while end > terminal.top + terminal.row + 1 && terminal.line(end - 1).isEmpty { end -= 1 }
        let screen = (terminal.top..<end).map(terminal.line).joined(separator: "\n")
        storage.append(NSAttributedString(string: screen, attributes: Self.attributes))
        storage.endEditing()
        if atBottom { scrollToEndOfDocument(nil) }
    }

    private func add(lines range: Range<Int>, of terminal: Terminal, to storage: NSTextStorage) {
        guard !range.isEmpty else { return }
        var text = ""
        for i in range {
            let line = terminal.line(i) + "\n"
            committedLines.append(line.utf16.count)
            text += line
        }
        committedLength += text.utf16.count
        storage.append(NSAttributedString(string: text, attributes: Self.attributes))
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
        // Control's letters by the key, not what Control made of it; otherwise the character as typed.
        let chars = (m.contains(.control) ? event.charactersIgnoringModifiers : event.characters) ?? ""
        if let bytes = SerialKeys.bytes(keyCode: event.keyCode, characters: chars, modifiers: m, caps: emulator.serialCaps) {
            emulator.sendSerial(bytes)
        } else {
            super.keyDown(with: event)
        }
    }

    override func paste(_ sender: Any?) {
        guard let emulator, let text = NSPasteboard.general.string(forType: .string) else { return }
        emulator.sendSerial(SerialKeys.paste(text, caps: emulator.serialCaps))
    }

    override func validateUserInterfaceItem(_ item: any NSValidatedUserInterfaceItem) -> Bool {
        item.action == #selector(paste(_:)) ? NSPasteboard.general.string(forType: .string) != nil
            : super.validateUserInterfaceItem(item)
    }
}
