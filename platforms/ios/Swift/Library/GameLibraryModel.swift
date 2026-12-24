// GameLibraryModel.swift — The game list, its scan and the library's file actions
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

/// Keeps transient library bookkeeping outside SwiftUI observation so scrolling
/// and refresh guards do not invalidate every visible card.
@MainActor
final class GameLibraryActivityState {
    var isScrolling = false
    var isLoading = false
    private var scheduledReloadTask: Task<Void, Never>?
    private var loadTask: Task<Void, Never>?
    private var endingLoad: Task<Void, Never>?
    private var nextLoad: (@MainActor () async -> Void)?
    private var cachedRunningName: String?
    private var cachedRunningIdentifiers: Set<String> = []

    func scheduleReload(
        after delay: Duration,
        operation: @escaping @MainActor () -> Void
    ) {
        scheduledReloadTask?.cancel()
        scheduledReloadTask = Task { @MainActor [weak self] in
            try? await Task.sleep(for: delay)
            guard !Task.isCancelled else { return }
            while self?.isScrolling == true {
                try? await Task.sleep(for: .milliseconds(50))
                guard !Task.isCancelled else { return }
            }
            operation()
            self?.scheduledReloadTask = nil
        }
    }

    func cancelScheduledReload() {
        scheduledReloadTask?.cancel()
        scheduledReloadTask = nil
    }

    func startLoad(
        _ operation: @escaping @MainActor () async -> Void
    ) {
        // A request during a scan runs once more after it, so a file added meanwhile isn't missed.
        nextLoad = operation
        guard loadTask == nil else { return }
        isLoading = true
        loadTask = Task { @MainActor [weak self, endingLoad] in
            // One scan at a time, so waiting for the last one covers any before it.
            await endingLoad?.value
            while !Task.isCancelled, let load = self?.nextLoad {
                self?.nextLoad = nil
                await load()
            }
            guard let self else { return }
            guard !Task.isCancelled else {
                self.endingLoad = nil
                return
            }
            isLoading = false
            loadTask = nil
        }
    }

    /// Returns the cancelled load until it ends, once the image it is reading is done.
    @discardableResult
    func cancelLoad() -> Task<Void, Never>? {
        endingLoad = loadTask ?? endingLoad
        nextLoad = nil
        loadTask?.cancel()
        loadTask = nil
        isLoading = false
        return endingLoad
    }

    func runningIdentifiers(for gameName: String?) -> Set<String> {
        guard let gameName else {
            cachedRunningName = nil
            cachedRunningIdentifiers.removeAll(keepingCapacity: true)
            return []
        }
        guard cachedRunningName != gameName else {
            return cachedRunningIdentifiers
        }
        cachedRunningName = gameName
        cachedRunningIdentifiers = ISOEntry.normalizedIdentifierKeys(
            for: gameName
        )
        return cachedRunningIdentifiers
    }
}

@MainActor
@Observable
final class GameLibraryModel {
    static let shared = GameLibraryModel()

    var games: [ISOEntry] = [] {
        didSet { arrangement.update(games) }
    }
    let arrangement = LibraryArrangement()
    private(set) var hasLoaded = false
    @ObservationIgnored var externalCoverAutoDownloadAttemptedIDs = Set<String>()
    @ObservationIgnored var coverWorkTask: Task<Void, Never>?
    /// Names of games imported while a game held the disc reader. Covers go by the serial, so they wait.
    @ObservationIgnored var importsDuringGame = Set<String>()
    let gameLibraryActivity = GameLibraryActivityState()
    private var session: GameSession { .shared }
    private var settings: SettingsStore { .shared }
    private var fileImporter: FileImportHandler { .shared }
    private var coverStore: CoverStore { .shared }
    private var externalLibrary: ExternalGameLibrary { .shared }

    private init() {}

    func handleExternalLibraryDidChange() {
        GameLibrarySnapshot.shared.markLibraryRefreshNeeded()
        scheduleLibraryReload(
            after: .milliseconds(120),
            autoDownloadExternalCovers: true
        )
    }

    func handleInitialContentDidChange() {
        GameLibrarySnapshot.shared.markLibraryRefreshNeeded()
        scheduleLibraryReload(
            after: .milliseconds(120),
            autoDownloadExternalCovers: false
        )
    }

    func renameGame(_ game: ISOEntry, to proposedName: String) {
        GameDisplayNameStore.shared.setDisplayName(
            proposedName,
            for: game.bootName
        )
        loadGames()
    }

