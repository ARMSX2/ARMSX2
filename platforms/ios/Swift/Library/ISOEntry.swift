// ISOEntry.swift — A library game entry, its region flag and file type label
// SPDX-License-Identifier: GPL-3.0+

import Foundation

/// Region-string to flag emoji mapping, shared by library cards and the game
/// info detail view. Returns an empty string for unknown regions so callers can
/// omit the flag without rendering a broken placeholder.
enum RegionFlag {
    static func emoji(for region: String?) -> String {
        guard let region, !region.isEmpty else { return "" }
        let value = region.lowercased()
        if value.contains("japan") || value.contains("ntsc-j") {
            return "🇯🇵"
        }
        if value.contains("usa") || value.contains("america") || value.contains("ntsc-u") {
            return "🇺🇸"
        }
        if value.contains("europe") || value.contains("pal") {
            return "🇪🇺"
        }
        if value.contains("korea") || value.contains("ntsc-k") {
            return "🇰🇷"
        }
        if value.contains("china") || value.contains("ntsc-c") {
            return "🇨🇳"
        }
        if value.contains("hong kong") || value.contains("ntsc-hk") {
            return "🇭🇰"
        }
        if value.contains("australia") {
            return "🇦🇺"
        }
        return ""
    }
}

extension String {
    /// A line of a wrapped title doesn't start with its dash.
    var keepingDashes: String { replacingOccurrences(of: " - ", with: "\u{00A0}- ") }
}

struct ISOEntry: Identifiable, Equatable, Sendable {
    var id: String { bootPath ?? fileURL?.path ?? name }
    let name: String
    let fileURL: URL?
    let bootPath: String?
    let coverURL: URL?
    let coverSignature: String?
    let metadata: [ARMSX2GameLibraryKey: String]
    let size: UInt64
    var isFavorite: Bool
    var isExternal: Bool = false
    var sourceName: String? = nil
    let hasOwnSettings: Bool
    /// Boot names. A playlist has several, any other game its own.
    let discs: [String]
    let displayName: String
    let sizeLabel: String
    let regionFlag: String?
    let normalizedIdentifiers: Set<String>

    init(
        name: String,
        fileURL: URL?,
        bootPath: String?,
        coverURL: URL?,
        coverSignature: String?,
        metadata: [ARMSX2GameLibraryKey: String],
        size: UInt64,
        isFavorite: Bool,
        isExternal: Bool = false,
        sourceName: String? = nil,
        hasOwnSettings: Bool = false,
        discs: [String] = [],
        displayName: String
    ) {
        self.name = name
        self.fileURL = fileURL
        self.bootPath = bootPath
        self.coverURL = coverURL
        self.coverSignature = coverSignature
        self.metadata = metadata
        self.size = size
        self.isFavorite = isFavorite
        self.isExternal = isExternal
        self.sourceName = sourceName
        self.hasOwnSettings = hasOwnSettings
        self.discs = discs
        self.displayName = displayName

        let gigabytes = Double(size) / 1_073_741_824
        if gigabytes >= 1 {
            sizeLabel = String(format: "%.1f GB", gigabytes)
        } else {
            sizeLabel = String(
                format: "%.0f MB",
                Double(size) / 1_048_576
            )
        }

        let region = metadata[.region]?
            .trimmingCharacters(in: .whitespacesAndNewlines)
        let flag = RegionFlag.emoji(for: region)
        regionFlag = flag.isEmpty ? nil : flag

        let identifierCandidates: [String?] = [
            bootPath ?? fileURL?.path ?? name,
            name,
            fileURL?.path,
        ]
        let identifiers: [String] = identifierCandidates.compactMap { $0 } + discs
        normalizedIdentifiers = identifiers.reduce(into: Set<String>()) {
            result, identifier in
            result.formUnion(Self.normalizedIdentifierKeys(for: identifier))
        }
    }

    var bootName: String {
        isExternal ? (bootPath ?? fileURL?.path ?? name) : name
    }

    var isELF: Bool {
        (bootPath ?? fileURL?.path ?? name).lowercased().hasSuffix(".elf")
    }

    var coverInfo: CoverGameInfo {
        CoverGameInfo(name: name, fileURL: fileURL, metadata: metadata, hasCover: coverURL != nil)
    }

    static func libraryKey(_ bootName: String, isExternal: Bool) -> String {
        (isExternal ? "external:" : "local:") + bootName
    }

    /// The folder of the app has an ID in its path that changes with every update.
    static func libraryKey(forPath path: String, documents: String) -> String {
        let id = "[0-9A-F]{8}(-[0-9A-F]{4}){3}-[0-9A-F]{12}"
        let inside = path.replacingOccurrences(of: id, with: "", options: .regularExpression)
        let prefix = documents.replacingOccurrences(of: id, with: "", options: .regularExpression) + "/"
        guard inside.hasPrefix(prefix) else { return libraryKey(path, isExternal: true) }
        let name = String(inside.dropFirst(prefix.count))
        return libraryKey(name.hasPrefix("iso/") ? String(name.dropFirst(4)) : name, isExternal: false)
    }

    /// Japanese, Korean or Chinese.
    static func isEastAsian(_ title: String) -> Bool {
        title.unicodeScalars.contains { $0.value >= 0x3040 }
    }

    /// The database's name for a disc. An East Asian one is shown only to those who read it, others get the English one.
    static func databaseName(_ metadata: [ARMSX2GameLibraryKey: String], fileName: String, homeRegion: String?) -> String? {
        let native = metadata[.title] ?? ""
        let title = isEastAsian(native) && metadata[.region] != homeRegion ? metadata[.englishTitle] ?? "" : native
        guard !title.isEmpty else { return nil }
        let name = (fileName as NSString).lastPathComponent
        // A playlist is all the discs.
        if name.lowercased().hasSuffix(".m3u") {
            return title.replacingOccurrences(of: "(?i) ?\\[disc [0-9][^\\]]*\\]", with: "", options: .regularExpression)
        }
        // Most, but not all, discs of a set have their number in the database.
        let disc = "(?i)(?<![a-z])(dis[ck]|ディスク|디스크)[ _-]?[0-9]+"
        guard title.range(of: disc, options: .regularExpression) == nil,
              let number = name.range(of: disc, options: .regularExpression) else { return title }
        return "\(title) (Disc \(name[number].filter(\.isNumber)))"
    }

    /// Every word has to be in the name, the file name, the disc's own title or its serial.
    func matches(_ text: String) -> Bool {
        let names = [displayName, name, metadata[.title], metadata[.englishTitle], metadata[.serial]].compactMap(\.self).joined(separator: "\n")
        return text.split(whereSeparator: \.isWhitespace).allSatisfy { names.localizedStandardContains($0) }
    }

    static func normalizedIdentifierKeys(
        for value: String
    ) -> Set<String> {
        let normalized = (value.removingPercentEncoding ?? value)
            .replacingOccurrences(of: "\\", with: "/")
            .lowercased()
        return normalized.isEmpty ? [] : [normalized]
    }
}

extension String {
    var pathExtensionLabel: String {
        let ext = (self as NSString).pathExtension.uppercased()
        return ext.isEmpty ? "FILE" : ext
    }
}
