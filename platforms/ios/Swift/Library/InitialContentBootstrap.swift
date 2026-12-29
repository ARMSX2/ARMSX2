// InitialContentBootstrap.swift — Security-scoped ARMSX2 folder import
// SPDX-License-Identifier: GPL-3.0+

import Foundation

/// What a scan imported, plus the presets it found. Those wait for the player's yes.
struct FolderScanResult {
    let message: String
    var presets = FoundPresets()
}

@MainActor
@Observable
final class InitialContentBootstrap {
    static let shared = InitialContentBootstrap()
    nonisolated static let didChangeNotification = Notification.Name("ARMSX2iOSInitialContentDidChange")

    private static let bookmarkKey = "ARMSX2iOSExternalRootBookmark"
    private static let displayNameKey = "ARMSX2iOSExternalRootDisplayName"
    private static let logoImportDateKey = "ARMSX2iOSFolderLogoImportDate"
    private static let audioPackImportDateKey = "ARMSX2iOSFolderAudioPackImportDate"

    private(set) var selectedFolderName: String?
    private(set) var isRunning = false

    var hasSelectedFolder: Bool {
        UserDefaults.standard.data(forKey: Self.bookmarkKey) != nil
    }

    private var settings: SettingsStore { .shared }

    private init() {
        selectedFolderName = UserDefaults.standard.string(forKey: Self.displayNameKey)
    }

    /// Saves the access granted by UIDocumentPickerViewController and immediately
    /// scans the selected ARMSX2 root for BIOS, games, presets, skins, plus
    /// PRESETS/logo.png and PRESETS/audiopack.zip.
    func selectARMSX2Folder(_ url: URL) async -> FolderScanResult {
        guard !isRunning else {
            return FolderScanResult(message: settings.localized("The folder is still being scanned."))
        }
        isRunning = true
        defer { isRunning = false }

        // Security scope belongs to the exact URL returned by the picker.
        // Do not standardize or reconstruct it before requesting access.
        let selectedURL = url
        let accessing = selectedURL.startAccessingSecurityScopedResource()
        defer {
            if accessing {
                selectedURL.stopAccessingSecurityScopedResource()
            }
        }

        do {
            let values = try selectedURL.resourceValues(forKeys: [.isDirectoryKey])
            guard values.isDirectory == true else {
                throw InitialContentAccessError.notDirectory
            }
            _ = try FileManager.default.contentsOfDirectory(
                at: selectedURL,
                includingPropertiesForKeys: nil,
                options: [.skipsHiddenFiles]
            )

            try saveBookmark(for: selectedURL)
            let displayName = selectedURL.lastPathComponent.isEmpty
                ? "ARMSX2"
                : selectedURL.lastPathComponent
            UserDefaults.standard.set(displayName, forKey: Self.displayNameKey)
            selectedFolderName = displayName

            return await importContents(from: selectedURL, importsLogoAndAudioPack: true)
        } catch {
            NSLog(
                "[ARMSX2 iOS Folder] selection failed path=%@ securityScoped=%d error=%@",
                selectedURL.path,
                accessing ? 1 : 0,
                error.localizedDescription
            )
            return FolderScanResult(message: settings.localized("The folder could not be opened. Choose it again.") + "\n" + settings.localized(error.localizedDescription))
        }
    }

    /// Resolves the saved bookmark and scans while its security scope is active.
    func scanSelectedFolder() async -> FolderScanResult {
        guard !isRunning else {
            return FolderScanResult(message: settings.localized("The folder is still being scanned."))
        }
        guard let bookmarkData = UserDefaults.standard.data(forKey: Self.bookmarkKey) else {
            return FolderScanResult(message: settings.localized("Choose the ARMSX2 folder first."))
        }

        isRunning = true
        defer { isRunning = false }

        do {
            var isStale = false
            // As with the picker URL, retain the resolved URL instance carrying
            // the bookmark's scope instead of replacing it with a standardized URL.
            let rootURL = try URL(
                resolvingBookmarkData: bookmarkData,
                options: bookmarkResolutionOptions,
                relativeTo: nil,
                bookmarkDataIsStale: &isStale
            )

            let accessing = rootURL.startAccessingSecurityScopedResource()
            defer {
                if accessing {
                    rootURL.stopAccessingSecurityScopedResource()
                }
            }

            let values = try rootURL.resourceValues(forKeys: [.isDirectoryKey])
            guard values.isDirectory == true else {
                throw InitialContentAccessError.notDirectory
            }
            _ = try FileManager.default.contentsOfDirectory(
                at: rootURL,
                includingPropertiesForKeys: nil,
                options: [.skipsHiddenFiles]
            )

            if isStale {
                try saveBookmark(for: rootURL)
                NSLog("[ARMSX2 iOS Folder] refreshed stale bookmark path=%@", rootURL.path)
            }

            return await importContents(from: rootURL, importsLogoAndAudioPack: false)
        } catch {
            NSLog("[ARMSX2 iOS Folder] bookmark scan failed error=%@", error.localizedDescription)
            return FolderScanResult(message: settings.localized("The folder could not be opened. Choose it again.") + "\n" + settings.localized(error.localizedDescription))
        }
    }

