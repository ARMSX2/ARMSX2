// TexturePackLibrary.swift — installed replacement texture packs
// SPDX-License-Identifier: GPL-3.0+

import Foundation

struct TexturePack: Identifiable, Equatable, Sendable {
    let serial: String
    let folder: URL
    let bytes: Int64
    let catalogIDs: [String]

    var id: String { serial }
}

enum TexturePackLibrary {
    static func installed(in root: URL) -> [TexturePack] {
        let fileManager = FileManager.default
        let serialFolders = (try? fileManager.contentsOfDirectory(
            at: root, includingPropertiesForKeys: nil, options: [.skipsHiddenFiles])) ?? []
        return serialFolders.compactMap { serialFolder in
            let folder = serialFolder.appendingPathComponent("replacements", isDirectory: true)
            var isDirectory: ObjCBool = false
            guard fileManager.fileExists(atPath: folder.path, isDirectory: &isDirectory), isDirectory.boolValue else {
                return nil
            }
            return TexturePack(serial: serialFolder.lastPathComponent, folder: folder, bytes: size(of: folder),
                               catalogIDs: markedLines(in: folder).map(packID))
        }
    }

    // Dumps live next to the pack, so the serial folder only goes once nothing else is in it.
    static func remove(_ folder: URL) throws {
        let fileManager = FileManager.default
        try fileManager.removeItem(at: folder)
        let serialFolder = folder.deletingLastPathComponent()
        if (try? fileManager.contentsOfDirectory(atPath: serialFolder.path))?.isEmpty == true {
            try? fileManager.removeItem(at: serialFolder)
        }
    }

    // A game keeps one merged folder, so uninstalling a pack takes everything else in it too.
    static func folders(holding id: String, in root: URL) -> (folders: [URL], shared: Bool) {
        let serialFolders = (try? FileManager.default.contentsOfDirectory(
            at: root, includingPropertiesForKeys: nil, options: [.skipsHiddenFiles])) ?? []
        let folders = serialFolders.map { $0.appendingPathComponent("replacements", isDirectory: true) }
            .filter { markedLines(in: $0).contains { packID($0) == id } }
        let shared = folders.contains { folder in
            markedLines(in: folder).contains { packID($0) != id }
                || FileManager.default.fileExists(atPath: folder.appendingPathComponent(importMarker).path)
        }
        return (folders, shared)
    }

    static func catalogMarks(in root: URL) -> [String: String] {
        let serialFolders = (try? FileManager.default.contentsOfDirectory(
            at: root, includingPropertiesForKeys: nil, options: [.skipsHiddenFiles])) ?? []
        let lines = serialFolders.flatMap { markedLines(in: $0.appendingPathComponent("replacements", isDirectory: true)) }
        return Dictionary(lines.map { (packID($0), $0) }) { revision(of: $0) >= revision(of: $1) ? $0 : $1 }
    }

    // Catalog packs can be downloaded again, so they stay out of iCloud backup. An import can't, and
    // a folder that ever took one stays in backup, whichever came first.
    static func markCatalogPack(_ id: String, revision: Int, sha256: String, in folder: URL) throws {
        try (markedLines(in: folder).filter { packID($0) != id } + ["\(id) \(revision) \(sha256)"]).sorted()
            .joined(separator: "\n")
            .write(to: folder.appendingPathComponent(catalogMarker), atomically: true, encoding: .utf8)
        try setExcludedFromBackup(!FileManager.default.fileExists(atPath: folder.appendingPathComponent(importMarker).path), folder)
    }

    static func markImport(in folder: URL) throws {
        try Data().write(to: folder.appendingPathComponent(importMarker))
        try setExcludedFromBackup(false, folder)
    }

    private static func setExcludedFromBackup(_ excluded: Bool, _ folder: URL) throws {
        var values = URLResourceValues()
        values.isExcludedFromBackup = excluded
        var folder = folder
        try folder.setResourceValues(values)
    }

    static func sweepStaging(in root: URL) {
        let leftovers = (try? FileManager.default.contentsOfDirectory(at: root, includingPropertiesForKeys: nil)) ?? []
        for url in leftovers where url.lastPathComponent.hasPrefix(".import-") {
            try? FileManager.default.removeItem(at: url)
        }
    }

    // GameLibrarySnapshot persists this cache; reading it names packs without opening any disc.
    static func titlesBySerial() -> [String: String] {
        struct Entry: Decodable { let metadata: [String: String] }
        guard let data = try? Data(contentsOf: URL.applicationSupportDirectory.appendingPathComponent("LibraryMetadataCache.json")),
              let entries = try? JSONDecoder().decode([String: Entry].self, from: data) else {
            return [:]
        }
        var titles: [String: String] = [:]
        for entry in entries.values {
            if let serial = entry.metadata["serial"], let title = entry.metadata["title"], !serial.isEmpty, !title.isEmpty {
                titles[serial.uppercased()] = title
            }
        }
        return titles
    }

    private static let catalogMarker = ".armsx2-catalog"
    private static let importMarker = ".armsx2-import"

    private static func markedLines(in folder: URL) -> [String] {
        let text = (try? String(contentsOf: folder.appendingPathComponent(catalogMarker), encoding: .utf8)) ?? ""
        return text.split(separator: "\n").map(String.init)
    }

    private static func packID(_ line: String) -> String {
        String(line.prefix { $0 != " " })
    }

    // A multi-region pack can sit in two serial folders; the newer copy wins, and a bare id counts as current.
    private static func revision(of line: String) -> Int {
        let fields = line.split(separator: " ")
        return fields.count >= 3 ? Int(fields[1]) ?? .max : .max
    }

    private static func size(of folder: URL) -> Int64 {
        let keys: Set<URLResourceKey> = [.isRegularFileKey, .totalFileAllocatedSizeKey]
        guard let enumerator = FileManager.default.enumerator(at: folder, includingPropertiesForKeys: Array(keys)) else {
            return 0
        }
        var total: Int64 = 0
        for case let url as URL in enumerator {
            let values = try? url.resourceValues(forKeys: keys)
            if values?.isRegularFile == true {
                total += Int64(values?.totalFileAllocatedSize ?? 0)
            }
        }
        return total
    }
}
