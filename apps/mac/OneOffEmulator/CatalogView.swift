// CatalogView.swift — the disk catalog's sheet: images the site offers, for the SD card's slot, a Disk II drive or
// one of Apple II mode's ROMs, as the web page's Catalog… (apps/web/ui/src/ui/catalog.ts).
//
// The sheet reads its folder's index.json from the assets site (OOEKit's Catalog: a plain HTTPS GET, a generic
// User-Agent, nothing of the person's), at most once a minute, and lists what it can use: the title, the size
// (and unzipped), the description and details, the credit. Its action downloads the file, checks it against the
// index's sha256, unzips it, and hands it to the row's own code, the same as a file of the owner's:
//
// - an SD card goes into the app's support folder (Cards/, unzipped) and in from there, so its changes are
//   written back to that file as any card's are; a card already there asks whether to use that copy (with its
//   changes) or replace it with a fresh one;
// - a disk is kept in the support folder too (Disks/), and goes into its drive from there, so its changes are
//   written back to that file as any disk's are;
// - a ROM joins the cartridge (Apple II mode's ROMs, AppleII.swift).
//
// A failed download leaves the slot as it was, and the sheet says why, with Try Again. The .sid folder isn't
// offered: the Mac doesn't play .sid tunes yet.

import AppKit
import OOEKit
import SwiftUI

/// What the sheet is open for: a row, and for a disk its drive.
struct CatalogRequest: Identifiable, Equatable {
    var slot: CatalogSlot
    var drive = 0
    var id: String { "\(slot.rawValue)-\(drive)" }

    var title: String {
        switch slot {
        case .sd: return "SD card"
        case .disk: return "Disk II, drive \(drive + 1)"
        case .iieRom: return "Apple IIe ROM"
        case .iieChars: return "IIe character ROM"
        case .disk2Boot: return "Disk II boot PROM"
        case .disk2Seq: return "Disk II sequencer PROM"
        case .bios: return "BIOS"
        case .sid: return ".sid tune"
        }
    }

    var action: String { slot == .sd || slot == .disk ? "Insert" : "Load" }
}

/// The folders' indexes, read at most once a minute.
@MainActor
final class CatalogIndex {
    static let shared = CatalogIndex()
    static let fresh: TimeInterval = 60
    private var cache: [CatalogFolder: (at: Date, items: [CatalogItem])] = [:]

    func items(_ folder: CatalogFolder) async throws -> [CatalogItem] {
        if let c = cache[folder], Date().timeIntervalSince(c.at) < Self.fresh { return c.items }
        let data = try await Catalog.fetch(Catalog.indexURL(folder))
        switch Catalog.parseIndex(data, folder: folder) {
        case .success(let items):
            cache[folder] = (Date(), items)
            return items
        case .failure(let why):
            throw why
        }
    }
}

@MainActor
final class CatalogModel: ObservableObject {
    let request: CatalogRequest
    @Published var items: [CatalogItem] = []
    @Published var selected: String?
    @Published var loading = true
    @Published var why: String?
    @Published var progress: String?
    @Published var busy = false
    private var task: Task<Void, Never>?

    init(_ request: CatalogRequest) { self.request = request }

    func load() {
        loading = true
        why = nil
        Task {
            do {
                items = Catalog.items(try await CatalogIndex.shared.items(request.slot.folder), for: request.slot)
                if selected == nil { selected = items.first?.id }
            } catch {
                why = "\(Catalog.base.host ?? "The catalog") didn't answer: \(error.localizedDescription)"
            }
            loading = false
        }
    }

    var item: CatalogItem? { items.first { $0.id == selected } }

    /// Download the selected item and hand it to its row. `done` closes the sheet once it went in.
    func take(into emulator: Emulator, done: @escaping () -> Void) {
        guard let item, !busy else { return }
        busy = true
        why = nil
        progress = "Starting…"
        let request = request
        task = Task {
            defer {
                busy = false
                progress = nil
            }
            do {
                let url = Catalog.fileURL(item, in: request.slot.folder)
                let bytes = try await Catalog.fetch(url) { got, total in
                    let text = total > 0 ? "\(Catalog.fileSize(Int(got))) of \(Catalog.fileSize(Int(total)))" : Catalog.fileSize(Int(got))
                    Task { @MainActor in if self.busy { self.progress = text } }
                }
                try Task.checkCancellation()
                progress = item.gzip ? "Unzipping…" : "Checking…"
                let data = try Catalog.finish(bytes, for: item)
                if try put(data, item: item, request: request, emulator: emulator) { done() }
            } catch is CancellationError {
                why = "The download was cancelled."
            } catch {
                why = "\(item.title): \(error)"
            }
        }
    }

    func cancel() { task?.cancel() }

