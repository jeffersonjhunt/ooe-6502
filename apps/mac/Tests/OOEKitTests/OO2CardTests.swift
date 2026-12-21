// OO2CardTests.swift — the OO-2's OODOS card as the app gets it (OOEKit's OO2Card, docs/plans/oo2-mac.md, M7 and
// "The latest OODOS"): the check takes the right bytes and refuses a wrong gzip sum, a wrong image sum and a file that
// isn't gzip, each saying so; a kept card is used as it is, and a failed fetch leaves it; the latest card: the
// pointer's fetched as a new file beside the cards kept, which stay as they were; offline, or a pointer that isn't a
// card, the newest kept for the kit, else the app's own; a pointer naming another kit leaving the newest for the
// app's, saying so; and the real card, fetched from the site by the app's own oo2-card.json, boots kit 0.12 to
// OODOS's prompt. That one needs the network, as the catalog's UI test does, and fails saying so: it never skips.
// The pointer is never the published one here: each test hands `latest` its own bytes for it.

import Foundation
import Testing

@testable import OOEKit

/// "OODOS\n", gzipped.
private let small = Data([0x1F, 0x8B, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0xFF, 0xF3, 0xF7, 0x77, 0xF1, 0x0F, 0xE6,
                          0x02, 0x00, 0x9C, 0x34, 0x9C, 0x8B, 0x06, 0x00, 0x00, 0x00])
private let smallImage = Data("OODOS\n".utf8)
private let url = URL(string: "https://assets.oneoffendeavors.com/oo-2/oodos/test/card.img.gz")!
private let wrong = String(repeating: "0", count: 64)

private func card(gzip: String = Catalog.sha256(small), image: String = Catalog.sha256(smallImage)) -> OO2Card {
    OO2Card(url: url, gzipSha256: gzip, imageSha256: image)
}

private func refusal(_ card: OO2Card, _ bytes: Data) -> String {
    do {
        _ = try card.check(bytes)
        return "accepted"
    } catch {
        return "\(error)"
    }
}

private func folder() throws -> URL {
    let f = FileManager.default.temporaryDirectory.appendingPathComponent("ooe-card-\(UUID().uuidString)")
    try FileManager.default.createDirectory(at: f, withIntermediateDirectories: true)
    return f
}

@Test func theCardsCheckTakesTheRightBytes() throws {
    #expect(try card().check(small) == smallImage)
    #expect(card().name == "card.img")
}

@Test func theCardsCheckRefusesAWrongGzipSumAWrongImageSumAndANonGzip() {
    #expect(refusal(card(gzip: wrong), small) == "what came isn't the card published: the gzip's sha256 doesn't match")
    #expect(refusal(card(image: wrong), small) == "what came isn't the card published: the image's sha256 doesn't match")
    // The image itself, its own sum right: not what is published, so refused before any sum.
    #expect(refusal(card(gzip: Catalog.sha256(smallImage)), smallImage) == "what came isn't a gzip file, so it isn't the card published")
}

@Test func aKeptCardIsUsedAsItIsAndAFailedFetchLeavesIt() async throws {
    let f = try folder()
    defer { try? FileManager.default.removeItem(at: f) }
    let c = card()
    let first = try await c.fetch(into: f) { _ in small }
    #expect(try Data(contentsOf: first) == smallImage)
    // The machine's changes are kept: the next open takes the file, with no fetch.
    try Data("CHANGED".utf8).write(to: first)
    let again = try await c.fetch(into: f) { _ in throw CatalogError("fetched though a card was kept") }
    #expect(again == first)
    #expect(try Data(contentsOf: again) == Data("CHANGED".utf8))
    // A fresh fetch that fails, offline or with the wrong bytes, leaves the kept card as it was.
    let offline: @Sendable (URL) async throws -> Data = { _ in throw URLError(.notConnectedToInternet) }
    let unzipped: @Sendable (URL) async throws -> Data = { _ in smallImage }
    for bad in [offline, unzipped] {
        await #expect(throws: CatalogError.self) { try await c.fetch(into: f, fresh: true, get: bad) }
        #expect(try Data(contentsOf: first) == Data("CHANGED".utf8))
    }
    _ = try await c.fetch(into: f, fresh: true) { _ in small }
    #expect(try Data(contentsOf: first) == smallImage)
}

