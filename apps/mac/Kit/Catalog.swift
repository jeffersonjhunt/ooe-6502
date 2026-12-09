// Catalog.swift — OOEKit: the disk catalog, as the web page reads it (apps/web/ui/src/ui/catalog.ts).
//
// The images live on the assets site, a folder each (sd/, disks/, roms/, sid/) with the index.json its Lambda
// writes: version 1, items[] (the file's name, size, sha256 and gzip flag, the metadata written beside it), and
// skipped[], which is ignored. An entry that can't be read is left out; a ROM's names its row (slot). Drafts
// list only where the page is tried out (staging, localhost), so never here. Nothing but plain HTTPS GETs of
// public files, with a generic User-Agent: the index, then the file.
//
// An item's bytes are checked against the index's sha256, then unzipped if they start with gzip's magic (as
// the cards are), as the page does.

import Compression
import CryptoKit
import Foundation

public enum CatalogFolder: String, CaseIterable, Sendable {
    case sd, disks, roms, sid
}

/// A row an item goes to: the SD card's slot, a Disk II drive, or one of Apple II mode's ROMs.
public enum CatalogSlot: String, Sendable {
    case sd, disk, bios, iieRom = "iie-rom", iieChars = "iie-chars", disk2Boot = "disk2-boot", disk2Seq = "disk2-seq", sid

    public var folder: CatalogFolder {
        switch self {
        case .sd: return .sd
        case .disk: return .disks
        case .sid: return .sid
        default: return .roms
        }
    }

    static let roms: Set<CatalogSlot> = [.bios, .iieRom, .iieChars, .disk2Boot, .disk2Seq]
}

public struct CatalogItem: Equatable, Identifiable, Sendable {
    public var file: String
    /// The file's own size, as served.
    public var size: Int
    public var gzip: Bool
    /// A gzipped file's size unzipped, if the index says.
    public var unzipped: Int?
    public var sha256: String
    public var title: String
    public var description: String
    public var details: [(String, String)]
    public var credit: String
    public var draft: Bool
    /// A ROM's row; nil outside roms/.
    public var slot: CatalogSlot?
    /// A disk or card that goes in write-protected.
    public var protect: Bool

    public var id: String { file }

    /// The name it goes in under: a gzipped file's without its .gz.
    public var slotName: String {
        gzip && file.lowercased().hasSuffix(".gz") ? String(file.dropLast(3)) : file
    }

    /// "220 KB → 32 MB" for a gzipped file whose unzipped size the index gives, else the file's.
    public var sizeText: String {
        unzipped.map { "\(Catalog.fileSize(size)) → \(Catalog.fileSize($0))" } ?? Catalog.fileSize(size)
    }

    public static func == (a: CatalogItem, b: CatalogItem) -> Bool {
        a.file == b.file && a.size == b.size && a.sha256 == b.sha256 && a.title == b.title && a.slot == b.slot
            && a.gzip == b.gzip && a.unzipped == b.unzipped && a.protect == b.protect && a.draft == b.draft
    }
}

public struct CatalogError: Error, Equatable, CustomStringConvertible {
    public let description: String
    public init(_ why: String) { description = why }
}

public enum Catalog {
    /// The site's catalogs, as the website builds the page (ooe-site's vendor-emulator.sh).
    public static let base = URL(string: "https://assets.oneoffendeavors.com/oo-1/catalogs/")!
    /// Who asks: a generic name, nothing of the person's.
    public static let userAgent = "OOE-Mac-Catalog/1"

    public static func indexURL(_ folder: CatalogFolder, base: URL = base) -> URL {
        base.appendingPathComponent(folder.rawValue).appendingPathComponent("index.json")
    }

    public static func fileURL(_ item: CatalogItem, in folder: CatalogFolder, base: URL = base) -> URL {
        base.appendingPathComponent(folder.rawValue).appendingPathComponent(item.file)
    }

    private static let sha256Pattern = #"^[0-9a-fA-F]{64}$"#
    /// A name in the folder: no path, no hidden file.
    private static let filePattern = #"^[^/\\.][^/\\]{0,254}$"#

    private static func text(_ v: Any?) -> String { (v as? String)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? "" }

