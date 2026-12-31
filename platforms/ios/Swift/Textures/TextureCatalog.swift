// TextureCatalog.swift — the texture pack catalogue Android downloads from
// SPDX-License-Identifier: GPL-3.0+

import Foundation

struct TextureCreator: Equatable, Sendable {
    let name: String
    var page: URL?
    var avatar: URL?
    var tip: URL?
    var socials: URL?
}

struct TextureCatalogPack: Identifiable, Equatable, Sendable {
    let id: String
    let name: String
    let gameTitle: String
    let serials: [String]
    let authors: [String]
    let source: URL?
    let download: URL
    let bytes: Int64
    let unpackedBytes: Int64
    let sha256: String
    let isTarZstd: Bool
    var revision = 0
    var creators: [TextureCreator] = []
    var type: String?
    var completeness: String?
    var fileCount: Int?
    var description = ""

    var fileName: String { id + (isTarZstd ? ".tar.zst" : ".zip") }
    var lead: TextureCreator? { creators.first }
    var creatorText: String { creators.map(\.name).joined(separator: ", ") }
    var lowestSerial: String { serials.min() ?? "" }
}

enum TextureSort: CaseIterable, Sendable { case game, serial, creator }
enum TextureFilter: CaseIterable, Sendable { case all, mine, installed }
enum TextureInstallAction: Sendable { case download, installed, update }

struct TextureCreatorGroup: Identifiable, Sendable {
    // Empty for the packs that name no creator.
    let key: String
    let packs: [TextureCatalogPack]
    let avatar: URL?
    var id: String { key }
}

enum TextureCatalog {
    // Tried in order: our catalog, then the Backblaze bucket it is served from.
    static let sources = [
        "https://dl.ps2ktxpak.net/catalog.json",
        "https://f005.backblazeb2.com/file/armsx2-textures/catalog.json",
    ].compactMap { URL(string: $0) }