    func removeSelectedFolder() {
        let defaults = UserDefaults.standard
        defaults.removeObject(forKey: Self.bookmarkKey)
        defaults.removeObject(forKey: Self.displayNameKey)
        selectedFolderName = nil
        NSLog("[ARMSX2 iOS Folder] removed saved folder access")
    }

    private var bookmarkCreationOptions: URL.BookmarkCreationOptions {
#if targetEnvironment(macCatalyst)
        [.withSecurityScope]
#else
        // withSecurityScope is unavailable on iOS. A URL returned by the
        // document picker carries its security scope in regular bookmark data.
        // Keep the full bookmark payload for the most reliable provider lookup.
        []
#endif
    }

    private var bookmarkResolutionOptions: URL.BookmarkResolutionOptions {
#if targetEnvironment(macCatalyst)
        [.withSecurityScope, .withoutUI]
#else
        [.withoutUI]
#endif
    }

    private func saveBookmark(for url: URL) throws {
        let bookmarkData = try url.bookmarkData(
            options: bookmarkCreationOptions,
            includingResourceValuesForKeys: nil,
            relativeTo: nil
        )
        UserDefaults.standard.set(bookmarkData, forKey: Self.bookmarkKey)
    }

    private func importContents(
        from rootDirectory: URL,
        importsLogoAndAudioPack: Bool
    ) async -> FolderScanResult {
        let biosDirectory = URL(
            fileURLWithPath: ARMSX2Bridge.biosDirectory(),
            isDirectory: true
        )
        let gameDirectory = URL(
            fileURLWithPath: ARMSX2Bridge.isoDirectory(),
            isDirectory: true
        )

        let preparation = await Task.detached(priority: .utility) {
            InitialContentFileInstaller.prepare(
                rootDirectory: rootDirectory,
                biosDirectory: biosDirectory
            )
        }.value

        configureDefaultBIOS()
        // The BIOS tab can be completely offloaded while Settings scans this
        // folder, so no view exists to receive the change notification. Keep
        // the shared library invalidated until the tab mounts again.
        BIOSLibraryState.shared.markNeedsRefresh()
        let presets = FoundPresets(named: preparation.presetNames)
        // A rescan must not bring back a removed logo or reset the menu sounds.
        let logoImport = importLogoImage(
            importsLogoAndAudioPack ? preparation.logoImage : nil
        )
        let audioPackImport = await importAudioPackArchive(
            importsLogoAndAudioPack ? preparation.audioPackArchive : nil
        )
        let skinImport = await importSkinArchives(preparation.skinArchives)
        NotificationCenter.default.post(name: Self.didChangeNotification, object: nil)

        let gameImport = await FileImportHandler.shared.withCopyPanel { progress in
            await Task.detached(priority: .utility) {
                InitialContentFileInstaller.importGames(
                    preparation.gameFiles,
                    into: gameDirectory,
                    progress: progress
                )
            }.value
        }
        NotificationCenter.default.post(name: Self.didChangeNotification, object: nil)
        let coverDownload = await downloadMissingCovers(for: gameImport.importedGameFiles)
        if coverDownload.downloaded > 0 {
            NotificationCenter.default.post(name: Self.didChangeNotification, object: nil)
        }

        NSLog(
            "[ARMSX2 iOS Folder] complete root=%@ BIOS candidates=%d copied=%d games discovered=%d imported=%d skipped=%d failed=%d covers=%d skins=%d skinSkipped=%d skinFailed=%d defaultSkin=%@ logoFound=%d logoImported=%d audioPackFound=%d audioPackImported=%d presets=%@",
            rootDirectory.path,
            preparation.biosCandidates,
            preparation.biosCopied,
            preparation.gameFiles.count,
            gameImport.imported,
            gameImport.skipped,
            gameImport.failed,
            coverDownload.downloaded,
            skinImport.imported,
            skinImport.skipped,
            skinImport.failed,
            skinImport.selectedDefaultName ?? "",
            logoImport.found ? 1 : 0,
            logoImport.imported ? 1 : 0,
            audioPackImport.found ? 1 : 0,
            audioPackImport.imported ? 1 : 0,
            (presets.settings.map(\.rawValue) + presets.dynamicControls.map(\.rawValue)).joined(separator: ", ")
        )

        var summary = [
            settings.localized("The folder is scanned."),
            settings.localized(format: "BIOS: %d imported, %d found.", preparation.biosCopied, preparation.biosCandidates),
            settings.localized(format: "Games: %d imported, %d already there.", gameImport.imported, gameImport.skipped),
            settings.localized(format: "Covers added: %d", coverDownload.downloaded),
            settings.localized(format: "Skins: %d imported, %d already there.", skinImport.imported, skinImport.skipped)
        ]
        if gameImport.failed > 0 {
            summary.append(settings.localized(format: "Games that could not be imported: %d", gameImport.failed))
        }
        if gameImport.missingBytes > 0 {
            let missing = ByteCountFormatter.string(fromByteCount: gameImport.missingBytes, countStyle: .file)
            summary.append(String(format: settings.localized("Needs %@ more free space."), missing))
        }
        if preparation.hasPackedFiles {
            summary.append(settings.localized(FileImportHandler.packedFileMessage))
        }
        if skinImport.failed > 0 {
            summary.append(settings.localized(format: "Skins that could not be imported: %d", skinImport.failed))
        }
        if let selectedDefaultName = skinImport.selectedDefaultName {
            summary.append(settings.localized(format: "Skin for all games: %@", selectedDefaultName))
        }
        guard importsLogoAndAudioPack else {
            return FolderScanResult(message: summary.joined(separator: "\n"), presets: presets)
        }
        if logoImport.imported {
            summary.append(settings.localized("Logo imported."))
        } else if let errorDescription = logoImport.errorDescription {
            summary.append(settings.localized("The logo could not be imported.") + " " + settings.localized(errorDescription))
        }
        if audioPackImport.imported {
            summary.append(settings.localized("Menu sounds imported."))
        } else if let errorDescription = audioPackImport.errorDescription {
            summary.append(settings.localized("The menu sounds could not be imported.") + " " + settings.localized(errorDescription))
        }
        return FolderScanResult(message: summary.joined(separator: "\n"), presets: presets)
    }