    private static func count(_ v: Any?) -> Int? {
        guard let n = v as? NSNumber, CFGetTypeID(n) != CFBooleanGetTypeID() else { return nil }
        let d = n.doubleValue
        guard d >= 0, d == d.rounded(), d <= 9_007_199_254_740_991 else { return nil }
        return Int(d)
    }

    /// One entry of an index, or nil if it can't be used.
    static func item(_ raw: Any, in folder: CatalogFolder) -> CatalogItem? {
        guard let r = raw as? [String: Any] else { return nil }
        let file = r["file"] as? String ?? ""
        let sha = text(r["sha256"]).lowercased()
        let title = text(r["title"])
        guard file.range(of: filePattern, options: .regularExpression) != nil, file != "index.json",
              let size = count(r["size"]), sha.range(of: sha256Pattern, options: .regularExpression) != nil, !title.isEmpty
        else { return nil }
        var slot: CatalogSlot?
        if folder == .roms {
            guard let s = (r["slot"] as? String).flatMap(CatalogSlot.init(rawValue:)), CatalogSlot.roms.contains(s) else { return nil }
            slot = s
        }
        var details: [(String, String)] = []
        if let d = r["details"] as? [String: Any] {
            for k in d.keys.sorted() where !k.trimmingCharacters(in: .whitespaces).isEmpty && !text(d[k]).isEmpty {
                details.append((k.trimmingCharacters(in: .whitespaces), text(d[k])))
            }
        }
        let gzip = (r["gzip"] as? Bool) == true
        return CatalogItem(
            file: file, size: size, gzip: gzip, unzipped: gzip ? count(r["unzipped_size"]) : nil, sha256: sha, title: title,
            description: text(r["description"]), details: details, credit: text(r["credit"]),
            draft: (r["draft"] as? Bool) == true, slot: slot,
            protect: (r["protect"] as? Bool) == true && (folder == .sd || folder == .disks))
    }

    /// A folder's index.json: the entries that can be used (drafts only if `drafts`), or why it can't be read.
    public static func parseIndex(_ data: Data, folder: CatalogFolder, drafts: Bool = false) -> Result<[CatalogItem], CatalogError> {
        guard let json = try? JSONSerialization.jsonObject(with: data), let index = json as? [String: Any] else {
            return .failure(.init("not a catalog index"))
        }
        guard count(index["version"]) == 1 else { return .failure(.init("an index of version \(index["version"].map { "\($0)" } ?? "null"), not 1")) }
        guard let items = index["items"] as? [Any] else { return .failure(.init("an index with no items")) }
        return .success(items.compactMap { item($0, in: folder) }.filter { drafts || !$0.draft })
    }

    /// A row's entries among its folder's: a ROM's only on its own row.
    public static func items(_ items: [CatalogItem], for slot: CatalogSlot) -> [CatalogItem] {
        slot.folder == .roms ? items.filter { $0.slot == slot } : items
    }

    /// "16 KB", "232 KB", "32 MB", "1.4 MB", "256 bytes".
    public static func fileSize(_ n: Int) -> String {
        let mb = 1024 * 1024
        if n < 1024 { return "\(n) bytes" }
        if n < mb { return "\(Int((Double(n) / 1024).rounded())) KB" }
        return n % mb == 0 ? "\(n / mb) MB" : String(format: "%.1f MB", Double(n) / Double(mb))
    }

    public static func sha256(_ data: Data) -> String {
        SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
    }

    /// Downloaded bytes made the item's: checked against its sha256, then unzipped if they are gzip's.
    public static func finish(_ data: Data, for item: CatalogItem) throws -> Data {
        guard sha256(data) == item.sha256 else {
            throw CatalogError("the download is broken: its bytes don't match the catalog's checksum")
        }
        do {
            return try ungzip(data)
        } catch {
            throw CatalogError("a gzip file that couldn't be unzipped")
        }
    }

