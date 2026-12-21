// OO2Card.swift — OOEKit: the OO-2's OODOS card, as the app's oo2-card.json or the published pointer names it
// (docs/plans/oo2-mac.md, M7 and "The latest OODOS").
//
// The card is published on the assets site as a gzipped image, and a JSON file pins it: its URL and two sha256s, the
// gzip's and the image's, in the shape of the website's own (apps/web/ui/src/oo2-card.json; the two may name
// different cards, each for its own kit), with the card's OODOS version and the kit it needs ("oo2/0.14"). It is
// fetched with Catalog's plain HTTPS GET (a generic User-Agent, nothing of the person's) and checked as the web page's
// fetchPublishedCard (ui/sd-bar.ts) checks it: the gzip's sum before anything is unzipped, then the image's. Anything
// else is refused, saying why: bytes that aren't gzip (the published file is), a sum that doesn't match, a gzip that
// won't unzip.
//
// The card is kept as a file, in the folder the app gives (its support folder's Cards/, where the catalog's cards
// go), so it goes in as any card's file does and its changes are written back to it (SdFile). Beside it goes its
// record, the JSON that named it (oodos2-2.4.img.json), so the app knows the card's version and kit later. Once it
// is there it is used as it is, changes and all, with no fetch; `fresh` fetches it again and writes it over the old
// one, only once the new one has passed both checks.
//
// The latest OODOS (`latest`): the pointer (oo-2/oodos/latest.json on the assets site, in the same shape) names the
// newest card. A card of another version is another file, so a new version never writes over a card the machine has
// changed: the old ones stay in the folder, as they were. Offline, or with a pointer that can't be read or isn't a
// card, the newest card kept for the app's kit goes in; with none, the app's own (oo2-card.json). A pointer naming a
// kit the app hasn't got leaves the app on the newest card for its own, and says so.

import Foundation

public struct OO2Card: Equatable, Sendable {
    public var url: URL
    public var gzipSha256: String
    public var imageSha256: String
    /// The OODOS version on the card ("2.4"), and the kit it needs ("oo2/0.14"): nil where the JSON doesn't say.
    public var version: String?
    public var kit: String?

    public init(url: URL, gzipSha256: String, imageSha256: String, version: String? = nil, kit: String? = nil) {
        self.url = url
        self.gzipSha256 = gzipSha256.lowercased()
        self.imageSha256 = imageSha256.lowercased()
        self.version = version
        self.kit = kit
    }

    /// "OODOS 2.4", or the card's name where its version isn't known.
    public var title: String { version.map { "OODOS \($0)" } ?? name }

    /// Its name in the slot and in the folder: the published file's, without its .gz ("oodos2-2.2.img").
    public var name: String {
        let file = url.lastPathComponent
        return file.lowercased().hasSuffix(".gz") ? String(file.dropLast(3)) : file
    }

