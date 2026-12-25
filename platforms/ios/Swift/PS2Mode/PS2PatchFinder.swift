// PS2PatchFinder.swift — a game's patches and cheats in the public collections, each one by itself
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation

/// One patch or cheat of a found file: its lines as they are in there, from its `[Name]` on.
struct PS2FoundPatch: Sendable, Identifiable {
    let name, summary, body, source: String
    let isCheat: Bool

    var id: String { "\(isCheat) \(key)" }
    /// The same cheat is spelled a little differently from one version's file to the next.
    fileprivate var key: String { name.split(whereSeparator: \.isWhitespace).joined(separator: " ").lowercased() }
}

/// Looks a game up by its serial and CRC. The collections that name their files in more than one way are
/// searched in GitHub's list of their files, kept for a week; one that could not be had is left alone for
/// a while, as GitHub answers 60 such questions an hour.
actor PS2PatchFinder {
    struct Collection: Sendable {
        let repository: String
        /// Only files in these count; all of them without.
        var folders: [String] = []
    }

    static let shared = PS2PatchFinder()
    static let cheats = [Collection(repository: "shadowninja826/pcsx2_pnach_cheats"), Collection(repository: "xs1l3n7x/pcsx2_cheats_collection")]
    /// 23,000 files, half of them copies of the other collections: its own are in these folders.
    static let large = Collection(repository: "XiGuanChi/PCSX2-CheatsDB", folders: ["cheats-v1/", "cheats-v2/", "cheats-v6/"])

    private static let largestFile = 2_000_000
    private static let keptFor: TimeInterval = 7 * 24 * 3600

    private var lists: [String: [String]] = [:]
    private var askAgain: [String: Date] = [:]

    /// What is at `addresses`, a source's name with each, then the usual collections' cheats.
    func find(serial: String, crc: String, at addresses: [(source: String, isCheat: Bool, url: URL)]) async -> [PS2FoundPatch] {
        var found: [PS2FoundPatch] = []
        for (source, isCheat, url) in addresses {
            guard !Task.isCancelled else { return [] }
            if let text = await text(at: url) { found += Self.entries(of: text, source: source, isCheat: isCheat, label: crc) }
        }
        for collection in Self.cheats { found += await cheats(in: collection, serial: serial, crc: crc) }
        return Self.unique(found)
    }

    func cheats(in collection: Collection, serial: String, crc: String) async -> [PS2FoundPatch] {
        var found: [PS2FoundPatch] = []
        for path in Self.matches(await files(of: collection), serial: serial, crc: crc) {
            guard !Task.isCancelled else { return [] }
            guard let url = Self.address(of: path, in: collection.repository), let text = await text(at: url) else { continue }
            found += Self.entries(of: text, source: collection.repository, isCheat: true, label: crc)
        }
        return Self.unique(found)
    }

    /// Whether a list could not be had, so that nothing found says little.
    func isUnreachable(_ collections: [Collection]) -> Bool {
        collections.contains { askAgain[$0.repository, default: .distantPast] > .now }
    }

    // MARK: What is where

    /// The files whose name has the game's CRC, or without any, those named by its serial, as
    /// "SLUS-20946_2C6BE434.pnach" or "2C6BE434 - Title SLUS-20946.pnach".
    static func matches(_ paths: [String], serial: String, crc: String) -> [String] {
        let crc = crc.uppercased(), serial = serial.uppercased()
        let names = paths.map { ($0, $0.split(separator: "/").last.map { $0.uppercased() } ?? "") }
        let exact = crc.isEmpty ? [] : names.filter { $0.1.contains(crc) }
        guard exact.isEmpty, !serial.isEmpty else { return exact.map(\.0) }
        return names.filter { $0.1.hasPrefix("\(serial)_") || $0.1.hasSuffix(" \(serial).PNACH") }.map(\.0)
    }

    /// A file's address, with whatever a title may hold ("#", "%") written so an address can.
    static func address(of path: String, in repository: String) -> URL? {
        let allowed = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~")
        let parts = path.split(separator: "/").compactMap { $0.addingPercentEncoding(withAllowedCharacters: allowed) }
        return URL(string: "https://raw.githubusercontent.com/\(repository)/main/\(parts.joined(separator: "/"))")
    }

    /// A file's patches one by one; lines before the first name become one called `label`.
    static func entries(of text: String, source: String, isCheat: Bool, label: String) -> [PS2FoundPatch] {
        let plain = text.replacingOccurrences(of: "\r\n", with: "\n").replacingOccurrences(of: "\r", with: "\n")
        let named = PnachParser.wrappingLegacyPatches(plain, header: label)
        guard case .valid(let parsed) = PnachParser.parse(named) else { return [] }
        let lines = named.components(separatedBy: "\n")
        return zip(parsed, PnachParser.blocks(named).filter(\.hasPatch)).compactMap { entry, block in
            guard !entry.isLegacy else { return nil }
            let body = lines[block.startLine..<block.endLine].joined(separator: "\n").trimmingCharacters(in: .whitespacesAndNewlines)
            return PS2FoundPatch(name: entry.name, summary: entry.summary, body: body, source: source, isCheat: isCheat)
        }
    }

    /// Each once: the first of a name is kept.
    static func unique(_ found: [PS2FoundPatch]) -> [PS2FoundPatch] {
        var seen: Set<String> = []
        return found.filter { seen.insert($0.id).inserted }
    }

    // MARK: Asking

    private func text(at url: URL) async -> String? {
        guard let (data, answer) = try? await URLSession.shared.data(for: URLRequest(url: url, timeoutInterval: 15)),
              (answer as? HTTPURLResponse)?.statusCode == 200, data.count <= Self.largestFile else { return nil }
        return String(data: data, encoding: .utf8) ?? String(data: data, encoding: .isoLatin1)
    }

    private func files(of collection: Collection) async -> [String] {
        let name = collection.repository
        let all: [String]
        if let known = lists[name] ?? kept(name) {
            all = known
        } else {
            guard askAgain[name, default: .distantPast] <= .now, let asked = await ask(name) else { return [] }
            all = asked
            keep(asked, name)
        }
        lists[name] = all
        return collection.folders.isEmpty ? all : all.filter { path in collection.folders.contains { path.hasPrefix($0) } }
    }

    private struct Tree: Decodable {
        struct File: Decodable { let path: String }
        let tree: [File]
    }

    private func ask(_ repository: String) async -> [String]? {
        guard let url = URL(string: "https://api.github.com/repos/\(repository)/git/trees/main?recursive=1") else { return nil }
        let answer = try? await URLSession.shared.data(for: URLRequest(url: url, timeoutInterval: 60))
        let status = (answer?.1 as? HTTPURLResponse)?.statusCode
        if status == 200, let data = answer?.0, let list = try? JSONDecoder().decode(Tree.self, from: data) {
            return list.tree.map(\.path).filter { $0.lowercased().hasSuffix(".pnach") }
        }
        guard !Task.isCancelled else { return nil }
        // Over the hour's allowance, asking sooner cannot succeed.
        askAgain[repository] = .now + (status == 403 || status == 429 ? 3600 : 300)
        return nil
    }

    private static func file(_ repository: String) -> URL {
        URL.cachesDirectory.appendingPathComponent("ps2-patch-lists", isDirectory: true)
            .appendingPathComponent(repository.replacingOccurrences(of: "/", with: "_")).appendingPathExtension("txt")
    }

    private func kept(_ repository: String) -> [String]? {
        let file = Self.file(repository)
        guard let made = try? FileManager.default.attributesOfItem(atPath: file.path)[.modificationDate] as? Date,
              -made.timeIntervalSinceNow < Self.keptFor, let text = try? String(contentsOf: file, encoding: .utf8) else { return nil }
        return text.isEmpty ? nil : text.components(separatedBy: "\n")
    }

    private func keep(_ paths: [String], _ repository: String) {
        let file = Self.file(repository)
        try? FileManager.default.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
        try? paths.joined(separator: "\n").write(to: file, atomically: true, encoding: .utf8)
    }
}
#endif