    func loadGames(
        autoDownloadExternalCovers: Bool = false,
        forceMetadataRefresh: Bool = false
    ) {
        let allowFullMetadata = !session.holdsDiscReader
        let existingGames = GameLibrarySnapshot.shared.existingEntries(
            merging: games
        )
        let existingMetadata = existingGames.mapValues(\.metadata)
        externalLibrary.reload()
        func load(listOnly: Bool) async {
            await GameLibrarySnapshot.shared.loadMetadataCacheIfNeeded()
            guard !Task.isCancelled else { return }
            let cachedMetadata = GameLibrarySnapshot.shared.metadataSnapshot()
            let scan = Task.detached(priority: .userInitiated) {
                await GameLibraryBackgroundScanner.scan(
                    forceMetadataRefresh: forceMetadataRefresh,
                    allowFullMetadata: allowFullMetadata && !listOnly,
                    existingMetadata: existingMetadata,
                    cachedMetadata: cachedMetadata
                )
            }
            let scannedRecords = await withTaskCancellationHandler {
                await scan.value
            } onCancel: {
                scan.cancel()
            }
            guard !Task.isCancelled else { return }

            let coverLookupIndex = await Task.detached(priority: .userInitiated) { [coverStore] in
                coverStore.makeLibraryCoverLookupIndex(
                    gamePaths: scannedRecords.map {
                        URL(fileURLWithPath: $0.path)
                    }
                )
            }.value
            let homeRegion: String? = switch settings.appLanguage.resolved {
            case .japanese: "NTSC-J"
            case .korean: "NTSC-K"
            case .simplifiedChinese: "NTSC-C"
            default: nil
            }
            GameDisplayNameStore.shared.setTitles(Dictionary(scannedRecords.compactMap { record in
                ISOEntry.databaseName(record.metadata, fileName: record.name, homeRegion: homeRegion)
                    .map { (record.external ? record.path : record.name, $0) }
            }, uniquingKeysWith: { first, _ in first }))
            var loadedGames: [ISOEntry] = []
            loadedGames.reserveCapacity(scannedRecords.count)
            for record in scannedRecords {
                guard !Task.isCancelled else { return }
                let fileURL = URL(fileURLWithPath: record.path)
                let coverURL = coverStore.coverURL(
                    forGameName: record.name,
                    gamePath: fileURL,
                    metadata: record.metadata,
                    using: coverLookupIndex
                )
                let existingCover = retainedCover(
                    from: existingGames[record.id]
                )
                let resolvedCoverURL = coverURL ?? existingCover?.url
                let coverSignature = CoverThumbnailCache.signature(
                    for: resolvedCoverURL
                ) ?? existingCover?.signature
                // Keyed like favorites: the absolute path moves on a reinstall.
                let displayName = GameDisplayNameStore.shared.displayName(
                    for: record.external ? record.path : record.name
                )
                loadedGames.append(
                    ISOEntry(
                        name: record.name,
                        fileURL: fileURL,
                        bootPath: record.external ? record.path : nil,
                        coverURL: resolvedCoverURL,
                        coverSignature: coverSignature,
                        metadata: record.metadata,
                        size: record.size,
                        isFavorite: record.favorite,
                        isExternal: record.external,
                        sourceName: record.source,
                        hasOwnSettings: record.hasOwnSettings,
                        discs: record.discs,
                        displayName: displayName
                    )
                )
            }
            loadedGames.sort { first, second in
                if first.isFavorite != second.isFavorite {
                    return first.isFavorite
                }
                return first.displayName.localizedCaseInsensitiveCompare(
                    second.displayName
                ) == .orderedAscending
            }

            if loadedGames != games {
                games = loadedGames
            }
            hasLoaded = true
            if listOnly { return }
            // Also repair/retry serial matches created by older builds. This is
            // asynchronous and the manager coalesces serials, so it never blocks
            // library rendering or rescans the game files.
            AutomaticCustomSkinManager.shared.enqueueMatches(
                for: loadedGames.map(\.coverInfo)
            )
            GameLibrarySnapshot.shared.purgeMetadata(
                keeping: Set(loadedGames.lazy.map(\.libraryKey))
            )
            GameLibrarySnapshot.shared.update(loadedGames)
            GameLibrarySnapshot.shared.markLibraryRefreshCompleted()
            GameLibrarySnapshot.shared.persistMetadataCache()
            if autoDownloadExternalCovers && allowFullMetadata {
                autoDownloadExternalCoversIfNeeded()
            }
        }
        gameLibraryActivity.startLoad { [self] in
            // Reading new discs can take minutes, so an empty library first shows what is there.
            if games.isEmpty { await load(listOnly: true) }
            guard !Task.isCancelled else { return }
            await load(listOnly: false)
        }
    }