/// A card of OODOS `version` for `kit`, published as `small`.
private func release(_ version: String, kit: String = "oo2/0.12") -> OO2Card {
    OO2Card(url: URL(string: "https://assets.oneoffendeavors.com/oo-2/oodos/\(version)/oodos2-\(version).img.gz")!,
            gzipSha256: Catalog.sha256(small), imageSha256: Catalog.sha256(smallImage), version: version, kit: kit)
}

private let pointerURL = URL(string: "https://assets.oneoffendeavors.com/oo-2/oodos/latest.json")!

/// `latest` for kit 0.12 with the app's own card 2.4, the pointer's bytes `pointer` (nil: offline) and the cards
/// published `published` (by URL; any other fetched is a failure).
private func latest(_ folder: URL, pointer: Data?, published: [OO2Card] = []) async throws -> OO2Card.Choice {
    let urls = Set(published.map(\.url))
    return try await OO2Card.latest(pointer: pointerURL, kit: "oo2/0.12", bundled: release("2.4"), folder: folder,
                                    readPointer: { _ in if let pointer { return pointer } else { throw URLError(.notConnectedToInternet) } },
                                    get: { url in if urls.contains(url) { return small } else { throw CatalogError("not published: \(url)") } })
}

@Test func thePointersCardIsANewFileAndTheCardsKeptStayAsTheyWere() async throws {
    let f = try folder()
    defer { try? FileManager.default.removeItem(at: f) }
    // 2.4 kept, with the machine's changes, and a card from before records were kept (the app's 2.2).
    let old = try release("2.4").keep(smallImage, in: f)
    try Data("CHANGED".utf8).write(to: old)
    let legacy = f.appendingPathComponent("oodos2-2.2.img")
    try Data("2.2".utf8).write(to: legacy)
    let new = release("2.5")
    let chosen = try await latest(f, pointer: new.json, published: [new])
    #expect(chosen.card == new && chosen.file == new.file(in: f))
    #expect(try Data(contentsOf: chosen.file) == smallImage)
    #expect(chosen.note == "OODOS 2.5 is new: the cards before it are kept in Cards/, as they were")
    #expect(try Data(contentsOf: old) == Data("CHANGED".utf8) && Data(contentsOf: legacy) == Data("2.2".utf8))
    // Next time it is the kept file, changes and all, with no fetch and nothing to say.
    try Data("2.5 CHANGED".utf8).write(to: chosen.file)
    let again = try await latest(f, pointer: new.json)
    #expect(again.file == chosen.file && again.note == nil)
    #expect(try Data(contentsOf: again.file) == Data("2.5 CHANGED".utf8))
}

@Test func offlineOrABadPointerTheNewestKeptForTheKitElseTheAppsOwn() async throws {
    let f = try folder()
    defer { try? FileManager.default.removeItem(at: f) }
    // None kept, offline: the app's own card, which can't be fetched either: no card, saying why.
    await #expect(throws: CatalogError.self) { try await latest(f, pointer: nil) }
    // None kept but an older app's card (no record), a pointer that isn't a card's: the app's own, fetched, saying
    // the old one is kept.
    let legacy = f.appendingPathComponent("oodos2-2.2.img")
    try Data("2.2".utf8).write(to: legacy)
    let first = try await latest(f, pointer: Data("{\"url\": 1}".utf8), published: [release("2.4")])
    #expect(first.card == release("2.4"))
    #expect(first.note == "OODOS 2.4 is new: the cards before it are kept in Cards/, as they were")
    #expect(try Data(contentsOf: legacy) == Data("2.2".utf8))
    // Kept: 2.4, 2.9, 2.10 and 2.3.1 for the kit, and 3.0 for another; offline, the newest for the kit.
    for v in ["2.9", "2.10", "2.3.1"] { try release(v).keep(smallImage, in: f) }
    try release("3.0", kit: "oo2/0.13").keep(smallImage, in: f)
    let chosen = try await latest(f, pointer: nil)
    #expect(chosen.card == release("2.10") && chosen.note == nil)
}

