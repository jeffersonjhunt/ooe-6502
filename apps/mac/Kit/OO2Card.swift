// OO2Card.swift — OOEKit: the OO-2's OODOS card, as the app's oo2-card.json names it (docs/plans/oo2-mac.md, M7).
//
// The card is published on the assets site as a gzipped image, and the JSON pins it: its URL and two sha256s, the
// gzip's and the image's, in the shape of the website's own (apps/web/ui/src/oo2-card.json; the two name different
// cards while the website stays on its kit). It is fetched with Catalog's plain HTTPS GET (a generic User-Agent,
// nothing of the person's) and checked as the web page's fetchPublishedCard (ui/sd-bar.ts) checks it: the gzip's sum
// before anything is unzipped, then the image's. Anything else is refused, saying why: bytes that aren't gzip
// (the published file is), a sum that doesn't match, a gzip that won't unzip.
//
// The card is kept as a file, in the folder the app gives (its support folder's Cards/, where the catalog's cards
// go), so it goes in as any card's file does and its changes are written back to it (SdFile). Once it is there it
// is used as it is, changes and all, with no fetch; `fresh` fetches it again and writes it over the old one, only
// once the new one has passed both checks.

import Foundation

public struct OO2Card: Equatable, Sendable {
    public var url: URL
    public var gzipSha256: String
    public var imageSha256: String

    public init(url: URL, gzipSha256: String, imageSha256: String) {
        self.url = url
        self.gzipSha256 = gzipSha256.lowercased()
        self.imageSha256 = imageSha256.lowercased()
    }

    /// Its name in the slot and in the folder: the published file's, without its .gz ("oodos2-2.1.img").
    public var name: String {
        let file = url.lastPathComponent
        return file.lowercased().hasSuffix(".gz") ? String(file.dropLast(3)) : file
    }

    /// The JSON's card: `url` (https, a .gz), `gzipSha256` and `imageSha256`.
    public static func parse(_ json: Data) throws -> OO2Card {
        guard let o = (try? JSONSerialization.jsonObject(with: json)) as? [String: Any],
              let u = o["url"] as? String, let url = URL(string: u), url.scheme == "https", u.lowercased().hasSuffix(".gz"),
              let gz = o["gzipSha256"] as? String, let img = o["imageSha256"] as? String,
              [gz, img].allSatisfy({ $0.range(of: #"^[0-9a-fA-F]{64}$"#, options: .regularExpression) != nil })
        else { throw CatalogError("the app's oo2-card.json isn't a card's url and two sha256s") }
        return OO2Card(url: url, gzipSha256: gz, imageSha256: img)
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

    /// Where it is kept in `folder`.
    public func file(in folder: URL) -> URL { folder.appendingPathComponent(name) }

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

    /// The image written to its file in `folder` (made if need be), over what was there.
    @discardableResult
    public func keep(_ image: Data, in folder: URL) throws -> URL {
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let file = file(in: folder)
        try image.write(to: file, options: .atomic)
        return file
    }

    /// The card's file in `folder`: the one there already (with its changes), or, if there is none or `fresh`,
    /// downloaded, checked and kept there. A fetch or a check that fails throws, and leaves what was there.
    public func fetch(into folder: URL, fresh: Bool = false,
                      get: @Sendable (URL) async throws -> Data = { try await Catalog.fetch($0) }) async throws -> URL {
        let file = file(in: folder)
        if !fresh && FileManager.default.fileExists(atPath: file.path) { return file }
        return try keep(try await download(get: get), in: folder)
    }
}