    /// The bytes unzipped if they start with gzip's magic ($1F $8B); else as they are. One member, as the
    /// catalog's are; its length checked against the trailer's.
    public static func ungzip(_ data: Data) throws -> Data {
        let b = [UInt8](data)
        guard b.count >= 2, b[0] == 0x1F, b[1] == 0x8B else { return data }
        guard b.count >= 18, b[2] == 8 else { throw CatalogError("not a deflated gzip file") }
        let flags = b[3]
        var at = 10
        if flags & 0x04 != 0 { // FEXTRA
            guard at + 2 <= b.count else { throw CatalogError("a cut gzip header") }
            at += 2 + Int(b[at]) | Int(b[at + 1]) << 8
        }
        for bit in [UInt8(0x08), 0x10] where flags & bit != 0 { // FNAME, FCOMMENT: zero-ended
            while at < b.count && b[at] != 0 { at += 1 }
            at += 1
        }
        if flags & 0x02 != 0 { at += 2 } // FHCRC
        guard at <= b.count - 8 else { throw CatalogError("a cut gzip file") }
        let t = b.count - 4
        let size = Int(b[t]) | Int(b[t + 1]) << 8 | Int(b[t + 2]) << 16 | Int(b[t + 3]) << 24
        let out = try inflate(Data(b[at..<(b.count - 8)]), expect: size)
        guard UInt32(truncatingIfNeeded: out.count) == UInt32(size) else { throw CatalogError("a gzip file of the wrong length") }
        return out
    }

    /// Raw DEFLATE (the Compression framework's ZLIB is raw DEFLATE), streamed.
    static func inflate(_ input: Data, expect: Int) throws -> Data {
        var out = Data()
        out.reserveCapacity(max(expect, input.count))
        let chunk = 1 << 20
        let filter = try OutputFilter(.decompress, using: .zlib) { piece in
            if let piece { out.append(piece) }
        }
        var at = 0
        while at < input.count {
            let end = min(at + chunk, input.count)
            try filter.write(input.subdata(in: at..<end))
            at = end
        }
        try filter.finalize()
        return out
    }

    /// GET `url` with the generic User-Agent; `progress` told the bytes so far and the total (0 if unknown); `timeout`
    /// the seconds to wait for the server between bytes (nil: URLSession's own, a minute).
    public static func fetch(_ url: URL, timeout: TimeInterval? = nil,
                             progress: (@Sendable (Int64, Int64) -> Void)? = nil) async throws -> Data {
        var request = URLRequest(url: url)
        if let timeout { request.timeoutInterval = timeout }
        request.setValue(userAgent, forHTTPHeaderField: "User-Agent")
        request.cachePolicy = .reloadIgnoringLocalCacheData
        let loader = Loader(progress)
        let session = URLSession(configuration: .ephemeral, delegate: loader, delegateQueue: nil)
        defer { session.finishTasksAndInvalidate() }
        return try await withTaskCancellationHandler {
            try await withCheckedThrowingContinuation { (done: CheckedContinuation<Data, Error>) in
                loader.done = done
                session.dataTask(with: request).resume()
            }
        } onCancel: {
            session.invalidateAndCancel()
        }
    }

    /// A data task's bytes gathered by its delegate, so they can be counted as they come.
    private final class Loader: NSObject, URLSessionDataDelegate, @unchecked Sendable {
        let told: (@Sendable (Int64, Int64) -> Void)?
        var done: CheckedContinuation<Data, Error>?
        private var data = Data()
        private var status = 200

        init(_ told: (@Sendable (Int64, Int64) -> Void)?) { self.told = told }

        func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive response: URLResponse,
                        completionHandler: @escaping (URLSession.ResponseDisposition) -> Void) {
            status = (response as? HTTPURLResponse)?.statusCode ?? 200
            if response.expectedContentLength > 0 { data.reserveCapacity(Int(response.expectedContentLength)) }
            completionHandler(.allow)
        }

        func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive piece: Data) {
            data.append(piece)
            told?(Int64(data.count), max(dataTask.countOfBytesExpectedToReceive, 0))
        }

        func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
            let done = self.done
            self.done = nil
            if let error {
                done?.resume(throwing: (error as? URLError)?.code == .cancelled ? CatalogError("the download was cancelled") : error)
            } else if status != 200 {
                done?.resume(throwing: CatalogError("the server answered \(status)"))
            } else {
                done?.resume(returning: data)
            }
        }
    }
}