@Test func aPointerForAnotherKitLeavesTheNewestForTheAppsKitAndSaysSo() async throws {
    let f = try folder()
    defer { try? FileManager.default.removeItem(at: f) }
    try release("2.4").keep(smallImage, in: f)
    let other = release("3.0", kit: "oo2/0.13")
    let chosen = try await latest(f, pointer: other.json, published: [other])
    #expect(chosen.card == release("2.4"))
    #expect(chosen.note == "OODOS 3.0 needs kit oo2/0.13, which this app hasn't got: OODOS 2.4 runs")
    #expect(!FileManager.default.fileExists(atPath: other.file(in: f).path))
}

/// A card's JSON naming `version`, as the pointer's would.
private func cardJSON(version: String) -> Data {
    Data(#"{"url": "https://assets.oneoffendeavors.com/oo-2/oodos/card.img.gz", "gzipSha256": "\#(Catalog.sha256(small))", "imageSha256": "\#(Catalog.sha256(smallImage))", "version": "\#(version)", "kit": "oo2/0.14"}"#.utf8)
}

@Test func aBetasVersionIsReadAndGoesBeforeItsReleaseAndAfterTheOneBefore() throws {
    // The Mac app 1.6 beta's card: OODOS 2.14 beta build 90.
    let beta = try OO2Card.pointer(cardJSON(version: "2.14-beta-b90"))
    #expect(beta.version == "2.14-beta-b90" && beta.title == "OODOS 2.14-beta-b90")
    #expect(release("2.14-beta-b90").name == "oodos2-2.14-beta-b90.img" && release("2.14").name == "oodos2-2.14.img")
    #expect(beta.isNewer(than: release("2.13")) && !release("2.13").isNewer(than: beta))
    #expect(release("2.14").isNewer(than: beta) && !beta.isNewer(than: release("2.14")))
    #expect(release("2.14-beta-b100").isNewer(than: release("2.14-beta-b90")))
    #expect(release("2.14-rc1").isNewer(than: release("2.14-beta-b90")))
    #expect(!beta.isNewer(than: beta))
}

@Test func aVersionWithAMalformedLabelIsStillRefused() {
    for v in ["2.14-", "2.14-beta b90", "2.14_beta", "2.14-beta/b90", "-beta", "2.14-bêta", "beta"] {
        #expect(throws: CatalogError.self, "\(v)") { try OO2Card.parse(cardJSON(version: v)) }
    }
}

/// The app's own card: OneOffEmulator/oo2-card.json, as the bundle carries it.
let appCardJSON = repository.appendingPathComponent("apps/mac/OneOffEmulator/oo2-card.json")

@Test func theAppsCardAndTheWebsitesAreReadByTheOneParser() throws {
    let data = try Data(contentsOf: appCardJSON)
    let app = try OO2Card.pointer(data)
    // The parser's reading against the file's own fields, not a version typed again here.
    let json = try #require(try JSONSerialization.jsonObject(with: data) as? [String: Any])
    let link = try #require(json["url"] as? String)
    let url = try #require(URL(string: link))
    #expect(app.version == json["version"] as? String && app.kit == json["kit"] as? String)
    #expect(app.name + ".gz" == url.lastPathComponent && app.name == "oodos2-\(app.version ?? "").img")
    // The website's names no version or kit: a card, but not a pointer.
    let web = try Data(contentsOf: repository.appendingPathComponent("apps/web/ui/src/oo2-card.json"))
    #expect(try OO2Card.parse(web).url.scheme == "https")
    #expect(throws: CatalogError.self) { try OO2Card.pointer(web) }
}

@Test func theRealCardIsFetchedCheckedAndBootsTheOO2ToOODOSsPrompt() async throws {
    let c = try OO2Card.pointer(Data(contentsOf: appCardJSON))
    #expect(c.name == "oodos2-\(c.version ?? "").img")
    let f = try folder()
    defer { try? FileManager.default.removeItem(at: f) }
    let file: URL
    do {
        file = try await c.fetch(into: f)
    } catch {
        Issue.record("This test needs the network: the OODOS card couldn't be fetched from \(c.url): \(error)")
        return
    }
    let m = try openedOO2()
    try m.insertSd(Data(contentsOf: file), name: c.name)
    let said = run(m, until: "SYSTEM:/> ", frames: 1800)
    // OODOS's own wording of its version is OODOS's business: the card's two sha256 checks name the card.
    #expect(said.contains("OODOS") && said.contains("SYSTEM:/> "), "\(said)")
}