    private func importLogoImage(_ sourceURL: URL?) -> InitialLogoImportResult {
        guard let sourceURL else { return InitialLogoImportResult() }
        guard Self.changedSinceLastImport(sourceURL, key: Self.logoImportDateKey) else {
            return InitialLogoImportResult(found: true)
        }
        do {
            try ARMSX2LogoStore.shared.importLogo(from: sourceURL)
            Self.recordImport(of: sourceURL, key: Self.logoImportDateKey)
            return InitialLogoImportResult(found: true, imported: true)
        } catch {
            NSLog(
                "[ARMSX2 iOS Folder] logo import failed source=%@ error=%@",
                sourceURL.path,
                error.localizedDescription
            )
            return InitialLogoImportResult(
                found: true,
                imported: false,
                errorDescription: error.localizedDescription
            )
        }
    }

    private func importAudioPackArchive(_ sourceURL: URL?) async -> InitialAudioPackImportResult {
        guard let sourceURL else { return InitialAudioPackImportResult() }
        guard Self.changedSinceLastImport(sourceURL, key: Self.audioPackImportDateKey) else {
            return InitialAudioPackImportResult(found: true)
        }
        do {
            try await MenuAudioPackManager.shared.importPack(from: sourceURL)
            Self.recordImport(of: sourceURL, key: Self.audioPackImportDateKey)
            return InitialAudioPackImportResult(found: true, imported: true)
        } catch {
            NSLog(
                "[ARMSX2 iOS Folder] audio pack import failed source=%@ error=%@",
                sourceURL.path,
                error.localizedDescription
            )
            return InitialAudioPackImportResult(
                found: true,
                imported: false,
                errorDescription: error.localizedDescription
            )
        }
    }

    private func configureDefaultBIOS() {
        let validBIOSes = ARMSX2Bridge.availableBIOSInfos().filter(\.valid)
        guard let firstValidBIOS = validBIOSes.first else { return }

        let currentDefault = ARMSX2Bridge.defaultBIOSName()
        guard !validBIOSes.contains(where: { $0.fileName == currentDefault }) else { return }
        ARMSX2Bridge.setDefaultBIOS(firstValidBIOS.fileName)
    }