    /// The JSON's card: `url` (https, a .gz), `gzipSha256` and `imageSha256`, and if it has them `version` (digits and
    /// dots, and perhaps a pre-release label: "2.14-beta-b90") and `kit`.
    public static func parse(_ json: Data) throws -> OO2Card {
        guard let o = (try? JSONSerialization.jsonObject(with: json)) as? [String: Any],
              let u = o["url"] as? String, let url = URL(string: u), url.scheme == "https", u.lowercased().hasSuffix(".gz"),
              let gz = o["gzipSha256"] as? String, let img = o["imageSha256"] as? String,
              [gz, img].allSatisfy({ $0.range(of: #"^[0-9a-fA-F]{64}$"#, options: .regularExpression) != nil })
        else { throw CatalogError("that JSON isn't a card's url and two sha256s") }
        let version = o["version"], kit = o["kit"]
        guard version == nil || (version as? String).flatMap(versionParts) != nil,
              kit == nil || (kit as? String).map({ !$0.isEmpty }) == true
        else { throw CatalogError("that JSON's version or kit isn't one") }
        return OO2Card(url: url, gzipSha256: gz, imageSha256: img, version: version as? String, kit: kit as? String)
    }

    /// The pointer's card (or a kept card's record): a card's JSON that names its version and its kit too.
    public static func pointer(_ json: Data) throws -> OO2Card {
        let card = try parse(json)
        guard card.version != nil, card.kit != nil else { throw CatalogError("that JSON doesn't name the card's version and kit") }
        return card
    }

    /// The JSON for this card, in the pointer's shape.
    public var json: Data {
        var o: [String: String] = ["url": url.absoluteString, "gzipSha256": gzipSha256, "imageSha256": imageSha256]
        o["version"] = version
        o["kit"] = kit
        return (try? JSONSerialization.data(withJSONObject: o, options: [.prettyPrinted, .sortedKeys, .withoutEscapingSlashes])) ?? Data()
    }

    /// "2.3.1" as [2, 3, 1]; nil if it isn't digits and dots.
    static func versionNumbers(_ v: String) -> [Int]? {
        let parts = v.split(separator: ".", omittingEmptySubsequences: false)
        guard !parts.isEmpty, parts.allSatisfy({ !$0.isEmpty && $0.allSatisfy(\.isASCII) && $0.allSatisfy(\.isNumber) }) else { return nil }
        return parts.compactMap { Int($0) }
    }

    /// "2.14-beta-b90" as its numbers [2, 14] and its pre-release label "beta-b90" ("2.14": no label); nil if it isn't
    /// digits and dots, then perhaps "-" and a label of one or more ASCII letters, digits, dots and dashes. A beta's
    /// version is never its release's, so their cards are never one file (oodos2-2.14-beta-b90.img, oodos2-2.14.img).
    static func versionParts(_ v: String) -> (numbers: [Int], label: String?)? {
        let dash = v.firstIndex(of: "-")
        guard let numbers = versionNumbers(String(v[..<(dash ?? v.endIndex)])) else { return nil }
        guard let dash else { return (numbers, nil) }
        let label = String(v[v.index(after: dash)...])
        guard !label.isEmpty, label.allSatisfy({ $0.isASCII && ($0.isLetter || $0.isNumber || $0 == "." || $0 == "-") }) else { return nil }
        return (numbers, label)
    }

    /// A label as its runs of digits and of other characters ("beta-b90": "beta-b", "90").
    private static func runs(_ label: String) -> [Substring] {
        var out: [Substring] = [], start = label.startIndex
        for i in label.indices where i != start && label[i].isNumber != label[label.index(before: i)].isNumber {
            out.append(label[start..<i])
            start = i
        }
        if start < label.endIndex { out.append(label[start...]) }
        return out
    }

    /// Label `a` is after label `b`: run by run, digits as numbers (b100 after b90) and the rest as text (rc after
    /// beta); where one is the other and more, the longer is after.
    private static func label(_ a: String, isAfter b: String) -> Bool {
        let x = runs(a), y = runs(b)
        for (p, q) in zip(x, y) where p != q {
            if p.first?.isNumber == true && q.first?.isNumber == true {
                let p0 = p.drop(while: { $0 == "0" }), q0 = q.drop(while: { $0 == "0" })
                if p0.count != q0.count { return p0.count > q0.count }
                if p0 != q0 { return p0 > q0 }
                continue
            }
            return p > q
        }
        return x.count > y.count
    }

    /// This card's version is after `other`'s (2.3.1 after 2.3, 2.10 after 2.9); a labelled version is before its
    /// release and after the version before (2.13 < 2.14-beta-b90 < 2.14), and two labels of the same numbers go by
    /// `label(_:isAfter:)`. An unknown version is the oldest.
    public func isNewer(than other: OO2Card) -> Bool {
        guard let a = version.flatMap(Self.versionParts) else { return false }
        guard let b = other.version.flatMap(Self.versionParts) else { return true }
        for i in 0..<max(a.numbers.count, b.numbers.count) {
            let x = i < a.numbers.count ? a.numbers[i] : 0, y = i < b.numbers.count ? b.numbers[i] : 0
            if x != y { return x > y }
        }
        switch (a.label, b.label) {
        case (nil, nil), (_?, nil): return false
        case (nil, _?): return true
        case let (x?, y?): return Self.label(x, isAfter: y)
        }
    }

    /// Downloaded bytes made the card's image: the gzip's sum checked before anything is unzipped, then the image's.
    public func check(_ bytes: Data) throws -> Data {
        guard bytes.count >= 2, bytes[bytes.startIndex] == 0x1F, bytes[bytes.startIndex + 1] == 0x8B else {
            throw CatalogError("what came isn't a gzip file, so it isn't the card published")
        }
        guard Catalog.sha256(bytes) == gzipSha256 else {
            throw CatalogError("what came isn't the card published: the gzip's sha256 doesn't match")
        }
        let image: Data
        do {
            image = try Catalog.ungzip(bytes)
        } catch {
            throw CatalogError("the card's gzip file couldn't be unzipped")
        }
        guard Catalog.sha256(image) == imageSha256 else {
            throw CatalogError("what came isn't the card published: the image's sha256 doesn't match")
        }
        return image
    }

    /// Where it is kept in `folder`, and its record beside it.
    public func file(in folder: URL) -> URL { folder.appendingPathComponent(name) }
    public func record(in folder: URL) -> URL { folder.appendingPathComponent(name + ".json") }

    /// The card fetched by `get` and checked: its image, or why not (the site's answer, or the check's).
    public func download(get: @Sendable (URL) async throws -> Data = { try await Catalog.fetch($0) }) async throws -> Data {
        let bytes: Data
        do {
            bytes = try await get(url)
        } catch let why as CatalogError {
            throw CatalogError("\(url.host ?? "the site") didn't send the card: \(why)")
        } catch {
            throw CatalogError("\(url.host ?? "the site") didn't answer: \(error.localizedDescription)")
        }
        return try check(bytes)
    }

    /// The image written to its file in `folder` (made if need be), over what was there, and its record beside it.
    @discardableResult
    public func keep(_ image: Data, in folder: URL) throws -> URL {
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let file = file(in: folder)
        try image.write(to: file, options: .atomic)
        try json.write(to: record(in: folder), options: .atomic)
        return file
    }

    /// The cards kept in `folder` with their records (a card kept before records were, has none: it isn't listed).
    public static func kept(in folder: URL) -> [OO2Card] {
        let files = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? []
        return files.filter { $0.lastPathComponent.hasSuffix(".img.json") }.compactMap { record in
            guard let card = try? pointer(Data(contentsOf: record)), card.record(in: folder).lastPathComponent == record.lastPathComponent,
                  FileManager.default.fileExists(atPath: card.file(in: folder).path) else { return nil }
            return card
        }
    }

    /// The card's file in `folder`: the one there already (with its changes), or, if there is none or `fresh`,
    /// downloaded, checked and kept there. A fetch or a check that fails throws, and leaves what was there.
    public func fetch(into folder: URL, fresh: Bool = false,
                      get: @Sendable (URL) async throws -> Data = { try await Catalog.fetch($0) }) async throws -> URL {
        let file = file(in: folder)
        if !fresh && FileManager.default.fileExists(atPath: file.path) { return file }
        return try keep(try await download(get: get), in: folder)
    }

    /// The card the OO-2 opens with, and the window's words about it.
    public struct Choice: Equatable, Sendable {
        public var card: OO2Card
        /// Its file in the folder.
        public var file: URL
        /// What the window says about it (nil: nothing to say).
        public var note: String?
    }

    /// The card for the app's `kit` (docs/plans/oo2-mac.md, "The latest OODOS"): the one the pointer at `pointer`
    /// names (nil: none read), kept in `folder` or fetched there; else the newest kept for `kit`; else `bundled`, the
    /// app's own, kept or fetched. A card fetched is a new file: the cards already there are left as they are.
    /// Throws only when no card can be had (offline with none kept), saying why.
    public static func latest(pointer: URL?, kit: String, bundled: OO2Card, folder: URL,
                              readPointer: @Sendable (URL) async throws -> Data = { try await Catalog.fetch($0, timeout: 10) },
                              get: @Sendable (URL) async throws -> Data = { try await Catalog.fetch($0) }) async throws -> Choice {
        var named: OO2Card?
        if let pointer, let bytes = try? await readPointer(pointer) { named = try? Self.pointer(bytes) }
        let kept = Self.kept(in: folder).filter { $0.kit == kit }
        let newestKept = kept.reduce(nil as OO2Card?) { best, c in best.map { c.isNewer(than: $0) ? c : $0 } ?? c }

        /// `card`'s file: the one kept, or fetched. Nil (and `why`) if it isn't kept and couldn't be fetched.
        func have(_ card: OO2Card) async -> (URL?, Error?) {
            let file = card.file(in: folder)
            if FileManager.default.fileExists(atPath: file.path) {
                if !FileManager.default.fileExists(atPath: card.record(in: folder).path) {
                    try? card.json.write(to: card.record(in: folder), options: .atomic)
                }
                return (file, nil)
            }
            do {
                return (try card.keep(try await card.download(get: get), in: folder), nil)
            } catch {
                return (nil, error)
            }
        }
        /// The OODOS cards in the folder besides `card`'s, kept from before.
        func others(than card: OO2Card) -> Bool {
            let files = (try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? []
            return files.contains { $0 != card.name && $0.hasPrefix("oodos") && $0.hasSuffix(".img") }
        }

        var note: String?
        if let named {
            if named.kit == kit {
                let fetched = !FileManager.default.fileExists(atPath: named.file(in: folder).path)
                let (file, why) = await have(named)
                if let file {
                    return Choice(card: named, file: file, note: fetched && others(than: named)
                        ? "\(named.title) is new: the cards before it are kept in Cards/, as they were" : nil)
                }
                note = "\(named.title) couldn't be fetched (\(why.map { "\($0)" } ?? "?"))"
            } else {
                note = "\(named.title) needs kit \(named.kit ?? "?"), which this app hasn't got"
            }
        }
        let card = newestKept ?? bundled
        let fetched = !FileManager.default.fileExists(atPath: card.file(in: folder).path)
        let (file, why) = await have(card)
        guard let file else { throw why ?? CatalogError("the card couldn't be had") }
        if let note { return Choice(card: card, file: file, note: "\(note): \(card.title) runs") }
        return Choice(card: card, file: file, note: fetched && others(than: card)
            ? "\(card.title) is new: the cards before it are kept in Cards/, as they were" : nil)
    }
}