    /// The bytes to the row. @return false if the owner said no to a question
    private func put(_ data: Data, item: CatalogItem, request: CatalogRequest, emulator: Emulator) throws -> Bool {
        switch request.slot {
        case .sd:
            let folder = Emulator.supportFolder.appendingPathComponent("Cards", isDirectory: true)
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            let url = folder.appendingPathComponent(item.slotName)
            if FileManager.default.fileExists(atPath: url.path) {
                let alert = NSAlert()
                alert.messageText = "\(item.slotName) is already here"
                alert.informativeText = "A copy from the catalog is in \(folder.path), with any changes the machine made to it. Use that copy, or replace it with a fresh one?"
                alert.addButton(withTitle: "Use My Copy")
                alert.addButton(withTitle: "Replace It")
                alert.addButton(withTitle: "Cancel")
                switch alert.runModal() {
                case .alertFirstButtonReturn: break
                case .alertSecondButtonReturn: try data.write(to: url, options: .atomic)
                default: return false
                }
            } else {
                try data.write(to: url, options: .atomic)
            }
            emulator.insertSd(from: url)
            if item.protect { emulator.setSdProtected(true) }
            return emulator.sdName == item.slotName
        case .disk:
            guard let url = try emulator.keepCatalogDisk(data, name: item.slotName) else { return false }
            emulator.insertDisk(request.drive, from: url, protect: item.protect)
            return emulator.drives[request.drive].name == item.slotName
        case .iieRom, .iieChars, .disk2Boot, .disk2Seq:
            let part: Cartridges.Part = switch request.slot {
            case .iieRom: .rom
            case .iieChars: .chars
            case .disk2Boot: .diskBoot
            default: .diskSequencer
            }
            try emulator.loadRom(part, RomFile(name: item.slotName, bytes: data))
            return true
        case .bios, .sid:
            throw CatalogError("the Mac app doesn't take a \(request.title) yet")
        }
    }
}

struct CatalogSheet: View {
    @ObservedObject var emulator: Emulator
    @StateObject private var model: CatalogModel
    @Environment(\.dismiss) private var dismiss

    init(emulator: Emulator, request: CatalogRequest) {
        self.emulator = emulator
        _model = StateObject(wrappedValue: CatalogModel(request))
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text("Catalog · \(model.request.title)").font(.title3.weight(.semibold))
            HStack(alignment: .top, spacing: 12) {
                List(model.items, selection: $model.selected) { item in
                    VStack(alignment: .leading, spacing: 2) {
                        Text(item.title)
                        Text(item.sizeText).font(.caption).foregroundStyle(.secondary)
                    }
                    .tag(item.id)
                    .accessibilityIdentifier("catalog-item")
                }
                .frame(width: 240)
                .accessibilityIdentifier("catalog-list")
                ScrollView {
                    VStack(alignment: .leading, spacing: 6) {
                        if let item = model.item {
                            Text(item.title).font(.headline)
                            Text(item.file).font(.caption.monospaced()).foregroundStyle(.secondary)
                            if !item.description.isEmpty { Text(item.description) }
                            ForEach(item.details, id: \.0) { k, v in
                                HStack(alignment: .top) {
                                    Text(k).foregroundStyle(.secondary).frame(width: 90, alignment: .leading)
                                    Text(v)
                                }
                                .font(.callout)
                            }
                            if !item.credit.isEmpty { Text(item.credit).font(.caption).foregroundStyle(.secondary) }
                            if item.protect { Text("Goes in write-protected.").font(.caption) }
                        } else if model.loading {
                            ProgressView("Reading the catalog…")
                        } else if model.why == nil {
                            Text("Nothing in the catalog for this yet.").foregroundStyle(.secondary)
                        }
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
            }
            if let why = model.why {
                HStack {
                    Text(why).foregroundStyle(.red).accessibilityIdentifier("catalog-why")
                    if model.items.isEmpty { Button("Try Again") { model.load() } }
                }
            }
            HStack {
                Text(model.progress ?? hint).font(.caption).foregroundStyle(.secondary).accessibilityIdentifier("catalog-progress")
                Spacer()
                Button("Cancel") {
                    if model.busy { model.cancel() } else { dismiss() }
                }
                .keyboardShortcut(.cancelAction)
                Button(model.request.action) { model.take(into: emulator) { dismiss() } }
                    .keyboardShortcut(.defaultAction)
                    .disabled(model.item == nil || model.busy)
                    .accessibilityIdentifier("catalog-take")
            }
        }
        .padding(16)
        .frame(width: 640, height: 400)
        .onAppear { model.load() }
    }

    private var hint: String {
        switch model.request.slot {
        case .sd: return "Kept in the app's folder, and its changes saved there, as any card's."
        case .disk: return "Kept in the app's folder, and its changes saved there, as any disk's."
        default: return "Kept by the app, as Load… does: the machine restarts on it."
        }
    }
}
