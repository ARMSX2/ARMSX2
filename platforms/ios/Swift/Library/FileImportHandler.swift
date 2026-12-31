// FileImportHandler.swift — Handle file import from Open-In / drag & drop
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import Foundation
import UniformTypeIdentifiers
import UIKit

@MainActor
@Observable
final class FileImportHandler {
    static let shared = FileImportHandler()

    struct ImportedGame: Sendable {
        let name: String
        let fileURL: URL
    }

    enum ImportDestination {
        case automatic
        case bios
        case game
        case pnachCheat
    }

    var lastImportMessage: String?
    var showImportAlert = false
    /// The running import, once it takes longer than a moment.
    private(set) var copying: Progress?
    @ObservationIgnored private var lastImport: Task<Void, Never>?
    @ObservationIgnored private var backgroundTask = UIBackgroundTaskIdentifier.invalid

    private nonisolated static let biosExtensionList = ["bin", "rom"]
    private nonisolated static let gameExtensionList = ["iso", "chd", "img", "bin", "mdf", "cso", "zso", "gz", "elf", "m3u"]
    private static let pnachExtensionList = ["pnach"]
    private nonisolated static let biosExtensions = Set(biosExtensionList)
    nonisolated static let gameExtensions = Set(gameExtensionList)
    private static let pnachExtensions = Set(pnachExtensionList)
    private static let biosSizeThreshold: UInt64 = 50 * 1024 * 1024

    // BIOS dumps use loose/non-standard UTTypes on iOS. Keep the picker permissive
    // but include explicit .bin/.rom types so sideloaded Files providers expose them.
    static let biosContentTypes: [UTType] = broaderContentTypes(for: biosExtensionList)
    static let pnachContentTypes: [UTType] = Array(Set([.item, .data, .content, .text, .plainText] + contentTypes(for: pnachExtensionList + ["txt", "patch"])))
    static let pnachImportNeedsGameMessage = "A PNACH file belongs to one game. Start that game first, or hold it in your library, then import the file."
    static let pnachCheatBlockedByHardcoreMessage = "Cheats can't be imported while RetroAchievements Hardcore Mode is on."
    nonisolated static let packedExtensions: Set<String> = ["zip", "7z", "rar"]
    static let packedFileMessage = "ZIP, 7z and RAR files must be unpacked first. Tap the file in the Files app (7z and RAR may need another app), then import the game or BIOS file inside."
    private static let cueFileMessage = "A .cue file does not hold the game. Import the .bin file that belongs to it."

    nonisolated static let gamesInBackupKey = "ARMSX2iOSGamesInBackup"

    private init() {
        Self.applyGamesInBackup()
        guard let name = ImportFileCopier.takeUnfinished() else { return }
        lastImportMessage = String(format: SettingsStore.shared.localized("%@ was not fully copied because ARMSX2 was closed. Import it again."), name)
        showImportAlert = true
    }

    /// Where the library's own games lie: two folders, and straight in Documents.
    nonisolated static func gameLocations(in documents: URL = .documentsDirectory) -> [URL] {
        let files = (try? FileManager.default.contentsOfDirectory(at: documents, includingPropertiesForKeys: nil)) ?? []
        return ["iso", "hostfs"].map { documents.appendingPathComponent($0, isDirectory: true) }
            + files.filter { ARMSX2Bridge.isGameImage(atPath: $0.path) }
    }

    /// The mark on a folder covers every game in it, but a folder that is made again starts without one.
    nonisolated static func applyGamesInBackup() {
        var values = URLResourceValues()
        values.isExcludedFromBackup = UserDefaults.standard.object(forKey: gamesInBackupKey) as? Bool == false
        for var url in gameLocations() { try? url.setResourceValues(values) }
    }

