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

    private static let biosExtensionList = ["bin", "rom"]
    private nonisolated static let gameExtensionList = ["iso", "chd", "img", "bin", "mdf", "cso", "zso", "gz", "elf"]
    private static let pnachExtensionList = ["pnach"]
    private static let biosExtensions = Set(biosExtensionList)
    nonisolated static let gameExtensions = Set(gameExtensionList)
    private static let pnachExtensions = Set(pnachExtensionList)
    private static let biosSizeThreshold: UInt64 = 50 * 1024 * 1024

    // BIOS dumps use loose/non-standard UTTypes on iOS. Keep the picker permissive
    // but include explicit .bin/.rom types so sideloaded Files providers expose them.
    static let biosContentTypes: [UTType] = broaderContentTypes(for: biosExtensionList)
    static let pnachContentTypes: [UTType] = Array(Set([.item, .data, .content, .text, .plainText] + contentTypes(for: pnachExtensionList + ["txt", "patch"])))
    static let pnachImportNeedsGameMessage = "PNACH patches need to be imported for a specific game. Boot a game first or long-press a game in your library, then import the patch."
    static let pnachCheatBlockedByHardcoreMessage = "PNACH cheat import is blocked while RetroAchievements Hardcore Mode is enabled."
    nonisolated static let packedExtensions: Set<String> = ["zip", "7z", "rar"]
    static let packedFileMessage = "ZIP, 7z and RAR files must be unpacked first. Tap the file in the Files app (7z and RAR may need another app), then import the game or BIOS file inside."
    private static let cueFileMessage = "A .cue file does not hold the game. Import the .bin file that belongs to it."

    private init() {}

    /// Files opened from Files or AirDrop, all in one go so the player gets one question and one result.
    func openFiles(_ urls: [URL]) {
        let existing = existingFileNames(for: urls, preferredDestination: .automatic)
        guard !existing.isEmpty else { return importOpened(urls) }
        let settings = SettingsStore.shared
        ControllerPrompt.shared.ask(
            settings.localized("Replace existing files?"),
            message: Self.replacementConfirmationMessage(for: existing),
            actions: [
                .init(title: settings.localized("Cancel"), isCancel: true) {
                    self.importOpened(urls.filter { !existing.contains($0.lastPathComponent) })
                },
                .init(title: settings.localized("Replace"), isDestructive: true) { self.importOpened(urls) },
            ]
        )
    }

    private func importOpened(_ urls: [URL]) {
        guard !urls.isEmpty else { return }
        let unread = showImportAlert ? lastImportMessage : nil
        _ = GameLibraryModel.shared.importGames(
            urls,
            preferredDestination: .automatic,
            allowReplacingExistingFiles: true
        )
        if let unread, let result = lastImportMessage { lastImportMessage = "\(unread)\n\(result)" }
    }

    @discardableResult
    func handleURLs(
        _ urls: [URL],
        preferredDestination: ImportDestination = .automatic,
        allowReplacingExistingFiles: Bool = true
    ) -> [ImportedGame] {
        importURLs(
            urls,
            preferredDestination: preferredDestination,
            allowReplacingExistingFiles: allowReplacingExistingFiles
        )
    }

    @discardableResult
    func importURLs(
        _ urls: [URL],
        preferredDestination: ImportDestination = .automatic,
        allowReplacingExistingFiles: Bool = true
    ) -> [ImportedGame] {
        var imported: [String] = []
        var importedGames: [ImportedGame] = []
        var rejected: [String] = []
        var failed: [String] = []

        for url in urls {
            switch importFile(
                url,
                preferredDestination: preferredDestination,
                allowReplacingExistingFiles: allowReplacingExistingFiles
            ) {
            case .success(let message, let importedGame):
                imported.append(message)
                if let importedGame {
                    importedGames.append(importedGame)
                }
            case .unsupported:
                rejected.append(url.lastPathComponent)
            case .failure(let message):
                failed.append(message)
            }
        }

        // The .cue of a game that came along is not a failure.
        rejected.removeAll { file in
            file.lowercased().hasSuffix(".cue") && importedGames.contains { $0.name.hasPrefix((file as NSString).deletingPathExtension) }
        }

        var lines: [String] = []
        if !imported.isEmpty {
            lines.append(imported.count == 1 ? imported[0] : "Imported \(imported.count) files.")
        }
        if !rejected.isEmpty {
            lines.append(Self.unsupportedImportMessage(for: rejected, destination: preferredDestination))
        }
        if !failed.isEmpty {
            lines.append(failed.joined(separator: "\n"))
        }

        presentImportResult(lines.isEmpty ? "No files imported." : lines.joined(separator: "\n"))
        return importedGames
    }

    func existingFileNames(for urls: [URL], preferredDestination: ImportDestination) -> [String] {
        var existingFileNames: [String] = []
        var seenFileNames = Set<String>()

        for url in urls {
            guard let destination = target(for: url, preferredDestination: preferredDestination)?.url else { continue }
            let fileName = url.lastPathComponent
            if FileManager.default.fileExists(atPath: destination.path),
               !ImportFileCopier.isSameFile(url, destination),
               seenFileNames.insert(fileName).inserted {
                existingFileNames.append(fileName)
            }
        }
        return existingFileNames
    }

    static func replacementConfirmationMessage(for fileNames: [String]) -> String {
        let visibleFileNames = fileNames.prefix(3)
        var lines = [
            "Some selected files already exist. Replacing them will overwrite the current copies.",
            "",
            fileNames.count == 1 ? "Existing file:" : "Existing files:"
        ]
        lines.append(contentsOf: visibleFileNames)
        if fileNames.count > visibleFileNames.count {
            lines.append("...and \(fileNames.count - visibleFileNames.count) more.")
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
    private func target(for url: URL, preferredDestination: ImportDestination) -> (url: URL, category: String)? {
        let accessing = url.startAccessingSecurityScopedResource()
        defer { if accessing { url.stopAccessingSecurityScopedResource() } }

        let ext = url.pathExtension.lowercased()
        let documents = URL.documentsDirectory
        let game = (documents.appendingPathComponent("iso/\(url.lastPathComponent)"), "Game")
        let bios = (documents.appendingPathComponent("bios/\(url.lastPathComponent)"), "BIOS")
        if preferredDestination == .bios {
            return Self.biosExtensions.contains(ext) ? bios : nil
        }
        // A .bin is a CD game, a BIOS or just a part of something.
        if Self.gameExtensions.contains(ext), ext != "bin" || ARMSX2Bridge.isGameImage(atPath: url.path) {
            return game
        }
        return Self.biosExtensions.contains(ext) && ARMSX2Bridge.isBIOS(atPath: url.path) ? bios : nil
    }

    private func importFile(
        _ url: URL,
        preferredDestination: ImportDestination,
        allowReplacingExistingFiles: Bool
    ) -> ImportResult {
        let accessing = url.startAccessingSecurityScopedResource()
        defer { if accessing { url.stopAccessingSecurityScopedResource() } }

        let ext = url.pathExtension.lowercased()
        let fileName = url.lastPathComponent

        if preferredDestination == .pnachCheat || (preferredDestination == .automatic && Self.pnachExtensions.contains(ext)) {
            return importPNACHFile(url, asCheat: true)
        }

        guard let (destination, category) = target(for: url, preferredDestination: preferredDestination) else {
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

        guard allowReplacingExistingFiles || !FileManager.default.fileExists(atPath: destination.path) else {
            return .failure("\(fileName) already exists. Import it again and choose Replace to overwrite the current copy.")
        }

        // Copy file
        do {
            try ImportFileCopier.copy(from: url, to: destination)
            if category == "BIOS" {
                BIOSLibraryState.shared.refresh()
                // The question that sent the player to Files has its answer.
                if GameSession.shared.bootDisclaimerOffersBIOS { GameSession.shared.bootDisclaimerMessage = nil }
            }
            NSLog("[ARMSX2 iOS Import] %@ imported: %@ -> %@", category, fileName, destination.path)
            let importedGame = category == "Game" ? ImportedGame(name: fileName, fileURL: destination) : nil
            return .success("\(category) imported: \(fileName)", importedGame: importedGame)
        } catch {
            NSLog("[ARMSX2 iOS Import] failed: %@ -> %@ error=%@", fileName, destination.path, error.localizedDescription)
            return .failure("\(fileName): \(error.localizedDescription)")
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
            return .success("PNACH imported for \((name as NSString).lastPathComponent)")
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
        "Game import failed. Try importing a supported PS2 game image.\n\(errorDescription)"
    }

    static func failedBIOSPickerMessage(errorDescription: String) -> String {
        "BIOS import failed. Try importing a PS2 BIOS dump.\n\(errorDescription)"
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
        "This file is too large to be a normal PS2 BIOS dump: \(fileName). Try importing a BIOS dump between 1 MB and 50 MB, usually \(formatList(biosExtensionList))."
    }

    private static func unreadablePNACHImportMessage(for fileName: String) -> String {
        "\(fileName) is not a readable PNACH patch. PNACH patches need to be UTF-8 or ASCII text."
    }

    private static func failedPNACHImportMessage(for fileName: String, errorDescription: String) -> String {
        "PNACH import failed for \(fileName). Check that this is a text patch for the selected game.\n\(errorDescription)"
    }

    private static func formatList(_ extensions: [String]) -> String {
        let locale = Locale(identifier: SettingsStore.shared.appLanguage.bcp47Code)
        return extensions.map { ".\($0)" }.formatted(.list(type: .or).locale(locale))
    }
}
