// CoverStore.swift - Local game cover lookup/import for the iOS game library
// SPDX-License-Identifier: GPL-3.0+

import Foundation
import ImageIO
import PhotosUI
import SwiftUI
import UniformTypeIdentifiers

struct CoverGameInfo: Sendable {
    let name: String
    let fileURL: URL?
    let metadata: [ARMSX2GameLibraryKey: String]
    let hasCover: Bool
}

/// Immutable filename index used by one Game Library refresh. Each cover
/// directory is enumerated once, regardless of the number of games.
struct CoverLibraryLookupIndex {
    fileprivate let managedDirectories: [URL]
    fileprivate let fallbackDirectories: [URL]
    fileprivate let filesByDirectory: [String: [String: URL]]
}

struct CoverDownloadSummary: Sendable {
    let downloaded: Int
}

@MainActor
@Observable
final class CoverStore {
    static let shared = CoverStore()

    static let defaultCoverURLTemplate = "https://raw.githubusercontent.com/xlenore/ps2-covers/main/covers/default/${serial}.jpg"

    nonisolated static let imageExtensions: [String] = ["jpg", "jpeg", "png", "webp", "heic", "heif"]
    static let coverContentTypes: [UTType] = {
        var types: [UTType] = [.item, .data, .content, .image]
        for ext in imageExtensions {
            if let type = UTType(filenameExtension: ext), !types.contains(type) {
                types.append(type)
            }
        }
        return types
    }()

    private let fileManager = FileManager.default

    var lastCoverMessage: String?
    var showCoverAlert = false
    var coverURLTemplate: String {
        get {
            let stored = UserDefaults.standard.string(forKey: "ARMSX2iOSCoverURLTemplate")
            return stored?.isEmpty == false ? stored! : Self.defaultCoverURLTemplate
        }
        set {
            UserDefaults.standard.set(newValue.trimmingCharacters(in: .whitespacesAndNewlines), forKey: "ARMSX2iOSCoverURLTemplate")
        }
    }
    var isDownloadingCovers = false
    /// Only while the player's own download of several covers runs.
    private(set) var downloadProgress: (done: Int, total: Int)?

    private init() {}

    /// True when the photo became the game's cover, so the caller reloads the library.
    func importCoverPhoto(_ photoItem: PhotosPickerItem, forGameNamed gameName: String) async -> Bool {
        do {
            guard let data = try await photoItem.loadTransferable(type: Data.self) else {
                lastCoverMessage = SettingsStore.shared.localized("This picture could not be opened.")
                showCoverAlert = true
                return false
            }
            importCoverData(data, forGameNamed: gameName)
            return true
        } catch {
            lastCoverMessage = SettingsStore.shared.localized("The cover could not be saved.") + "\n" + error.localizedDescription
            showCoverAlert = true
            return false
        }
    }

    /// True when the library has games whose missing covers should download now.
    func saveCoverURLTemplate(_ draft: String, libraryIsEmpty: Bool) -> Bool {
        coverURLTemplate = draft
        guard libraryIsEmpty else { return true }
        lastCoverMessage = SettingsStore.shared.localized("Cover Source saved.")
        showCoverAlert = true
        return false
    }

    func resetCoverURLTemplate() {
        coverURLTemplate = Self.defaultCoverURLTemplate
        lastCoverMessage = SettingsStore.shared.localized("Cover Source is back to the default.")
        showCoverAlert = true
    }