    /// Runs one import at a time. A slow one shows the panel, keeps the screen on and asks iOS for time after the player leaves.
    func withCopyPanel<T: Sendable>(_ work: @escaping @MainActor (Progress) async -> T) async -> T {
        let previous = lastImport
        let running = Task {
            await previous?.value
            let progress = Progress(totalUnitCount: -1)
            let panel = Task {
                while (try? await Task.sleep(for: .milliseconds(500))) != nil, !Task.isCancelled {
                    // Leaving a game turns the screen lock back on.
                    UIApplication.shared.isIdleTimerDisabled = true
                    if copying == nil { copying = progress }
                    guard backgroundTask == .invalid, UIApplication.shared.applicationState == .active else { continue }
                    backgroundTask = UIApplication.shared.beginBackgroundTask(withName: "Import") { [weak self] in
                        self?.endBackgroundTask()
                    }
                }
            }
            let result = await work(progress)
            panel.cancel()
            if copying != nil {
                copying = nil
                UIApplication.shared.isIdleTimerDisabled = (AppState.shared.currentScreen == .playing && !ARMSX2Bridge.isVMPaused()) || ChdConverter.shared.isWorking
                endBackgroundTask()
            }
            return result
        }
        lastImport = Task { _ = await running.value }
        return await running.value
    }

    private func endBackgroundTask() {
        guard backgroundTask != .invalid else { return }
        UIApplication.shared.endBackgroundTask(backgroundTask)
        backgroundTask = .invalid
    }

    /// Files opened from Files or AirDrop, all in one go so the player gets one question and one result.
    func openFiles(_ urls: [URL]) {
        let existing = existingFileNames(for: urls, preferredDestination: .automatic)
        guard !existing.isEmpty else { return importOpened(urls, replacing: false) }
        let settings = SettingsStore.shared
        ControllerPrompt.shared.ask(
            settings.localized("Replace existing files?"),
            message: Self.replacementConfirmationMessage(for: existing),
            actions: [
                .init(title: settings.localized("Keep Existing"), isCancel: true) {
                    self.importOpened(urls.filter { !existing.contains($0.lastPathComponent) }, replacing: false)
                },
                .init(title: settings.localized("Replace"), isDestructive: true) { self.importOpened(urls, replacing: true) },
            ]
        )
    }

    private func importOpened(_ urls: [URL], replacing: Bool) {
        guard !urls.isEmpty else { return }
        Task {
            _ = await GameLibraryModel.shared.importGames(
                urls,
                preferredDestination: .automatic,
                allowReplacingExistingFiles: replacing
            )
        }
    }

    @discardableResult
    func handleURLs(
        _ urls: [URL],
        preferredDestination: ImportDestination,
        allowReplacingExistingFiles: Bool
    ) async -> [ImportedGame] {
        await withCopyPanel { progress in
            await self.importURLs(
                urls,
                preferredDestination: preferredDestination,
                allowReplacingExistingFiles: allowReplacingExistingFiles,
                progress: progress
            )
        }
    }

    private func importURLs(
        _ urls: [URL],
        preferredDestination: ImportDestination,
        allowReplacingExistingFiles: Bool,
        progress: Progress
    ) async -> [ImportedGame] {
        var imported: [String] = []
        var importedGames: [ImportedGame] = []
        var rejected: [String] = []
        var failed: [String] = []

        for url in urls where !progress.isCancelled {
            switch await importFile(
                url,
                preferredDestination: preferredDestination,
                allowReplacingExistingFiles: allowReplacingExistingFiles,
                progress: progress
            ) {
            case .success(let message, let importedGame):
                imported.append(message)
                if let importedGame {
                    importedGames.append(importedGame)
                }
            case .unsupported:
                rejected.append(url.lastPathComponent)
            case .failure(let message):
                if !progress.isCancelled { failed.append(message) }
            }
        }

        for game in importedGames where game.name.lowercased().hasSuffix(".m3u") && M3uPlaylist.discs(atPath: game.fileURL.path).isEmpty {
            let missing = M3uPlaylist.lines(atPath: game.fileURL.path).first ?? game.name
            failed.append("\(game.name): " + String(format: SettingsStore.shared.localized("It can't load because %@ is missing or broken."), missing))
        }

        // The .cue of a game that came along is not a failure.
        rejected.removeAll { file in
            file.lowercased().hasSuffix(".cue") && importedGames.contains { $0.name.hasPrefix((file as NSString).deletingPathExtension) }
        }

        let settings = SettingsStore.shared
        var lines: [String] = []
        if !imported.isEmpty {
            lines.append(imported.count == 1 ? imported[0] : settings.localized(format: "Files imported: %d", imported.count))
        }
        if !rejected.isEmpty {
            lines.append(Self.unsupportedImportMessage(for: rejected, destination: preferredDestination))
        }
        if !failed.isEmpty {
            lines.append(failed.joined(separator: "\n"))
        }

        if lines.isEmpty { lines = [settings.localized("No files imported.")] }
        if showImportAlert, let unread = lastImportMessage { lines.insert(unread, at: 0) }
        presentImportResult(lines.joined(separator: "\n"))
        return importedGames
    }