    /// Library-change notifications can arrive in bursts while files and
    /// covers are imported. Refresh once, after scrolling settles, so a disk
    /// scan cannot interrupt an active gesture or deceleration.
    func scheduleLibraryReload(
        after delay: Duration,
        autoDownloadExternalCovers: Bool
    ) {
        gameLibraryActivity.scheduleReload(after: delay) { [self] in
            loadGames(
                autoDownloadExternalCovers: autoDownloadExternalCovers
            )
        }
    }

    func restoreCachedGamesIfNeeded() {
        guard games.isEmpty else { return }
        let cachedGames = GameLibrarySnapshot.shared.entries
        if !cachedGames.isEmpty {
            games = cachedGames
        }
    }

    private func retainedCover(from entry: ISOEntry?) -> (url: URL, signature: String?)? {
        guard let url = entry?.coverURL else { return nil }
        guard FileManager.default.fileExists(atPath: url.path) else { return nil }
        return (url, entry?.coverSignature)
    }

    func downloadMissingCovers() {
        let targets = games.map(\.coverInfo)
        coverWorkTask?.cancel()
        coverWorkTask = Task { @MainActor in
            _ = await coverStore.downloadMissingCovers(for: targets)
            guard !Task.isCancelled else { return }
            loadGames()
        }
    }

    /// The covers that came in so far stay.
    func stopCoverDownload() {
        coverWorkTask?.cancel()
        loadGames()
    }

    func downloadCover(for game: ISOEntry) {
        AutomaticCustomSkinManager.shared.enqueueMatches(for: [game.coverInfo])
        coverWorkTask?.cancel()
        coverWorkTask = Task { @MainActor in
            _ = await coverStore.downloadMissingCovers(for: [game.coverInfo], replaces: true)
            guard !Task.isCancelled else { return }
            loadGames()
        }
    }

    private func autoDownloadCovers(for importedGames: [FileImportHandler.ImportedGame]) {
        guard !importedGames.isEmpty else { return }
        if session.holdsDiscReader { importsDuringGame.formUnion(importedGames.map(\.name)) }

        let targets = importedGames.map { game in
            let metadata = ARMSX2Bridge.gameMetadata(forISO: game.name)
            let existingCover = coverStore.coverURL(forGameName: game.name, gamePath: game.fileURL, metadata: metadata)
            return CoverGameInfo(name: game.name, fileURL: game.fileURL, metadata: metadata, hasCover: existingCover != nil)
        }
        AutomaticCustomSkinManager.shared.enqueueMatches(for: targets)

        coverWorkTask?.cancel()
        coverWorkTask = Task { @MainActor in
            let summary = await coverStore.downloadMissingCovers(for: targets, showResult: false)
            guard !Task.isCancelled else { return }
            if summary.downloaded > 0 {
                loadGames()
            }
        }
    }

    private func autoDownloadExternalCoversIfNeeded() {
        guard !session.holdsDiscReader else { return }

        let targets = games.filter { game in
            (game.isExternal || importsDuringGame.contains(game.name)) &&
            game.coverURL == nil &&
            !externalCoverAutoDownloadAttemptedIDs.contains(game.id)
        }
        importsDuringGame.removeAll()
        guard !targets.isEmpty else { return }

        for game in targets {
            externalCoverAutoDownloadAttemptedIDs.insert(game.id)
        }

        let coverTargets = targets.map(\.coverInfo)
        AutomaticCustomSkinManager.shared.enqueueMatches(for: coverTargets)
        coverWorkTask?.cancel()
        coverWorkTask = Task { @MainActor in
            let summary = await coverStore.downloadMissingCovers(for: coverTargets, showResult: false)
            guard !Task.isCancelled else { return }
            if summary.downloaded > 0 {
                loadGames()
            }
        }
    }

    func isRunning(_ game: ISOEntry) -> Bool {
        let runningIdentifiers = gameLibraryActivity.runningIdentifiers(
            for: session.runningGameName
        )
        return !runningIdentifiers.isDisjoint(
            with: game.normalizedIdentifiers
        )
    }