    // Caches, not Documents: it can be fetched again and must not go to iCloud.
    static var cacheFile: URL? {
        FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask).first?
            .appendingPathComponent("texture-catalog/catalog.json")
    }

    /// A cache younger than six hours wins. Otherwise the sources are tried in turn, and the cache
    /// is the stale fallback when every one of them fails.
    static func load(
        sources: [URL] = sources, cacheFile: URL? = cacheFile, now: Date = Date()
    ) async -> (packs: [TextureCatalogPack], stale: Bool)? {
        let cached = cacheFile.flatMap { try? Data(contentsOf: $0) }.flatMap(parse)
        let written = (try? cacheFile?.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate
        if let cached, let written, now.timeIntervalSince(written) < 6 * 3600 {
            return (cached, false)
        }
        for url in sources {
            guard let result = try? await URLSession.shared.data(from: url),
                  (result.1 as? HTTPURLResponse)?.statusCode ?? 200 == 200, result.0.count <= 8 << 20,
                  let packs = parse(result.0) else { continue }
            if let cacheFile {
                try? FileManager.default.createDirectory(
                    at: cacheFile.deletingLastPathComponent(), withIntermediateDirectories: true)
                try? result.0.write(to: cacheFile, options: .atomic)
            }
            return (packs, false)
        }
        return cached.map { ($0, true) }
    }

    // Android's rules: an unknown schema or nothing usable rejects the source, so the next mirror
    // gets its turn, while one bad entry only drops itself.
    static func parse(_ data: Data) -> [TextureCatalogPack]? {
        guard let root = try? JSONDecoder().decode(Root.self, from: data),
              let schema = root.schemaVersion, (1...2).contains(schema) else { return nil }
        var seen = Set<String>()
        let packs = (root.entries ?? []).compactMap { $0.value.flatMap { pack($0, schema: schema) } }
            .filter { seen.insert($0.id).inserted }
        return packs.isEmpty ? nil : packs
    }

    // Android's rule from bcb6ffd5c6: the game in context, else a copy the player owns, else the first listed.
    static func serial(for pack: TextureCatalogPack, context: String?, owned: Set<String>) -> String {
        pack.serials.first { $0 == context } ?? pack.serials.first { owned.contains($0) } ?? pack.serials[0]
    }

    static func normalizedSerial(_ raw: String) -> String? {
        let compact = raw.uppercased().filter { $0.isASCII && ($0.isLetter || $0.isNumber) }
        guard compact.count == 9, compact.prefix(4).allSatisfy(\.isLetter), compact.suffix(5).allSatisfy(\.isNumber) else {
            return nil
        }
        return "\(compact.prefix(4))-\(compact.suffix(5))"
    }

    static func matches(_ pack: TextureCatalogPack, query: String) -> Bool {
        let query = query.trimmingCharacters(in: .whitespaces).lowercased()
        return query.isEmpty || ([pack.name, pack.gameTitle, pack.creatorText] + pack.serials)
            .contains { $0.lowercased().contains(query) }
    }

    static func sorted(_ packs: [TextureCatalogPack], by sort: TextureSort) -> [TextureCatalogPack] {
        // Keys once per pack, not per comparison: this runs on every search keystroke.
        packs.map { p -> ([String], TextureCatalogPack) in
            let fields = [p.gameTitle, p.lowestSerial, p.name].map { $0.lowercased() }
            return (sort == .serial ? [fields[1], fields[0], fields[2]] : fields, p)
        }
        .sorted { $0.0.lexicographicallyPrecedes($1.0) }
        .map(\.1)
    }

    static func contextFirst(_ packs: [TextureCatalogPack], context: String?) -> [TextureCatalogPack] {
        guard let context else { return packs }
        return packs.filter { $0.serials.contains(context) } + packs.filter { !$0.serials.contains(context) }
    }

    /// Packs grouped by lead creator, the ones without a creator last. A group's picture is its first.
    static func creatorGroups(_ packs: [TextureCatalogPack]) -> [TextureCreatorGroup] {
        Dictionary(grouping: packs) { $0.lead?.name ?? "" }
            .map { key, packs in
                TextureCreatorGroup(key: key, packs: sorted(packs, by: .game),
                                    avatar: packs.lazy.compactMap { $0.lead?.avatar }.first)
            }
            .sorted { ($0.key.isEmpty ? 1 : 0, $0.key.lowercased()) < ($1.key.isEmpty ? 1 : 0, $1.key.lowercased()) }
    }

    static func creatorCount(_ packs: [TextureCatalogPack]) -> Int {
        Set(packs.compactMap { $0.lead?.name }).count
    }

    /// A random order of `count` items (SplitMix64) that the same seed always repeats.
    static func shuffleOrder(count: Int, seed: UInt64) -> [Int] {
        var state = seed
        var order = Array(0..<count)
        for i in stride(from: count - 1, to: 0, by: -1) {
            state &+= 0x9E37_79B9_7F4A_7C15
            var z = state
            z = (z ^ (z >> 30)) &* 0xBF58_476D_1CE4_E5B9
            z = (z ^ (z >> 27)) &* 0x94D0_49BB_1331_11EB
            order.swapAt(i, Int((z ^ (z >> 31)) % UInt64(i + 1)))
        }
        return order
    }

    /// The player's games by title, then the rest in an order that changes once a day, one cover per game.
    static func stripOrder(
        _ packs: [TextureCatalogPack], day: Int, isMine: (TextureCatalogPack) -> Bool
    ) -> [TextureCatalogPack] {
        let mine = packs.filter(isMine).enumerated()
            .sorted { ($0.element.gameTitle.lowercased(), $0.offset) < ($1.element.gameTitle.lowercased(), $1.offset) }
            .map(\.element)
        let rest = packs.filter { !isMine($0) }
        var seen = Set<String>()
        return (mine + shuffleOrder(count: rest.count, seed: UInt64(bitPattern: Int64(day))).map { rest[$0] })
            .filter { seen.insert($0.gameTitle.lowercased()).inserted }
    }

    static func columns(width: Double) -> Int {
        max(2, Int((width + 10) / 160))
    }

    /// Down goes to the cover below, or to the last cover where none is below. Up is nil from the top row.
    static func gridNeighbours(of index: Int, count: Int, columns: Int) -> (up: Int?, down: Int) {
        (index >= columns ? index - columns : nil, min(index + columns, count - 1))
    }

    /// A marker line reads `id revision sha256`. One with the id alone predates revisions and counts as current.
    static func installAction(_ pack: TextureCatalogPack, marker: String?) -> TextureInstallAction {
        guard let marker else { return .download }
        let fields = marker.split(separator: " ")
        guard pack.isTarZstd, fields.count >= 3, let revision = Int(fields[1]) else { return .installed }
        if pack.revision != revision { return pack.revision > revision ? .update : .installed }
        return fields[2].lowercased() == pack.sha256.lowercased() ? .installed : .update
    }

    static func sizeText(_ bytes: Int64) -> String {
        bytes < 1 << 30 ? "\(bytes >> 20) MB"
            : String(format: "%.1f GB", locale: Locale(identifier: "en_US"), Double(bytes) / Double(1 << 30))
    }

    /// Android's colour for a name: Java's String.hashCode picks the hue, then it darkens until white reads on it.
    static func nameColour(_ name: String) -> (red: Double, green: Double, blue: Double) {
        let hash = name.utf16.reduce(Int32(0)) { $0 &* 31 &+ Int32($1) }
        let hue = Double((Int(hash) % 360 + 360) % 360)
        let chroma = (1 - abs(2 * 0.47 - 1)) * 0.55
        let x = chroma * (1 - abs((hue / 60).truncatingRemainder(dividingBy: 2) - 1))
        let m = 0.47 - chroma / 2
        let sectors: [(Double, Double, Double)] = [
            (chroma, x, 0), (x, chroma, 0), (0, chroma, x), (0, x, chroma), (x, 0, chroma), (chroma, 0, x),
        ]
        var (r, g, b) = sectors[Int(hue / 60) % 6]
        (r, g, b) = (r + m, g + m, b + m)
        let linear = { (c: Double) in c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4) }
        for _ in 0..<8 where 0.2126 * linear(r) + 0.7152 * linear(g) + 0.0722 * linear(b) > 0.3 {
            (r, g, b) = (r * 0.88, g * 0.88, b * 0.88)
        }
        return (r, g, b)
    }

    /// "Panda_Venom" gives "PV", "Bl4ckH4nd" gives "BH", "mvp899" gives "M".
    static func initials(_ name: String) -> String {
        let parts = name.split { $0.isWhitespace || "_.|,-".contains($0) }
        guard let first = parts.first?.first else { return String("?") }
        let second = parts.count >= 2 ? parts[1].first : parts[0].dropFirst().first(where: \.isUppercase)
        return (String(first) + (second.map(String.init) ?? "")).uppercased()
    }