    func existingFileNames(for urls: [URL], preferredDestination: ImportDestination) -> [String] {
        // Both folders: telling a BIOS from a game means reading a file that may still be in iCloud.
        let folders = preferredDestination == .bios ? ["bios"] : ["iso", "bios"]
        return urls.filter { url in
            folders.contains {
                let destination = URL.documentsDirectory.appendingPathComponent("\($0)/\(url.lastPathComponent)")
                return FileManager.default.fileExists(atPath: destination.path) && !ImportFileCopier.isSameFile(url, destination)
            }
        }.map(\.lastPathComponent)
    }

    static func replacementConfirmationMessage(for fileNames: [String]) -> String {
        let visibleFileNames = fileNames.prefix(3)
        let settings = SettingsStore.shared
        var lines = [settings.localized("These files are already there. Replace overwrites them:"), ""]
        lines.append(contentsOf: visibleFileNames)
        if fileNames.count > visibleFileNames.count {
            lines.append(settings.localized(format: "…and %d more.", fileNames.count - visibleFileNames.count))
        }
        return lines.joined(separator: "\n")
    }

    func presentImportResult(_ message: String) {
        lastImportMessage = message
        showImportAlert = true
        MenuAudioPackManager.shared.playEvent(.uiToast)
    }

    private enum ImportResult {
        case success(String, importedGame: ImportedGame? = nil)
        case unsupported
        case failure(String)
    }

    /// Where a file goes, or nil when it is neither a game nor a BIOS.
    private nonisolated static func target(
        for url: URL,
        preferredDestination: ImportDestination,
        progress: Progress
    ) throws -> (url: URL, category: String)? {
        let ext = url.pathExtension.lowercased()
        let documents = URL.documentsDirectory
        let game = (documents.appendingPathComponent("iso/\(url.lastPathComponent)"), "Game")
        let bios = (documents.appendingPathComponent("bios/\(url.lastPathComponent)"), "BIOS")
        if preferredDestination == .bios {
            return Self.biosExtensions.contains(ext) ? bios : nil
        }
        // A .bin is a CD game, a BIOS or just a part of something.
        if ext == "bin" { try ImportFileCopier.download(url, progress: progress) }
        if Self.gameExtensions.contains(ext), ext != "bin" || ARMSX2Bridge.isGameImage(atPath: url.path) {
            return game
        }
        return Self.biosExtensions.contains(ext) && ARMSX2Bridge.isBIOS(atPath: url.path) ? bios : nil
    }