    @discardableResult
    func toggleFavorite(_ game: ISOEntry) -> Bool {
        let key = game.bootName
        let current = games.first(where: { $0.id == game.id })?.isFavorite
            ?? ARMSX2Bridge.isFavorite(key)
        let updatedValue = !current
        ARMSX2Bridge.setFavorite(key, favorite: updatedValue)
        if let index = games.firstIndex(where: { $0.id == game.id }) {
            games[index].isFavorite = updatedValue
            games.sort { lhs, rhs in
                if lhs.isFavorite != rhs.isFavorite {
                    return lhs.isFavorite
                }
                return lhs.displayName.localizedCaseInsensitiveCompare(rhs.displayName) == .orderedAscending
            }
        }
        GameLibrarySnapshot.shared.update(games)
        return updatedValue
    }

    /// A game's files are found by the serial and CRC on its disc.
    private var discReadBlockedMessage: String? {
        session.holdsDiscReader ? settings.localized("Stop the running game first, then try again.") : nil
    }

    func clearGameCache(_ game: ISOEntry) -> (title: String, message: String?) {
        ("Clear Game Cache", discReadBlockedMessage ?? settings.localized(ARMSX2Bridge.clearCache(forISO: game.bootName)
            ? "The cache of this game is empty now." : "This game could not be recognized, so nothing was deleted."))
    }

    func deleteGameData(_ game: ISOEntry) -> (title: String, message: String?) {
        ("Delete Game Data", discReadBlockedMessage ?? (ARMSX2Bridge.deleteGameData(forISO: game.bootName)
            ? settings.localized(format: "The save states, cheats and settings of %@ are deleted. Its saves on memory cards are still there.", game.displayName)
            : settings.localized("This game could not be recognized, so nothing was deleted.")))
    }

    func deleteGame(_ game: ISOEntry, deleteData: Bool) -> (title: String, message: String?) {
        // Change Disc can put another game's disc in the drive.
        if isRunning(game) || game.discs.contains(ARMSX2Bridge.discInDriveName() ?? "") {
            return ("Delete Game", settings.localized("Stop this game before deleting it."))
        }
        if deleteData, let discReadBlockedMessage {
            return ("Delete Game", discReadBlockedMessage)
        }

        // A playlist's discs go with it, except one in another playlist or outside the app's folder.
        let files = [game.bootName] + game.discs.filter { disc in
            disc != game.bootName && !disc.hasPrefix("/") && !games.contains { $0.id != game.id && $0.discs.contains(disc) }
        }
        let success = files.allSatisfy { ARMSX2Bridge.deleteISO($0, deleteGameData: deleteData && $0 == game.bootName) }
        if success { files.forEach { coverStore.removeManagedCovers(forGameNamed: $0) } }
        loadGames()
        return ("Delete Game", success ? settings.localized("Game deleted.") : settings.localized("Could not delete this game file."))
    }

    func importGames(
        _ urls: [URL],
        preferredDestination: FileImportHandler.ImportDestination = .game,
        allowReplacingExistingFiles: Bool
    ) async -> [FileImportHandler.ImportedGame] {
        let importedGames = await fileImporter.handleURLs(
            urls,
            preferredDestination: preferredDestination,
            allowReplacingExistingFiles: allowReplacingExistingFiles
        )
        loadGames()
        autoDownloadCovers(for: importedGames)
        return importedGames
    }

    func setLinkedDisc(_ disc: ISOEntry?, for game: ISOEntry) {
        ARMSX2Bridge.setLinkedDiscPath(disc?.fileURL?.path ?? disc?.bootName, forELF: game.bootName)
        loadGames()
    }

    func removeCover(for game: ISOEntry) {
        let removed = coverStore.removeManagedCovers(forGameNamed: game.name) > 0
        coverStore.lastCoverMessage = settings.localized(removed ? "Cover removed." : "This game has no cover that can be removed.")
        coverStore.showCoverAlert = true
        loadGames()
    }

    /// Gameplay needs the memory: the list and the scan state go while a game runs.
    func releaseLibraryResourcesForGameplay() {
        coverWorkTask?.cancel()
        coverWorkTask = nil
        gameLibraryActivity.isScrolling = false
        gameLibraryActivity.cancelScheduledReload()
        gameLibraryActivity.cancelLoad()
        games.removeAll(keepingCapacity: false)
        externalCoverAutoDownloadAttemptedIDs.removeAll(keepingCapacity: false)
        GameLibraryRuntimeResources.releaseForGameplay()
    }
}