    // Lost folder access asks the player to pick the folder again, and that must not
    // reset the logo or the sounds unless the file changed, as with the skins.
    private static func changedSinceLastImport(_ url: URL, key: String) -> Bool {
        guard let imported = UserDefaults.standard.object(forKey: key) as? Date else {
            return true
        }
        guard let modified = modificationDate(of: url) else { return false }
        return modified > imported
    }

    private static func recordImport(of url: URL, key: String) {
        UserDefaults.standard.set(modificationDate(of: url) ?? Date(), forKey: key)
    }

    private static func modificationDate(of url: URL) -> Date? {
        (try? url.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate
    }

    private func importSkinArchives(_ sourceURLs: [URL]) async -> InitialSkinImportResult {
        let skinLibrary = VPadSkinLibraryStore.shared
        let layoutPresets = PadLayoutPresetStore.shared
        var result = InitialSkinImportResult()
        var defaultDescriptor: VPadSkinDescriptor?

        for sourceURL in sourceURLs.sorted(by: {
            $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending
        }) {
            let originalName = sourceURL.lastPathComponent
            let descriptor: VPadSkinDescriptor

            let existing = skinLibrary.importedDescriptors.first {
                $0.originalImportName?.caseInsensitiveCompare(originalName) == .orderedSame
            }

            // The same filename is not the same file. Someone dropping an
            // updated zip in here expects it to take. An unreadable date keeps
            // the old behaviour rather than reimporting on every launch.
            var isNewerOnDisk = false
            if let existing,
               let modified = (try? sourceURL.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate {
                isNewerOnDisk = modified > existing.updatedAt
            }

            if let existing, !isNewerOnDisk {
                descriptor = existing
                result.skipped += 1
            } else {
                do {
                    let importResult = try await skinLibrary.importSkinArchive(
                        from: sourceURL,
                        replacingSkinID: existing?.id,
                        layoutPresets: layoutPresets
                    )
                    descriptor = importResult.descriptor
                    result.imported += 1
                } catch {
                    result.failed += 1
                    NSLog(
                        "[ARMSX2 iOS Folder] skin import failed source=%@ error=%@",
                        sourceURL.path,
                        error.localizedDescription
                    )
                    continue
                }
            }

            if defaultDescriptor == nil,
               sourceURL.deletingPathExtension().lastPathComponent.hasPrefix("1") {
                defaultDescriptor = descriptor
            }
        }

        if let defaultDescriptor {
            skinLibrary.selectSkin(id: defaultDescriptor.id)
            SettingsStore.shared.controller.virtualPadSkin = defaultDescriptor.virtualPadSkin
            layoutPresets.globalPresetID = defaultDescriptor.linkedLayoutPresetID
            result.selectedDefaultName = defaultDescriptor.displayName
        }
        return result
    }

    private func downloadMissingCovers(for importedGameFiles: [URL]) async -> CoverDownloadSummary {
        guard !importedGameFiles.isEmpty else {
            return CoverDownloadSummary(downloaded: 0)
        }
        if GameSession.shared.holdsDiscReader {
            GameLibraryModel.shared.importsDuringGame.formUnion(importedGameFiles.map(\.lastPathComponent))
        }

        let coverStore = CoverStore.shared
        let targets = importedGameFiles.map { fileURL in
            let name = fileURL.lastPathComponent
            let metadata = ARMSX2Bridge.gameMetadata(forISO: name)
            let existingCover = coverStore.coverURL(
                forGameName: name,
                gamePath: fileURL,
                metadata: metadata
            )
            return CoverGameInfo(
                name: name,
                fileURL: fileURL,
                metadata: metadata,
                hasCover: existingCover != nil
            )
        }
        AutomaticCustomSkinManager.shared.enqueueMatches(for: targets)
        return await coverStore.downloadMissingCovers(for: targets, showResult: false)
    }
}

private enum InitialContentAccessError: LocalizedError {
    case notDirectory

    var errorDescription: String? {
        switch self {
        case .notDirectory:
            return "This is not a folder."
        }
    }
}

private struct InitialContentPreparation: Sendable {
    let biosCandidates: Int
    let biosCopied: Int
    let gameFiles: [URL]
    let hasPackedFiles: Bool
    let presetNames: Set<String>
    let skinArchives: [URL]
    let logoImage: URL?
    let audioPackArchive: URL?
}

private struct InitialLogoImportResult {
    var found = false
    var imported = false
    var errorDescription: String?
}

private struct InitialAudioPackImportResult {
    var found = false
    var imported = false
    var errorDescription: String?
}

private struct InitialGameImportResult: Sendable {
    var imported = 0
    var skipped = 0
    var failed = 0
    var missingBytes: Int64 = 0
    var importedGameFiles: [URL] = []
}

private struct InitialSkinImportResult {
    var imported = 0
    var skipped = 0
    var failed = 0
    var selectedDefaultName: String?
}

private enum InitialContentFileInstaller {
    private static let biosMaximumSize: UInt64 = 50 * 1024 * 1024

    static func prepare(
        rootDirectory: URL,
        biosDirectory: URL
    ) -> InitialContentPreparation {
        let fileManager = FileManager.default
        var searchRoots = [rootDirectory]
        searchRoots.append(contentsOf: existingDirectories(
            named: "ARMSX2",
            inside: rootDirectory,
            fileManager: fileManager
        ))

        let biosInputDirectories = inputDirectories(
            named: "BIOS",
            roots: searchRoots,
            fileManager: fileManager
        )
        let gameInputDirectories = inputDirectories(
            named: "GAMES",
            roots: searchRoots,
            fileManager: fileManager
        )
        let presetInputDirectories = inputDirectories(
            named: "PRESETS",
            roots: searchRoots,
            fileManager: fileManager
        )
        let skinInputDirectories = inputDirectories(
            named: "SKINS",
            roots: searchRoots,
            fileManager: fileManager
        )
        let presetFiles = presetInputDirectories.flatMap { directory in
            regularFiles(in: directory, fileManager: fileManager)
        }
        let logoImage = presetFiles.first { source in
            source.lastPathComponent.caseInsensitiveCompare("logo.png") == .orderedSame
        }
        let audioPackArchive = presetFiles.first { source in
            source.lastPathComponent.caseInsensitiveCompare("audiopack.zip") == .orderedSame
        } ?? searchRoots.lazy.compactMap { searchRoot in
            regularFiles(in: searchRoot, fileManager: fileManager).first { source in
                source.lastPathComponent.caseInsensitiveCompare("audiopack.zip") == .orderedSame
            }
        }.first

        var biosCandidates = 0
        var biosCopied = 0
        var seenBIOSPaths = Set<String>()
        try? fileManager.createDirectory(at: biosDirectory, withIntermediateDirectories: true)

        for inputDirectory in biosInputDirectories {
            for source in regularFiles(in: inputDirectory, fileManager: fileManager)
            where source.pathExtension.caseInsensitiveCompare("bin") == .orderedSame ||
                source.pathExtension.caseInsensitiveCompare("rom") == .orderedSame {
                let sourceKey = source.standardizedFileURL.path
                guard seenBIOSPaths.insert(sourceKey).inserted,
                      fileSize(of: source, fileManager: fileManager) <= biosMaximumSize else {
                    continue
                }

                biosCandidates += 1
                guard !sameDirectory(source.deletingLastPathComponent(), biosDirectory) else {
                    continue
                }

                let destination = biosDirectory.appendingPathComponent(source.lastPathComponent)
                guard !fileManager.fileExists(atPath: destination.path) else { continue }
                do {
                    try ImportFileCopier.copy(from: source, to: destination)
                    biosCopied += 1
                } catch {
                    NSLog(
                        "[ARMSX2 iOS Folder] BIOS import failed source=%@ error=%@",
                        source.path,
                        error.localizedDescription
                    )
                }
            }
        }

        var gameFiles: [URL] = []
        var seenGamePaths = Set<String>()
        for inputDirectory in gameInputDirectories {
            for source in regularFiles(in: inputDirectory, fileManager: fileManager)
            where ARMSX2Bridge.isGameImage(atPath: source.path) {
                let sourceKey = source.standardizedFileURL.path
                if seenGamePaths.insert(sourceKey).inserted {
                    gameFiles.append(source)
                }
            }
        }

        var presetNames = Set<String>()
        var seenPresetPaths = Set<String>()
        for inputDirectory in presetInputDirectories {
            for source in regularFiles(in: inputDirectory, fileManager: fileManager)
            where source.pathExtension.caseInsensitiveCompare("ini") == .orderedSame {
                let sourceKey = source.standardizedFileURL.path
                guard seenPresetPaths.insert(sourceKey).inserted else { continue }
                presetNames.insert(
                    normalizedPresetName(source.deletingPathExtension().lastPathComponent)
                )
            }
        }

        var skinArchives: [URL] = []
        var seenSkinPaths = Set<String>()
        for inputDirectory in skinInputDirectories {
            for source in regularFiles(in: inputDirectory, fileManager: fileManager)
            where source.pathExtension.caseInsensitiveCompare("zip") == .orderedSame {
                let sourceKey = source.standardizedFileURL.path
                if seenSkinPaths.insert(sourceKey).inserted {
                    skinArchives.append(source)
                }
            }
        }

        return InitialContentPreparation(
            biosCandidates: biosCandidates,
            biosCopied: biosCopied,
            gameFiles: gameFiles,
            hasPackedFiles: (biosInputDirectories + gameInputDirectories).contains { directory in
                regularFiles(in: directory, fileManager: fileManager).contains {
                    FileImportHandler.packedExtensions.contains($0.pathExtension.lowercased())
                }
            },
            presetNames: presetNames,
            skinArchives: skinArchives,
            logoImage: logoImage,
            audioPackArchive: audioPackArchive
        )
    }

    static func importGames(_ sources: [URL], into destinationDirectory: URL, progress: Progress) -> InitialGameImportResult {
        let fileManager = FileManager.default
        var result = InitialGameImportResult()
        try? fileManager.createDirectory(at: destinationDirectory, withIntermediateDirectories: true)

        for source in sources where !progress.isCancelled {
            let destination = destinationDirectory.appendingPathComponent(source.lastPathComponent)
            if source.standardizedFileURL == destination.standardizedFileURL ||
                fileManager.fileExists(atPath: destination.path) {
                result.skipped += 1
                continue
            }
            do {
                try ImportFileCopier.copy(from: source, to: destination, progress: progress)
                result.imported += 1
                result.importedGameFiles.append(destination)
            } catch is ImportFileCopier.NoSpace {
                result.failed += 1
                result.missingBytes += Int64(fileSize(of: source, fileManager: fileManager))
            } catch where progress.isCancelled {
            } catch {
                result.failed += 1
                NSLog(
                    "[ARMSX2 iOS Folder] game import failed source=%@ error=%@",
                    source.path,
                    error.localizedDescription
                )
            }
        }
        if result.missingBytes > 0 {
            result.missingBytes -= ChdConverter.freeBytes(at: destinationDirectory) ?? 0
        }
        return result
    }

    static func normalizedPresetName(_ name: String) -> String {
        name
            .trimmingCharacters(in: .whitespacesAndNewlines)
            .precomposedStringWithCanonicalMapping
            .lowercased(with: Locale(identifier: "en_US_POSIX"))
    }

    private static func inputDirectories(
        named name: String,
        roots: [URL],
        fileManager: FileManager
    ) -> [URL] {
        var directories: [URL] = []
        var seenPaths = Set<String>()
        for root in roots {
            for directory in existingDirectories(
                named: name,
                inside: root,
                fileManager: fileManager
            ) {
                let key = directory.standardizedFileURL.path
                if seenPaths.insert(key).inserted {
                    directories.append(directory)
                }
            }
        }
        return directories
    }

    private static func existingDirectories(
        named name: String,
        inside root: URL,
        fileManager: FileManager
    ) -> [URL] {
        let children = try? fileManager.contentsOfDirectory(
            at: root,
            includingPropertiesForKeys: [.isDirectoryKey],
            options: [.skipsHiddenFiles]
        )
        return children?.filter { child in
            guard child.lastPathComponent.caseInsensitiveCompare(name) == .orderedSame else {
                return false
            }
            return (try? child.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true
        } ?? []
    }

    private static func regularFiles(in directory: URL, fileManager: FileManager) -> [URL] {
        guard let enumerator = fileManager.enumerator(
            at: directory,
            includingPropertiesForKeys: [.isRegularFileKey],
            options: [.skipsHiddenFiles, .skipsPackageDescendants]
        ) else {
            return []
        }

        var files: [URL] = []
        for case let url as URL in enumerator {
            if (try? url.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true {
                files.append(url)
            }
        }
        return files
    }

    private static func fileSize(of url: URL, fileManager: FileManager) -> UInt64 {
        let attributes = try? fileManager.attributesOfItem(atPath: url.path)
        return attributes?[.size] as? UInt64 ?? 0
    }

    private static func sameDirectory(_ lhs: URL, _ rhs: URL) -> Bool {
        lhs.standardizedFileURL.path == rhs.standardizedFileURL.path
    }
}