    private func importFile(
        _ url: URL,
        preferredDestination: ImportDestination,
        allowReplacingExistingFiles: Bool,
        progress: Progress
    ) async -> ImportResult {
        let accessing = url.startAccessingSecurityScopedResource()
        defer { if accessing { url.stopAccessingSecurityScopedResource() } }

        let ext = url.pathExtension.lowercased()
        let fileName = url.lastPathComponent

        if preferredDestination == .pnachCheat || (preferredDestination == .automatic && Self.pnachExtensions.contains(ext)) {
            return importPNACHFile(url, asCheat: true)
        }

        if ext == "p2s", preferredDestination != .bios {
            return await importSaveState(url, progress: progress)
        }

        let target: (url: URL, category: String)?
        do {
            target = try await Task.detached {
                try Self.target(for: url, preferredDestination: preferredDestination, progress: progress)
            }.value
        } catch {
            return .failure("\(fileName): \(error.localizedDescription)")
        }
        guard let (destination, category) = target else {
            NSLog("[ARMSX2 iOS Import] unsupported file: %@", fileName)
            return .unsupported
        }

        if preferredDestination == .bios {
            let attrs = try? FileManager.default.attributesOfItem(atPath: url.path)
            let size = attrs?[.size] as? UInt64 ?? 0
            if size > 0 && size > Self.biosSizeThreshold {
                NSLog("[ARMSX2 iOS Import] rejecting oversized BIOS candidate: %@ size=%llu", fileName, size)
                return .failure(Self.oversizedBIOSImportMessage(for: fileName))
            }
        }

        // Create directory if needed
        try? FileManager.default.createDirectory(at: destination.deletingLastPathComponent(), withIntermediateDirectories: true)
        if category == "Game" { Self.applyGamesInBackup() }

        guard allowReplacingExistingFiles || ImportFileCopier.isSameFile(url, destination)
            || !FileManager.default.fileExists(atPath: destination.path) else {
            return .failure(SettingsStore.shared.localized(format: "%@ is already there. Import it again and choose Replace to overwrite it.", fileName))
        }

        // Copy file
        do {
            try await Task.detached {
                try ImportFileCopier.copy(from: url, to: destination, progress: progress)
            }.value
            if category == "BIOS" {
                BIOSLibraryState.shared.refresh()
                // The question that sent the player to Files has its answer.
                if GameSession.shared.bootDisclaimerOffersBIOS { GameSession.shared.bootDisclaimerMessage = nil }
            }
            NSLog("[ARMSX2 iOS Import] %@ imported: %@ -> %@", category, fileName, destination.path)
            let importedGame = category == "Game" ? ImportedGame(name: fileName, fileURL: destination) : nil
            return .success(SettingsStore.shared.localized(format: category == "Game" ? "Game imported: %@" : "BIOS imported: %@", fileName),
                            importedGame: importedGame)
        } catch let error as ImportFileCopier.NoSpace {
            let missing = ByteCountFormatter.string(fromByteCount: error.missing, countStyle: .file)
            return .failure("\(fileName): " + String(format: SettingsStore.shared.localized("Needs %@ more free space."), missing))
        } catch {
            NSLog("[ARMSX2 iOS Import] failed: %@ -> %@ error=%@", fileName, destination.path, error.localizedDescription)
            return .failure("\(fileName): \(error.localizedDescription)")
        }
    }

    /// The file name says which game the state belongs to, so a renamed one can't be placed.
    private func importSaveState(_ url: URL, progress: Progress) async -> ImportResult {
        let fileName = url.lastPathComponent, settings = SettingsStore.shared
        guard let stem = SaveStateImport.stem(of: fileName) else {
            return .failure("\(fileName): " + settings.localized("Couldn't import that file."))
        }
        let folder = URL(fileURLWithPath: ARMSX2Bridge.saveStateDirectory(), isDirectory: true)
        let outcome = await Task.detached {
            try? ImportFileCopier.download(url, progress: progress)
            return SaveStateImport.copy(url, stem: stem, to: folder)
        }.value
        if case .slot(let slot) = outcome {
            let undo = SaveStateUndoModel.shared
            if case .delete(slot, String(format: "%@.%02d.p2s", stem, slot)) = undo.item?.action { undo.finish() }
            ImportFileCopier.discardCopy(url)
        }
        // An open list of save states would still show the slot as empty.
        NotificationCenter.default.post(name: .ARMSX2iOSRuntimeMenuStateChanged, object: nil)
        let game = GameLibraryModel.shared.games.first { $0.metadata[.serial].map { stem.lowercased().hasPrefix($0.lowercased() + " (") } ?? false }
        let title = game?.displayName ?? stem
        return switch outcome {
        case .slot(let slot): .success("\(title): " + settings.localized(format: "Imported into slot %d.", slot))
        case .full: .failure("\(title): " + settings.localized("All slots are full. Free one, then import."))
        case .failed: .failure("\(fileName): " + settings.localized("Couldn't import that file."))
        }
    }