#if ARMSX2_APP_STORE
    private static func isPaymentSite(_ url: URL) -> Bool {
        let host = "." + (url.host()?.lowercased() ?? "")
        return [".patreon.com", ".ko-fi.com", ".paypal.com", ".paypal.me", ".cash.app", ".buymeacoffee.com"]
            .contains { host.hasSuffix($0) }
    }
#endif

    private static func pack(_ e: Entry, schema: Int) -> TextureCatalogPack? {
        let trimmed = { (s: String?) in s?.trimmingCharacters(in: .whitespaces) ?? "" }
        let https = { (s: String?) in URL(string: trimmed(s)).flatMap { $0.scheme == "https" ? $0 : nil } }
#if ARMSX2_APP_STORE
        // App Review wants payments to a creator to be in-app purchases.
        let link = { (s: String?) in https(s).flatMap { isPaymentSite($0) ? nil : $0 } }
#else
        let link = https
#endif
        let format = trimmed(e.format).isEmpty ? "zip" : trimmed(e.format).lowercased()
        let unpacked = e.decompressedSizeBytes ?? 0
        let digest = trimmed(e.sha256).lowercased()
        let serials = (e.serials ?? []).compactMap(normalizedSerial)
        let authors = (e.authors ?? []).map { trimmed($0) }.filter { !$0.isEmpty }

        // The id names the downloaded file and the install marker, so it has to be a plain name.
        let id = trimmed(e.id)
        let plain = id.allSatisfy { $0.isASCII && ($0.isLetter || $0.isNumber || "._-".contains($0)) }

        // Split archives need joining, which this build does not do yet; the B2 catalogue has none.
        guard !id.isEmpty, plain, !trimmed(e.name).isEmpty, e.parts == nil,
              let download = https(e.downloadUrl), https(e.sourceUrl) != nil,
              let bytes = e.sizeBytes, (1...(4 << 30)).contains(bytes),
              digest.count == 64, digest.allSatisfy(\.isHexDigit), !serials.isEmpty, !authors.isEmpty,
              schema == 1 ? format == "zip" : (format == "tar+zstd" && (1...(16 << 30)).contains(unpacked))
        else { return nil }

        // No creators list at all means the authors; an empty list means nobody is known.
        let creators = e.creators.map { $0.compactMap(\.value) }?.compactMap { c in
            trimmed(c.name).isEmpty ? nil : TextureCreator(
                name: trimmed(c.name), page: link(c.page?.value), avatar: https(c.avatar?.value),
                tip: https(c.tip?.value), socials: link(c.socials?.value))
        } ?? authors.map { TextureCreator(name: $0) }
        let optional = { (s: String?) in trimmed(s).isEmpty ? nil : trimmed(s) }

        return TextureCatalogPack(
            id: id, name: trimmed(e.name), gameTitle: trimmed(e.gameTitle), serials: serials,
            authors: authors, source: link(e.sourceUrl), download: download, bytes: bytes,
            unpackedBytes: schema == 1 ? 0 : unpacked, sha256: digest, isTarZstd: schema != 1,
            revision: e.archiveRevision ?? 0, creators: creators, type: optional(e.type),
            completeness: optional(e.completeness), fileCount: e.fileCount.flatMap { $0 > 0 ? $0 : nil },
            description: trimmed(e.description))
    }

    private struct Root: Decodable {
        let schemaVersion: Int?
        let entries: [Lenient<Entry>]?
    }

    private struct Entry: Decodable {
        let id, name, gameTitle, downloadUrl, sourceUrl, sha256, format: String?
        let type, completeness, description: String?
        let serials, authors: [String]?
        let sizeBytes, decompressedSizeBytes: Int64?
        let archiveRevision, fileCount: Int?
        let creators: [Lenient<CreatorEntry>]?
        let parts: [Ignored]?
    }

    // A link of the wrong shape drops only that link, not the creator.
    private struct CreatorEntry: Decodable {
        let name: String?
        let page, avatar, tip, socials: Lenient<String>?
    }

    private struct Ignored: Decodable {}

    private struct Lenient<T: Decodable>: Decodable {
        let value: T?
        init(from decoder: Decoder) throws { value = try? T(from: decoder) }
    }
}