    nonisolated var primaryCoverDirectory: URL {
        let docs = URL.documentsDirectory
        let dir = docs.appendingPathComponent("armsx2_covers", isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir
    }

    func coverURL(forGameName gameName: String, gamePath: URL?, metadata: [ARMSX2GameLibraryKey: String]) -> URL? {
        let candidates = coverCandidates(forGameName: gameName, gamePath: gamePath, metadata: metadata)
        for dir in coverSearchDirectories(gamePath: gamePath) {
            if let url = findCover(in: dir, matching: candidates(dir)) {
                return url
            }
        }
        return nil
    }

    /// Lists the folder of every game, so off the main thread: an external drive can sleep.
    nonisolated func makeLibraryCoverLookupIndex(gamePaths: [URL]) -> CoverLibraryLookupIndex {
        let managedDirectories = managedCoverDirectories()
        let docs = URL.documentsDirectory
        let iso = URL(fileURLWithPath: ARMSX2Bridge.isoDirectory(), isDirectory: true)
        let fallbackDirectories = uniqueURLs([iso, docs])
        let gameDirectories = gamePaths.map { $0.deletingLastPathComponent() }
        let directories = uniqueURLs(
            managedDirectories + gameDirectories + fallbackDirectories
        )

        var filesByDirectory: [String: [String: URL]] = [:]
        filesByDirectory.reserveCapacity(directories.count)
        for directory in directories {
            filesByDirectory[directory.standardizedFileURL.path] =
                coverFileLookup(in: directory)
        }

        return CoverLibraryLookupIndex(
            managedDirectories: managedDirectories,
            fallbackDirectories: fallbackDirectories,
            filesByDirectory: filesByDirectory
        )
    }

    func coverURL(
        forGameName gameName: String,
        gamePath: URL?,
        metadata: [ARMSX2GameLibraryKey: String],
        using index: CoverLibraryLookupIndex
    ) -> URL? {
        let candidates = coverCandidates(
            forGameName: gameName,
            gamePath: gamePath,
            metadata: metadata
        )
        var directories = index.managedDirectories
        if let gamePath {
            directories.append(gamePath.deletingLastPathComponent())
        }
        directories.append(contentsOf: index.fallbackDirectories)

        for directory in uniqueURLs(directories) {
            let key = directory.standardizedFileURL.path
            guard let lookup = index.filesByDirectory[key] else { continue }
            if let url = findCover(in: lookup, matching: candidates(directory)) {
                return url
            }
        }
        return nil
    }

    func downloadMissingCovers(for games: [CoverGameInfo], showResult: Bool = true, replaces: Bool = false) async -> CoverDownloadSummary {
        let template = coverURLTemplate.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !template.isEmpty else {
            if showResult {
                lastCoverMessage = SettingsStore.shared.localized("Enter a Cover Source first.")
                showCoverAlert = true
            } else {
                NSLog("[ARMSX2 iOS Covers] auto-download skipped: cover URL template is empty")
            }
            return CoverDownloadSummary(downloaded: 0)
        }

        guard !isDownloadingCovers else {
            if showResult {
                lastCoverMessage = SettingsStore.shared.localized("Covers are already being downloaded.")
                showCoverAlert = true
            } else {
                NSLog("[ARMSX2 iOS Covers] auto-download skipped: cover download already in progress")
            }
            return CoverDownloadSummary(downloaded: 0)
        }

        isDownloadingCovers = true
        defer {
            isDownloadingCovers = false
            downloadProgress = nil
        }

        var downloaded = 0
        var skipped = 0
        var failed = 0
        var attempted = Set<String>()

        for (index, game) in games.enumerated() {
            guard !Task.isCancelled else { break }
            if showResult, games.count > 1 { downloadProgress = (index, games.count) }
            let current = coverURL(forGameName: game.name, gamePath: game.fileURL, metadata: game.metadata)
            if !replaces, game.hasCover || current != nil {
                skipped += 1
                continue
            }

            let candidates = buildCoverCandidateURLs(forGameName: game.name, metadata: game.metadata, template: template)
                + libretroCoverURLs(forGameName: game.name, metadata: game.metadata)
            var didDownload = false
            for url in candidates where attempted.insert(url.absoluteString).inserted {
                guard !Task.isCancelled else { break }
                if await downloadCover(from: url, forGameName: game.name, metadata: game.metadata, replacing: current) {
                    downloaded += 1
                    didDownload = true
                    break
                }
            }
            if !didDownload {
                failed += 1
            }
        }

        if Task.isCancelled {
            return CoverDownloadSummary(downloaded: downloaded)
        }
        if showResult {
            let settings = SettingsStore.shared
            let summary = settings.localized(format: "Covers added: %d. Already there: %d. Not found: %d.", downloaded, skipped, failed)
            lastCoverMessage = games.count == 1 && downloaded == 1
                ? settings.localized("Cover added.")
                : failed > 0
                ? summary + "\n" + settings.localized("Check your internet connection and Cover Source, or use a picture of your own.")
                : summary
            showCoverAlert = true
        } else {
            NSLog("[ARMSX2 iOS Covers] auto-download finished downloaded=%d skipped=%d failed=%d", downloaded, skipped, failed)
        }
        return CoverDownloadSummary(downloaded: downloaded)
    }

    @discardableResult
    func importCoverURLs(_ urls: [URL], forGameNamed gameName: String? = nil) -> String {
        var imported: [String] = []
        var rejected: [String] = []
        var failed: [String] = []

        for (index, sourceURL) in urls.enumerated() {
            let accessing = sourceURL.startAccessingSecurityScopedResource()
            defer { if accessing { sourceURL.stopAccessingSecurityScopedResource() } }

            let ext = normalizedImageExtension(for: sourceURL)
            guard Self.imageExtensions.contains(ext),
                  let picture = CGImageSourceCreateWithURL(sourceURL as CFURL, nil), CGImageSourceGetCount(picture) > 0 else {
                rejected.append(sourceURL.lastPathComponent)
                continue
            }

            let baseName: String
            let replacedGame = urls.count == 1 ? gameName : nil
            if let gameName = replacedGame {
                baseName = preferredManagedCoverBaseName(forGameName: gameName)
            } else {
                let sourceBase = sourceURL.deletingPathExtension().lastPathComponent
                let fallback = sourceBase.isEmpty ? "cover_\(index + 1)" : sourceBase
                baseName = sanitizedCoverComponent(fallback)
            }

            let destination = primaryCoverDirectory.appendingPathComponent(baseName).appendingPathExtension(ext)
            do {
                try replaceCover(at: destination) {
                    try fileManager.copyItem(at: sourceURL, to: $0)
                } removingOld: {
                    if let replacedGame { removeManagedCovers(forGameNamed: replacedGame) }
                }
                imported.append(sourceURL.lastPathComponent)
                NSLog("[ARMSX2 iOS Covers] imported %@ -> %@", sourceURL.lastPathComponent, destination.path)
            } catch {
                failed.append("\(sourceURL.lastPathComponent): \(error.localizedDescription)")
                NSLog("[ARMSX2 iOS Covers] import failed %@ -> %@ error=%@", sourceURL.lastPathComponent, destination.path, error.localizedDescription)
            }
        }

        let settings = SettingsStore.shared
        var lines: [String] = []
        if !imported.isEmpty {
            lines.append(imported.count == 1 ? settings.localized("Cover added.") : settings.localized(format: "Covers added: %d", imported.count))
        }
        if !rejected.isEmpty {
            lines.append(settings.localized(format: "Not a picture: %@", rejected.joined(separator: ", ")))
        }
        if !failed.isEmpty {
            lines.append(failed.joined(separator: "\n"))
        }

        let message = lines.isEmpty ? settings.localized("No covers added.") : lines.joined(separator: "\n")
        lastCoverMessage = message
        showCoverAlert = true
        return message
    }

    @discardableResult
    func importCoverData(_ data: Data, forGameNamed gameName: String) -> String {
        guard let ext = imageExtension(for: data) else {
            let message = SettingsStore.shared.localized("This picture could not be opened.")
            lastCoverMessage = message
            showCoverAlert = true
            return message
        }

        let baseName = preferredManagedCoverBaseName(forGameName: gameName)
        let destination = primaryCoverDirectory.appendingPathComponent(baseName).appendingPathExtension(ext)
        let message: String
        do {
            try replaceCover(at: destination) {
                try data.write(to: $0)
            } removingOld: {
                removeManagedCovers(forGameNamed: gameName)
            }
            message = SettingsStore.shared.localized("Cover added.")
            NSLog("[ARMSX2 iOS Covers] imported photo -> %@", destination.path)
        } catch {
            message = SettingsStore.shared.localized("The cover could not be saved.") + "\n" + error.localizedDescription
            NSLog("[ARMSX2 iOS Covers] photo import failed -> %@ error=%@", destination.path, error.localizedDescription)
        }

        lastCoverMessage = message
        showCoverAlert = true
        return message
    }

    @discardableResult
    func removeManagedCovers(forGameNamed gameName: String) -> Int {
        let candidates = Set(coverBaseCandidates(forGameName: gameName, metadata: [:]).map { $0.lowercased() })
        var removed = 0

        for dir in managedCoverDirectories() {
            guard let files = try? fileManager.contentsOfDirectory(at: dir, includingPropertiesForKeys: [.isRegularFileKey], options: [.skipsHiddenFiles]) else {
                continue
            }
            for file in files {
                let ext = file.pathExtension.lowercased()
                guard Self.imageExtensions.contains(ext) else { continue }
                let base = file.deletingPathExtension().lastPathComponent.lowercased()
                guard candidates.contains(base) else { continue }
                do {
                    try fileManager.removeItem(at: file)
                    removed += 1
                } catch {
                    NSLog("[ARMSX2 iOS Covers] remove failed %@ error=%@", file.path, error.localizedDescription)
                }
            }
        }

        return removed
    }

    func displayName(forGameName gameName: String) -> String {
        URL(fileURLWithPath: gameName).deletingPathExtension().lastPathComponent
    }

    func buildCoverCandidateURLs(forGameName gameName: String, metadata: [ARMSX2GameLibraryKey: String], template: String? = nil) -> [URL] {
        let template = (template ?? coverURLTemplate).trimmingCharacters(in: .whitespacesAndNewlines)
        guard !template.isEmpty else { return [] }

        let fileBase = displayName(forGameName: gameName)
        let title = metadata[.title]?.trimmingCharacters(in: .whitespacesAndNewlines)
        let serial = metadata[.serial]?.trimmingCharacters(in: .whitespacesAndNewlines)
        var rawURLs: [String] = []

        if template.contains("${serial}") {
            var serialValues: [String] = []
            if let serial, !serial.isEmpty {
                serialValues.append(serial)
            }
            serialValues.append(contentsOf: serialCandidates(from: fileBase))
            serialValues.append(contentsOf: titleVariants(from: fileBase))
            for value in uniqueStrings(serialValues) {
                rawURLs.append(fillTemplate(template, serial: value, title: "", fileTitle: ""))
            }
        }

        if template.contains("${title}") {
            var titleValues = titleVariants(from: title?.isEmpty == false ? title! : fileBase)
            if title != fileBase {
                titleValues.append(contentsOf: titleVariants(from: fileBase))
            }
            for value in uniqueStrings(titleValues) {
                rawURLs.append(fillTemplate(template, serial: "", title: value, fileTitle: ""))
            }
        }

        if template.contains("${filetitle}") {
            for value in uniqueStrings(titleVariants(from: fileBase)) {
                rawURLs.append(fillTemplate(template, serial: "", title: "", fileTitle: value))
            }
        }

        return uniqueStrings(rawURLs)
            .filter { !$0.contains("${") }
            .compactMap(URL.init(string:))
    }

    /// libretro names a box "Title (Region).png", and has some that the serial-based source misses.
    private func libretroCoverURLs(forGameName gameName: String, metadata: [ARMSX2GameLibraryKey: String]) -> [URL] {
        var names = [displayName(forGameName: gameName)]
        if let title = metadata[.title], !title.isEmpty, let serial = metadata[.serial] {
            switch serial.prefix(4) {
            case "SLUS", "SCUS": names.append("\(title) (USA)")
            case "SLES", "SCES": names.append("\(title) (Europe)")
            case "SLPS", "SLPM", "SCPS": names.append("\(title) (Japan)")
            default: break
            }
        }
        return uniqueStrings(names).compactMap { name in
            let file = name.replacingOccurrences(of: "[&*/:`<>?\\\\|\"]", with: "_", options: .regularExpression)
            return URL(string: "https://raw.githubusercontent.com/libretro-thumbnails/Sony_-_PlayStation_2/master/Named_Boxarts/\(urlComponent(file)).png")
        }
    }

    nonisolated func managedCoverDirectories() -> [URL] {
        let docs = URL.documentsDirectory
        let primary = primaryCoverDirectory
        let legacy = docs.appendingPathComponent("covers", isDirectory: true)
        try? FileManager.default.createDirectory(at: legacy, withIntermediateDirectories: true)
        return uniqueURLs([primary, legacy])
    }

    private func coverSearchDirectories(gamePath: URL?) -> [URL] {
        let docs = URL.documentsDirectory
        let iso = URL(fileURLWithPath: ARMSX2Bridge.isoDirectory(), isDirectory: true)
        var dirs = managedCoverDirectories()
        if let gamePath {
            dirs.append(gamePath.deletingLastPathComponent())
        }
        dirs.append(iso)
        dirs.append(docs)
        return uniqueURLs(dirs)
    }

    private func findCover(in directory: URL, matching candidates: [String]) -> URL? {
        findCover(in: coverFileLookup(in: directory), matching: candidates)
    }

    nonisolated private func coverFileLookup(in directory: URL) -> [String: URL] {
        guard let files = try? FileManager.default.contentsOfDirectory(at: directory, includingPropertiesForKeys: [.isRegularFileKey], options: [.skipsHiddenFiles]) else {
            return [:]
        }

        var lookup: [String: URL] = [:]
        lookup.reserveCapacity(files.count)
        for file in files {
            let ext = file.pathExtension.lowercased()
            guard Self.imageExtensions.contains(ext) else { continue }
            if let values = try? file.resourceValues(forKeys: [.isRegularFileKey]), values.isRegularFile == false {
                continue
            }
            lookup[file.lastPathComponent.lowercased()] = file
        }
        return lookup
    }

    private func findCover(in lookup: [String: URL], matching candidates: [String]) -> URL? {
        for candidate in candidates {
            let lower = candidate.lowercased()
            for ext in Self.imageExtensions {
                if let file = lookup["\(lower).\(ext)"] {
                    return file
                }
            }
        }

        return nil
    }

    /// Two folders can both hold a "disc.iso", so their covers carry the folder's name. ELFs keep the plain name.
    private func goesByFolder(_ gameName: String) -> Bool {
        gameName.contains("/") && !gameName.lowercased().hasSuffix(".elf")
    }

    /// The names to look for in a directory. Beside the game its file name is enough.
    private func coverCandidates(
        forGameName gameName: String, gamePath: URL?, metadata: [ARMSX2GameLibraryKey: String]
    ) -> (URL) -> [String] {
        let candidates = coverBaseCandidates(forGameName: gameName, metadata: metadata)
        guard goesByFolder(gameName), let folder = gamePath?.deletingLastPathComponent() else { return { _ in candidates } }
        let besideGame = coverBaseCandidates(forGameName: displayName(forGameName: gameName), metadata: metadata)
        return { $0 == folder ? besideGame : candidates }
    }

    private func coverBaseCandidates(forGameName gameName: String, metadata: [ARMSX2GameLibraryKey: String]) -> [String] {
        if goesByFolder(gameName) {
            // A game that the database doesn't know has its file name for a title.
            let names = [metadata[.serial], metadata[.title]].compactMap(\.self).filter { $0 != displayName(forGameName: gameName) }
            return ([preferredManagedCoverBaseName(forGameName: gameName)] + names + names.map(sanitizedCoverComponent))
                .filter { !$0.isEmpty }
        }
        let fileName = URL(fileURLWithPath: gameName).lastPathComponent
        let stem = URL(fileURLWithPath: fileName).deletingPathExtension().lastPathComponent
        let nestedStem = nestedDiscStem(from: stem)
        var raw: [String] = [stem, fileName]

        if let serial = metadata[.serial], !serial.isEmpty {
            raw.append(serial)
        }
        if let title = metadata[.title], !title.isEmpty {
            raw.append(title)
        }
        if let nestedStem, nestedStem != stem {
            raw.append(nestedStem)
        }
        raw.append(contentsOf: titleVariants(from: stem))
        if let nestedStem {
            raw.append(contentsOf: titleVariants(from: nestedStem))
        }
        raw.append(contentsOf: serialCandidates(from: stem))
        if let nestedStem {
            raw.append(contentsOf: serialCandidates(from: nestedStem))
        }

        var result: [String] = []
        var seen = Set<String>()
        for item in raw {
            for candidate in [item, sanitizedCoverComponent(item)] {
                let trimmed = candidate.trimmingCharacters(in: .whitespacesAndNewlines)
                guard !trimmed.isEmpty else { continue }
                let key = trimmed.lowercased()
                if seen.insert(key).inserted {
                    result.append(trimmed)
                }
            }
        }
        return result
    }

    private func downloadCover(from remoteURL: URL, forGameName gameName: String, metadata: [ARMSX2GameLibraryKey: String], replacing old: URL?) async -> Bool {
        do {
            var request = URLRequest(url: remoteURL)
            request.timeoutInterval = 8
            request.cachePolicy = .reloadIgnoringLocalCacheData

            let (data, response) = try await URLSession.shared.data(for: request)
            // A login page also answers with 200.
            guard (response as? HTTPURLResponse)?.statusCode == 200, let ext = imageExtension(for: data) else {
                NSLog("[ARMSX2 iOS Covers] HTTP miss %@", remoteURL.absoluteString)
                return false
            }

            let baseName = preferredDownloadedCoverBaseName(forGameName: gameName, metadata: metadata)
            let target = primaryCoverDirectory.appendingPathComponent(baseName).appendingPathExtension(ext)
            try replaceCover(at: target) {
                try data.write(to: $0)
            } removingOld: {
                if let old, managedCoverDirectories().contains(where: {
                    $0.standardizedFileURL.path == old.deletingLastPathComponent().standardizedFileURL.path
                }) {
                    removeManagedCovers(forGameNamed: gameName)
                    try? fileManager.removeItem(at: old)
                }
            }
            return true
        } catch {
            NSLog("[ARMSX2 iOS Covers] download failed %@ error=%@", remoteURL.absoluteString, error.localizedDescription)
            return false
        }
    }

    private func preferredDownloadedCoverBaseName(forGameName gameName: String, metadata: [ARMSX2GameLibraryKey: String]) -> String {
        if let serial = metadata[.serial], !serial.isEmpty {
            let sanitized = sanitizedCoverComponent(serial)
            if !sanitized.isEmpty {
                return sanitized
            }
        }
        if let title = metadata[.title], !title.isEmpty, title != displayName(forGameName: gameName) {
            let sanitized = sanitizedCoverComponent(title)
            if !sanitized.isEmpty {
                return sanitized
            }
        }
        return preferredManagedCoverBaseName(forGameName: gameName)
    }

    private func fillTemplate(_ template: String, serial: String, title: String, fileTitle: String) -> String {
        template
            .replacingOccurrences(of: "${serial}", with: urlComponent(serial))
            .replacingOccurrences(of: "${title}", with: urlComponent(title))
            .replacingOccurrences(of: "${filetitle}", with: urlComponent(fileTitle))
    }

    private func urlComponent(_ value: String) -> String {
        value.addingPercentEncoding(withAllowedCharacters: .urlPathAllowed) ?? value
    }

    private func imageExtension(for data: Data) -> String? {
        guard let imageSource = CGImageSourceCreateWithData(data as CFData, nil),
              let typeIdentifier = CGImageSourceGetType(imageSource),
              let ext = UTType(typeIdentifier as String)?.preferredFilenameExtension?.lowercased() else {
            return nil
        }

        let normalized = ext == "jpeg" ? "jpg" : ext
        return Self.imageExtensions.contains(normalized) ? normalized : nil
    }

    /// The old cover goes only once the new one is written.
    private func replaceCover(at destination: URL, write: (URL) throws -> Void, removingOld: () -> Void) throws {
        let new = destination.appendingPathExtension("new")
        try? fileManager.removeItem(at: new)
        defer { try? fileManager.removeItem(at: new) }
        try write(new)
        removingOld()
        if fileManager.fileExists(atPath: destination.path) {
            try fileManager.removeItem(at: destination)
        }
        try fileManager.moveItem(at: new, to: destination)
    }

    private func preferredManagedCoverBaseName(forGameName gameName: String) -> String {
        if goesByFolder(gameName) {
            return (gameName as NSString).deletingPathExtension.replacingOccurrences(of: "/", with: "~")
        }
        let stem = URL(fileURLWithPath: gameName).deletingPathExtension().lastPathComponent
        let sanitized = sanitizedCoverComponent(stem)
        return sanitized.isEmpty ? "cover" : sanitized
    }

    private func nestedDiscStem(from stem: String) -> String? {
        let url = URL(fileURLWithPath: stem)
        let nestedExt = url.pathExtension.lowercased()
        let discExtensions: Set<String> = ["iso", "img", "bin", "cso", "zso", "gz"]
        guard discExtensions.contains(nestedExt) else { return nil }
        let nestedStem = url.deletingPathExtension().lastPathComponent
        return nestedStem.isEmpty ? nil : nestedStem
    }

    private func titleVariants(from base: String) -> [String] {
        let normalized = base.trimmingCharacters(in: .whitespacesAndNewlines)
        let spaceNormalized = normalized.replacingOccurrences(of: "_", with: " ")
            .replacingOccurrences(of: "\\s+", with: " ", options: .regularExpression)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        let stripped = strippingBracketedTags(from: spaceNormalized)
        var variants: [String] = [normalized, spaceNormalized, stripped]

        let colonToDash = spaceNormalized.replacingOccurrences(of: ":", with: " - ")
            .replacingOccurrences(of: "\\s+", with: " ", options: .regularExpression)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        variants.append(colonToDash)

        let dashToColon = spaceNormalized.replacingOccurrences(of: " - ", with: ": ")
            .replacingOccurrences(of: "\\s+", with: " ", options: .regularExpression)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        variants.append(dashToColon)

        let strippedDashToColon = stripped.replacingOccurrences(of: " - ", with: ": ")
            .replacingOccurrences(of: "\\s+", with: " ", options: .regularExpression)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        variants.append(strippedDashToColon)

        return uniqueStrings(variants)
    }

    private func strippingBracketedTags(from base: String) -> String {
        var value = base
        for pattern in ["\\[[^\\]]*\\]", "\\([^\\)]*\\)", "\\{[^\\}]*\\}"] {
            value = value.replacingOccurrences(of: pattern, with: " ", options: .regularExpression)
        }
        return value.replacingOccurrences(of: "\\s+", with: " ", options: .regularExpression)
            .trimmingCharacters(in: .whitespacesAndNewlines)
    }

    private func serialCandidates(from base: String) -> [String] {
        let pattern = "^([A-Za-z]{4})[_-]?([0-9]{3})[._-]?([0-9]{2})"
        guard let regex = try? NSRegularExpression(pattern: pattern) else { return [] }
        let range = NSRange(base.startIndex..<base.endIndex, in: base)
        guard let match = regex.firstMatch(in: base, range: range),
              match.numberOfRanges >= 4,
              let prefixRange = Range(match.range(at: 1), in: base),
              let firstRange = Range(match.range(at: 2), in: base),
              let secondRange = Range(match.range(at: 3), in: base) else {
            return []
        }
        let prefix = String(base[prefixRange]).uppercased()
        let first = String(base[firstRange])
        let second = String(base[secondRange])
        return ["\(prefix)-\(first)\(second)", "\(prefix)_\(first).\(second)"]
    }

    private func sanitizedCoverComponent(_ input: String) -> String {
        var value = input.trimmingCharacters(in: .whitespacesAndNewlines)
        value = value.replacingOccurrences(of: "[\\\\/:*?\"<>|]", with: " ", options: .regularExpression)
        value = value.replacingOccurrences(of: "[^A-Za-z0-9._-]", with: "_", options: .regularExpression)
        value = value.replacingOccurrences(of: "_+", with: "_", options: .regularExpression)
        value = value.replacingOccurrences(of: "^_+|_+$", with: "", options: .regularExpression)
        return value
    }

    private func normalizedImageExtension(for url: URL) -> String {
        let ext = url.pathExtension.lowercased()
        return ext == "jpeg" ? "jpg" : ext
    }

    nonisolated private func uniqueURLs(_ urls: [URL]) -> [URL] {
        var seen = Set<String>()
        var result: [URL] = []
        for url in urls {
            let key = url.standardizedFileURL.path
            if seen.insert(key).inserted {
                result.append(url)
            }
        }
        return result
    }

    private func uniqueStrings(_ values: [String]) -> [String] {
        var seen = Set<String>()
        var result: [String] = []
        for value in values {
            let trimmed = value.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !trimmed.isEmpty else { continue }
            let key = trimmed.lowercased()
            if seen.insert(key).inserted {
                result.append(trimmed)
            }
        }
        return result
    }
}