    private func importPNACHFile(_ url: URL, asCheat: Bool) -> ImportResult {
        let fileName = url.lastPathComponent
        if !Self.pnachExtensions.contains(url.pathExtension.lowercased()) {
            NSLog("[ARMSX2 iOS Import] PNACH file has non-standard extension, attempting text import: %@", fileName)
        }

        guard let name = ARMSX2Bridge.currentGameISOName(), !name.isEmpty else {
            return .failure(Self.pnachImportNeedsGameMessage)
        }

        let accessing = url.startAccessingSecurityScopedResource()
        let data = try? Data(contentsOf: url)
        if accessing { url.stopAccessingSecurityScopedResource() }

        guard let data, let text = (String(data: data, encoding: .utf8) ?? String(data: data, encoding: .ascii)) else {
            return .failure(Self.unreadablePNACHImportMessage(for: fileName))
        }

        // Wrap headerless (legacy) patches so the import stays a distinct, manageable entry
        // instead of being absorbed into an existing section (matches the manager import path).
        let installText = PnachParser.wrappingLegacyPatches(text, header: PatchStore.importLabel(for: url))
        let outcome = PatchStore.shared.writePatch(text: installText, forISO: name, asCheat: asCheat, autoEnable: true, source: .local)
        switch outcome {
        case .success:
            NSLog("[ARMSX2 iOS Import] PNACH imported: %@", fileName)
            return .success(PatchStore.text("PNACH file imported for %@.", (name as NSString).lastPathComponent))
        case .invalid(let reason):
            return .failure(Self.failedPNACHImportMessage(for: fileName, errorDescription: reason))
        case .blockedByHardcore:
            return .failure(Self.pnachCheatBlockedByHardcoreMessage)
        case .noIdentity:
            return .failure(Self.pnachImportNeedsGameMessage)
        case .writeFailed(let reason):
            return .failure(Self.failedPNACHImportMessage(for: fileName, errorDescription: reason))
        }
    }

    static func isUserCancelledPickerError(_ error: Error) -> Bool {
        (error as NSError).code == NSUserCancelledError
    }

    static func failedGamePickerMessage(errorDescription: String) -> String {
        SettingsStore.shared.localized("The games could not be imported.") + "\n" + errorDescription
    }

    static func failedBIOSPickerMessage(errorDescription: String) -> String {
        SettingsStore.shared.localized("The BIOS could not be imported.") + "\n" + errorDescription
    }

    static func failedPNACHPickerMessage(errorDescription: String) -> String {
        PatchStore.text("PNACH import failed. Try importing a text patch for the selected game.\n%@", errorDescription)
    }

    private static func contentTypes(for extensions: [String]) -> [UTType] {
        extensions.map { ext in
            UTType(filenameExtension: ext) ?? UTType(importedAs: "com.armsx2.\(ext)", conformingTo: .data)
        }
    }

    private static func broaderContentTypes(for extensions: [String]) -> [UTType] {
        Array(Set([.item, .data, .content] + contentTypes(for: extensions)))
    }

    private static func unsupportedImportMessage(for fileNames: [String], destination: ImportDestination) -> String {
        let localized = SettingsStore.shared.localized
        let extensions = Set(fileNames.map { ($0 as NSString).pathExtension.lowercased() })
        let reason = if !extensions.isDisjoint(with: packedExtensions) {
            localized(packedFileMessage)
        } else if extensions == ["cue"] {
            localized(cueFileMessage)
        } else {
            switch destination {
            case .game: String(format: localized("Not a supported game image. Try a PS2 game file such as %@:"), formatList(gameExtensionList))
            case .bios: String(format: localized("Not a PS2 BIOS file. Try a BIOS dump such as %@:"), formatList(biosExtensionList))
            case .automatic, .pnachCheat: localized("Could not import. Try the matching Games, BIOS, or PNACH patch option:")
            }
        }
        return ([reason] + fileNames.map { "• \($0)" }).joined(separator: "\n")
    }

    private static func oversizedBIOSImportMessage(for fileName: String) -> String {
        SettingsStore.shared.localized(format: "%@ is too big for a PS2 BIOS. A BIOS is between 1 MB and 50 MB.", fileName)
    }

    private static func unreadablePNACHImportMessage(for fileName: String) -> String {
        PatchStore.text("%@ is not a readable PNACH file.", fileName)
    }

    private static func failedPNACHImportMessage(for fileName: String, errorDescription: String) -> String {
        PatchStore.text("%@ could not be imported. Check that it is a PNACH file for this game.", fileName) + "\n" + PatchStore.text(errorDescription)
    }

    private static func formatList(_ extensions: [String]) -> String {
        let locale = Locale(identifier: SettingsStore.shared.appLanguage.bcp47Code)
        return extensions.map { ".\($0)" }.formatted(.list(type: .or).locale(locale))
    }
}
