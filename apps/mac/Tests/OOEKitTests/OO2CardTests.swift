// OO2CardTests.swift — the OO-2's OODOS card as the app gets it (OOEKit's OO2Card, docs/plans/oo2-mac.md, M7): the
// check takes the right bytes and refuses a wrong gzip sum, a wrong image sum and a file that isn't gzip, each
// saying so; a kept card is used as it is, and a failed fetch leaves it; and the real card, fetched from the site
// by the app's own oo2-card.json, boots kit 0.11 to OODOS's prompt. That one needs the network, as the catalog's UI
// test does, and fails saying so: it never skips.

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

/// The app's own card: OneOffEmulator/oo2-card.json, as the bundle carries it.
let appCardJSON = repository.appendingPathComponent("apps/mac/OneOffEmulator/oo2-card.json")

@Test func theRealCardIsFetchedCheckedAndBootsTheOO2ToOODOSsPrompt() async throws {
    let c = try OO2Card.parse(Data(contentsOf: appCardJSON))
    #expect(c.name == "oodos2-2.2.img")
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
    #expect(said.contains("OODOS 2.2") && said.contains("SYSTEM:/> "), "\(said)")
}
