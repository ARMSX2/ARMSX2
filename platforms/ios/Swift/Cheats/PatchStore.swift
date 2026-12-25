// PatchStore.swift — Cheats & Patches Manager store
// SPDX-License-Identifier: GPL-3.0+
//
// Non-destructive manager: preserves raw .pnach files, lists parsed entries, and toggles
// labeled entries through the existing PCSX2 per-game INI enable lists ([Cheats]/Enable and
// [Patches]/Enable) plus reloadPatches(). The core enable list is the source of truth for
// on/off state; the sidecar only records where an installed file came from.

import Foundation
import SwiftUI

@MainActor
@Observable
final class PatchStore {
    static let shared = PatchStore()

    static let cheatsSection = "Cheats"
    static let patchesSection = "Patches"
    static let enableKey = "Enable"
    nonisolated static let defaultPatchDatabaseURLTemplate = "https://raw.githubusercontent.com/PCSX2/pcsx2_patches/main/patches/${serial}_${crc}.pnach"
    nonisolated static let defaultCheatDatabaseURLTemplate = "https://raw.githubusercontent.com/xs1l3n7x/pcsx2_cheats_collection/main/cheats/${serial}_${crc}.pnach"
    nonisolated static let defaultUltraWidescreenPatchURLTemplate = "https://raw.githubusercontent.com/henyckma/ARMSX2-UltraWidescreen-NaturalVision/main/patches/${serial}_${crc}.pnach"

    // Bundled template lists. Both patch DBs install into the same serial_CRC.pnach file,
    // so PCSX2 still scans a single merged file with no core changes.
    nonisolated static let bundledPatchDatabaseTemplates = [
        defaultPatchDatabaseURLTemplate,
        defaultUltraWidescreenPatchURLTemplate,
    ]
    nonisolated static let bundledCheatDatabaseTemplates = [
        defaultCheatDatabaseURLTemplate,
    ]

    private static let patchDatabaseURLTemplateKey = "ARMSX2iOSPatchURLTemplate"
    private static let cheatDatabaseURLTemplateKey = "ARMSX2iOSCheatURLTemplate"

    enum InstallOutcome {
        case success
        case invalid(String)
        case blockedByHardcore
        case noIdentity
        case writeFailed(String)

        var isSuccess: Bool {
            if case .success = self { return true }
            return false
        }

        @MainActor var message: String {
            switch self {
            case .success: return text("Patch installed. Some changes apply after you restart the game.")
            case .invalid(let reason): return text("This is not a valid patch: %@", text(reason))
            case .blockedByHardcore: return text("Enabling cheats and patches is blocked while RetroAchievements Hardcore Mode is enabled.")
            case .noIdentity: return text("ARMSX2 could not find a safe patch location for this game.")
            case .writeFailed(let reason): return text("Could not save the patch: %@", reason)
            }
        }
    }

    /// A message in the app's language.
    static func text(_ key: String, _ values: CVarArg...) -> String {
        String(format: SettingsStore.shared.localized(key), arguments: values)
    }

    private let fileManager = FileManager.default

    // Current game (manager UI context)
    private(set) var isoName: String = ""
    private(set) var launchContext: CheatsPatchesLaunchContext = .library
    private(set) var identityState: PatchIdentityState = .libraryAwaitingFirstLaunch
    private(set) var hasGameIdentity: Bool = false
    private(set) var canManageInstalledFiles: Bool = false
    private(set) var installed: [PatchEntry] = []
    private(set) var lastMessage: String?
    private(set) var lastMessageKind: PatchFeedbackKind = .information
    private(set) var showMessage = false
    /// A download's message shows beside its button: true for cheats, false for patches, nil at the top.
    private(set) var messageBesideCheats: Bool?
    var isDownloading = false
    /// What the database has for this game, while the player picks from it.
    var offers: [PatchOffer] = []

    var currentSerial = ""
    var currentCRC = ""
    var currentTitle = ""
    var presentationGeneration: UInt64 = 0

    var patchDatabaseURLTemplates: [String] {
        get {
            let defaults = UserDefaults.standard
            if defaults.object(forKey: Self.patchDatabaseURLTemplateKey) != nil {
                // Backward compat: the legacy key may hold a single String or a new array.
                if let arr = defaults.stringArray(forKey: Self.patchDatabaseURLTemplateKey), !arr.isEmpty {
                    return arr
                }
                // Migrate a legacy single-string value into a one-element list.
                if let single = defaults.string(forKey: Self.patchDatabaseURLTemplateKey), !single.isEmpty {
                    return [single]
                }
            }
            return Self.bundledPatchDatabaseTemplates
        }
        set {
            let cleaned = newValue
                .map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
                .filter { !$0.isEmpty }
            UserDefaults.standard.set(cleaned, forKey: Self.patchDatabaseURLTemplateKey)
        }
    }

    var cheatDatabaseURLTemplates: [String] {
        get {
            let defaults = UserDefaults.standard
            if defaults.object(forKey: Self.cheatDatabaseURLTemplateKey) != nil {
                if let arr = defaults.stringArray(forKey: Self.cheatDatabaseURLTemplateKey), !arr.isEmpty {
                    return arr
                }
                if let single = defaults.string(forKey: Self.cheatDatabaseURLTemplateKey), !single.isEmpty {
                    return [single]
                }
            }
            return Self.bundledCheatDatabaseTemplates
        }
        set {
            let cleaned = newValue
                .map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
                .filter { !$0.isEmpty }
            UserDefaults.standard.set(cleaned, forKey: Self.cheatDatabaseURLTemplateKey)
        }
    }

    var hasConfiguredPatchDatabase: Bool {
        patchDatabaseURLTemplates.contains { Self.isConfiguredDatabaseTemplate($0) }
    }

    var hasConfiguredCheatDatabase: Bool {
        cheatDatabaseURLTemplates.contains { Self.isConfiguredDatabaseTemplate($0) }
    }

    private init() {}

    /// Invalidates presentation work and discards manager-only metadata. Installed files and
    /// persisted preferences remain untouched; the native runtime separately unloads patches.
    func releasePresentationResources() {
        presentationGeneration &+= 1
        isoName = ""
        launchContext = .library
        identityState = .libraryAwaitingFirstLaunch
        hasGameIdentity = false
        canManageInstalledFiles = false
        installed.removeAll(keepingCapacity: false)
        lastMessage = nil
        lastMessageKind = .information
        showMessage = false
        isDownloading = false
        offers = []
        currentSerial = ""
        currentCRC = ""
        currentTitle = ""
    }

    // MARK: - Hardcore

    /// True when Hardcore Mode is actually in force, which is the only state the core refuses
    /// pnach content in. Every gate down there keys on IsHardcoreModeActive, so the preference
    /// on its own must not count: Hardcore only arms on a reset, and until it does the entries
    /// carry on applying no matter what this screen says about them.
    static func hardcoreBlocksPnachContent() -> Bool {
        let state = ARMSX2Bridge.retroAchievementsState()
        let active = (state[.hardcoreActive] as? NSNumber)?.boolValue ?? false
        return active || ARMSX2Bridge.isRetroAchievementsHardcoreActive()
    }

    /// Hardcore is switched on but has not taken hold yet, because it only arms when a game
    /// boots. Everything below is still live until then, and saying nothing is how people end
    /// up believing a cheat beat Hardcore.
    static func hardcorePendingRestart() -> Bool {
        guard !hardcoreBlocksPnachContent() else { return false }
        let state = ARMSX2Bridge.retroAchievementsState()
        return (state[.hardcorePreference] as? NSNumber)?.boolValue ?? false
    }

    /// Presentation patches that stay legal under Hardcore: widescreen and 60fps from a
    /// trusted patch database. Trust anchors on `isCheat` (file location) first, then narrows
    /// by category and source — category never promotes a cheat. User-imported files are never
    /// exempt, even when tagged 60fps, so a misplaced cheat can't slip through.
    static func hardcoreAllowsPatch(_ entry: PatchEntry) -> Bool {
        hardcoreAllowsPatch(isCheat: entry.isCheat, category: entry.category, source: entry.source, sourceDetail: entry.sourceDetail)
    }

    /// Primitives form of `hardcoreAllowsPatch(_:)`, for sites that have a parsed draft and a
    /// source provenance but not yet a full `PatchEntry` (e.g. during import auto-enable).
    static func hardcoreAllowsPatch(isCheat: Bool, category: PatchCategory, source: PatchSource, sourceDetail: String?) -> Bool {
        guard !isCheat,
              source == .database,
              category == .widescreen || category == .fps60,
              let detail = sourceDetail else { return false }
        return detail == PatchSource.databaseName(forTemplate: defaultPatchDatabaseURLTemplate)
            || detail == PatchSource.databaseName(forTemplate: defaultUltraWidescreenPatchURLTemplate)
    }

    /// Whether `entry` can be toggled on while Hardcore is active. Exempt presentation patches
    /// toggle freely; everything else is blocked from off→on but may still be turned off.
    static func hardcorePermitsEnable(_ entry: PatchEntry) -> Bool {
        !hardcoreBlocksPnachContent() || hardcoreAllowsPatch(entry)
    }

    // MARK: - Load installed

    func loadInstalled(forISO iso: String, launchContext: CheatsPatchesLaunchContext? = nil) {
        isoName = iso
        if let launchContext { self.launchContext = launchContext }

        let info: [ARMSX2PerGameKey: Any]
        switch self.launchContext {
        case .library:
            info = ARMSX2Bridge.gameSettings(forISO: iso)
        case .inGame:
            guard let runtimeInfo = ARMSX2Bridge.gameSettingsForCurrentGame() else {
                currentSerial = ""
                currentCRC = ""
                currentTitle = (iso as NSString).lastPathComponent
                hasGameIdentity = false
                canManageInstalledFiles = hasManagedPath(forISO: iso)
                identityState = .inGameLoading
                installed = canManageInstalledFiles ? readInstalledEntries(forISO: iso) : []
                return
            }
            info = runtimeInfo
        }

        let crcString = (info[.crc] as? String) ?? ""
        currentCRC = Self.formattedCRC(crcString)
        currentSerial = PadLayoutGameIdentity.normalizedSerial(info[.serial] as? String)
        let metadataTitle = self.launchContext == .library
            ? ARMSX2Bridge.gameMetadata(forISO: iso)[.title]
            : nil
        currentTitle = (metadataTitle ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        if currentTitle.isEmpty { currentTitle = (iso as NSString).lastPathComponent }
        hasGameIdentity = !currentCRC.isEmpty
        identityState = hasGameIdentity
            ? .known(crc: currentCRC)
            : self.launchContext == .inGame ? .inGameUnavailable
            : GameSession.shared.holdsDiscReader ? .libraryDuringGame : .libraryAwaitingFirstLaunch
        canManageInstalledFiles = hasManagedPath(forISO: iso)
        installed = canManageInstalledFiles ? readInstalledEntries(forISO: iso) : []
    }

    private func readInstalledEntries(forISO iso: String) -> [PatchEntry] {
        let enabledCheats = enableList(forISO: iso, isCheat: true)
        let enabledPatches = enableList(forISO: iso, isCheat: false)

        var entries: [PatchEntry] = []
        for isCheat in [true, false] {
            guard let path = managedPath(forISO: iso, asCheat: isCheat),
                  !path.isEmpty,
                  fileManager.fileExists(atPath: path) else { continue }
            let fileName = (path as NSString).lastPathComponent
            let originPair = sidecarSourceRaw(forISO: iso, fileName: fileName) ?? (source: .installed, detail: nil)
            let origin = originPair.source
            let originDetail = originPair.detail

            guard let text = try? String(contentsOfFile: path, encoding: .utf8) else {
                entries.append(unparseableEntry(path: path, isCheat: isCheat, origin: origin, detail: originDetail))
                continue
            }

            switch PnachParser.parse(text) {
            case .invalid:
                entries.append(unparseableEntry(path: path, isCheat: isCheat, origin: origin, detail: originDetail))
            case .valid(let parsed):
                let enabledNames = isCheat ? enabledCheats : enabledPatches
                for parsedEntry in parsed {
                    let enabled = parsedEntry.isLegacy
                        ? true
                        : enabledNames.contains(where: { $0.caseInsensitiveCompare(parsedEntry.name) == .orderedSame })
                    entries.append(PatchEntry(
                        id: "\(path)|\(parsedEntry.id)",
                        name: parsedEntry.name,
                        summary: parsedEntry.summary,
                        category: parsedEntry.category,
                        source: origin,
                        isCheat: isCheat,
                        isLegacy: parsedEntry.isLegacy,
                        enabled: enabled,
                        sourceDetail: originDetail
                    ))
                }
            }
        }

        return entries.sorted(by: PatchEntry.displayOrdered)
    }

    private func managedPath(forISO iso: String, asCheat: Bool) -> String? {
        let target = (launchContext == .inGame && iso == isoName) ? nil : iso
        return ARMSX2Bridge.pnachPath(forISO: target, asCheat: asCheat)
    }

    private func hasManagedPath(forISO iso: String) -> Bool {
        guard !iso.isEmpty || launchContext == .inGame else { return false }
        return [true, false].contains { isCheat in
            guard let path = managedPath(forISO: iso, asCheat: isCheat) else { return false }
            return !path.isEmpty
        }
    }

    private func hasUsableManagedPath(forISO iso: String) -> Bool {
        iso == isoName ? canManageInstalledFiles : hasManagedPath(forISO: iso)
    }

    private func unparseableEntry(path: String, isCheat: Bool, origin: PatchSource, detail: String? = nil) -> PatchEntry {
        PatchEntry(
            id: "\(path)|legacy",
            name: "",
            summary: "Installed patch file",
            category: isCheat ? .cheats : .other,
            source: origin,
            isCheat: isCheat,
            isLegacy: true,
            enabled: true,
            sourceDetail: detail
        )
    }

    // MARK: - Toggle (non-destructive: writes the per-game enable list only)

    func toggle(_ entry: PatchEntry) {
        guard canManageInstalledFiles, !entry.isLegacy, !entry.name.isEmpty else {
            if entry.isLegacy {
                applyFeedback(Self.text("Legacy patches are managed by removing or reinstalling the file."))
            }
            return
        }

        var names = enableList(forISO: isoName, isCheat: entry.isCheat)
        if let index = names.firstIndex(where: { $0.caseInsensitiveCompare(entry.name) == .orderedSame }) {
            names.remove(at: index)
        } else {
            if !Self.hardcorePermitsEnable(entry) {
                applyFeedback(InstallOutcome.blockedByHardcore.message, kind: .error)
                return
            }
            names.append(entry.name)
        }
        setEnableList(names, forISO: isoName, isCheat: entry.isCheat)

        if entry.isCheat {
            SettingsStore.shared.enableCheats = true
        }
        ARMSX2Bridge.reloadPatches()
        loadInstalled(forISO: isoName, launchContext: launchContext)
    }

    var canEnableAll: Bool {
        installed.contains { entry in
            !entry.isLegacy && !entry.name.isEmpty && !entry.enabled && Self.hardcorePermitsEnable(entry)
        }
    }

    var canDisableAll: Bool {
        installed.contains { !$0.isLegacy && !$0.name.isEmpty && $0.enabled }
    }

    func setAllNamedEntries(enabled: Bool) {
        guard canManageInstalledFiles else { return }

        let hcBlocks = Self.hardcoreBlocksPnachContent()
        let existingPatch = enabled ? enableList(forISO: isoName, isCheat: false) : []
        let existingCheat = enabled ? enableList(forISO: isoName, isCheat: true) : []
        // Under Hardcore, only exempt patches may be newly enabled, but entries already in the
        // list are preserved so they reapply once Hardcore is off. Cheats never enable under HC.
        let patchNames = enabled
            ? installed.filter { !$0.isCheat && !$0.isLegacy && !$0.name.isEmpty && (!hcBlocks || Self.hardcoreAllowsPatch($0)) }.map(\.name) + (hcBlocks ? existingPatch : [])
            : []
        let cheatNames = enabled
            ? installed.filter { $0.isCheat && !$0.isLegacy && !$0.name.isEmpty && !hcBlocks }.map(\.name) + (hcBlocks ? existingCheat : [])
            : []
        var seenP = Set<String>()
        let mergedPatch = patchNames.filter { seenP.insert($0.lowercased()).inserted }
        var seenC = Set<String>()
        let mergedCheat = cheatNames.filter { seenC.insert($0.lowercased()).inserted }
        setEnableList(mergedPatch, forISO: isoName, isCheat: false)
        setEnableList(mergedCheat, forISO: isoName, isCheat: true)
        if !mergedCheat.isEmpty {
            SettingsStore.shared.enableCheats = true
        }
        ARMSX2Bridge.reloadPatches()
        loadInstalled(forISO: isoName, launchContext: launchContext)
    }

    // MARK: - Remove

    func removeInstalledFile(asCheat: Bool) {
        guard canManageInstalledFiles else { return }
        guard let path = managedPath(forISO: isoName, asCheat: asCheat), !path.isEmpty else { return }
        let fileName = (path as NSString).lastPathComponent
        do {
            try fileManager.removeItem(atPath: path)
        } catch {
            applyFeedback(Self.text("Could not remove the patch file: %@", error.localizedDescription), kind: .error)
            return
        }
        setEnableList([], forISO: isoName, isCheat: asCheat)
        clearSidecar(forISO: isoName, fileName: fileName)
        ARMSX2Bridge.reloadPatches()
        loadInstalled(forISO: isoName, launchContext: launchContext)
        applyFeedback(Self.text("Installed file removed."), kind: .success)
    }

    func removeAllInstalled() {
        guard canManageInstalledFiles else { return }
        for isCheat in [true, false] {
            if let path = managedPath(forISO: isoName, asCheat: isCheat), !path.isEmpty {
                let fileName = (path as NSString).lastPathComponent
                try? fileManager.removeItem(atPath: path)
                clearSidecar(forISO: isoName, fileName: fileName)
            }
        }
        setEnableList([], forISO: isoName, isCheat: true)
        setEnableList([], forISO: isoName, isCheat: false)
        ARMSX2Bridge.reloadPatches()
        loadInstalled(forISO: isoName, launchContext: launchContext)
        applyFeedback(Self.text("All installed patches removed."), kind: .success)
    }

    /// Removes a single named entry's lines from its .pnach file, preserving every other entry.
    /// Legacy (unnamed) entries cannot be targeted individually and stay on the file-level path.
    func removeEntry(_ entry: PatchEntry) {
        guard canManageInstalledFiles, !entry.isLegacy, !entry.name.isEmpty else {
            if entry.isLegacy {
                applyFeedback(Self.text("Legacy patches are managed by removing or reinstalling the file."))
            }
            return
        }
        guard let path = managedPath(forISO: isoName, asCheat: entry.isCheat),
              !path.isEmpty,
              fileManager.fileExists(atPath: path),
              let text = try? String(contentsOfFile: path, encoding: .utf8) else {
            applyFeedback(Self.text("Could not read the patch file to remove this entry."), kind: .error)
            return
        }
        guard let draftIndex = Self.draftIndex(forEntryID: entry.id) else {
            applyFeedback(Self.text("This entry could not be found in the file."), kind: .error)
            return
        }
        guard let rewritten = PnachParser.removingDraftBlock(text, draftIndex: draftIndex) else {
            applyFeedback(Self.text("This entry could not be found in the file."), kind: .error)
            return
        }
        do {
            try writeManaged(text: rewritten, to: path)
        } catch {
            applyFeedback(InstallOutcome.writeFailed(error.localizedDescription).message, kind: .error)
            return
        }

        var names = enableList(forISO: isoName, isCheat: entry.isCheat)
        names.removeAll { $0.caseInsensitiveCompare(entry.name) == .orderedSame }
        setEnableList(names, forISO: isoName, isCheat: entry.isCheat)

        ARMSX2Bridge.reloadPatches()
        loadInstalled(forISO: isoName, launchContext: launchContext)
        applyFeedback(Self.text(entry.isCheat ? "Entry removed from the cheat file." : "Entry removed from the patch file."), kind: .success)
    }

    /// Extracts the draft index from a `PatchEntry.id` of the form "<path>|entry-N" or
    /// "<path>|legacy-N", matching the suffix `PnachParser` assigns.
    private static func draftIndex(forEntryID id: String) -> Int? {
        let token = id.components(separatedBy: "|").last ?? id
        guard let number = token.split(separator: "-").last.flatMap({ Int($0) }) else { return nil }
        return number
    }

    // MARK: - Install (shared by import and download; pure, takes an explicit ISO)

    func writePatch(text: String, forISO iso: String, asCheat: Bool, autoEnable: Bool, source: PatchSource, sourceDetail: String? = nil) -> InstallOutcome {
        guard hasUsableManagedPath(forISO: iso) else { return .noIdentity }

        let parsed: [ParsedPatchEntry]
        switch PnachParser.parse(text) {
        case .invalid(let reason): return .invalid(reason)
        case .valid(let entries): parsed = entries
        }

        guard let path = managedPath(forISO: iso, asCheat: asCheat), !path.isEmpty else {
            return .noIdentity
        }

        // Merge: when a valid file already exists, combine the new text with it so custom and
        // database entries coexist. Named blocks shared with the existing file replace the old
        // ones (update) instead of duplicating; new names are appended. A blank or unparseable
        // existing file falls back to a plain write (writeManaged still backs the old one up).
        var combinedText = text
        var existingEnabled: [String] = []
        var didMerge = false
        if fileManager.fileExists(atPath: path),
           let existing = try? String(contentsOfFile: path, encoding: .utf8),
           !existing.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty,
           case .valid = PnachParser.parse(existing) {
            combinedText = PnachParser.merging(existing: existing, new: text)
            existingEnabled = enableList(forISO: iso, isCheat: asCheat)
            didMerge = true
        }

        do {
            try writeManaged(text: combinedText, to: path)
        } catch {
            return .writeFailed(error.localizedDescription)
        }

        let fileName = (path as NSString).lastPathComponent
        if didMerge {
            // Preserve the file's original origin; only record a source if none exists yet, so
            // appending to a known file does not silently relabel where it came from.
            if sidecarSource(forISO: iso, fileName: fileName) == nil {
                recordSidecar(forISO: iso, fileName: fileName, source: source, detail: sourceDetail)
            }
        } else {
            recordSidecar(forISO: iso, fileName: fileName, source: source, detail: sourceDetail)
        }

        let newNames = parsed.filter { !$0.name.isEmpty }.map(\.name)
        // Under RetroAchievements Hardcore Mode only exempt presentation patches auto-enable;
        // everything else is written but left disabled, to be enabled later. Cheats never
        // auto-enable under Hardcore. Enabling is also gated in `toggle`.
        let hcBlocks = Self.hardcoreBlocksPnachContent()
        let effectiveAutoEnable = autoEnable && (!hcBlocks || !asCheat)
        let merged: [String]
        if effectiveAutoEnable {
            var seen = Set<String>()
            let autoEnableable: [String]
            if hcBlocks {
                // Only exempt (presentation, db-trusted) entries may join the enable list.
                autoEnableable = parsed.filter { !$0.name.isEmpty && Self.hardcoreAllowsPatch(isCheat: asCheat, category: $0.category, source: source, sourceDetail: sourceDetail) }.map(\.name)
            } else {
                autoEnableable = newNames
            }
            merged = (existingEnabled + autoEnableable).filter { seen.insert($0.lowercased()).inserted }
        } else {
            merged = existingEnabled
        }
        setEnableList(merged, forISO: iso, isCheat: asCheat)
        if asCheat {
            SettingsStore.shared.enableCheats = true
        }
        ARMSX2Bridge.reloadPatches()
        return .success
    }

    @discardableResult
    func importURLs(_ urls: [URL], forISO iso: String, asCheat: Bool) -> String {
        guard hasUsableManagedPath(forISO: iso) else {
            applyFeedback(InstallOutcome.noIdentity.message, kind: .error)
            return InstallOutcome.noIdentity.message
        }

        var messages: [String] = []
        var anySuccess = false
        for url in urls {
            let accessing = url.startAccessingSecurityScopedResource()
            let patchText = readText(from: url)
            if accessing { url.stopAccessingSecurityScopedResource() }
            guard let patchText else {
                messages.append(Self.text("%@ could not be read as text.", url.lastPathComponent))
                continue
            }
            // Wrap headerless (legacy) patches in a named section so the import stays a
            // distinct, manageable entry instead of being absorbed into an existing section.
            let installText = PnachParser.wrappingLegacyPatches(patchText, header: Self.importLabel(for: url))
            let outcome = writePatch(text: installText, forISO: iso, asCheat: asCheat, autoEnable: true, source: .local)
            if outcome.isSuccess {
                messages.append(Self.text("Imported %@.", url.lastPathComponent))
                anySuccess = true
            } else {
                messages.append("\(url.lastPathComponent): \(outcome.message)")
            }
        }

        if anySuccess {
            // Refresh the installed list so imported entries appear immediately.
            loadInstalled(forISO: iso, launchContext: launchContext)
        }
        let result = messages.isEmpty ? Self.text("No patches imported.") : messages.joined(separator: "\n")
        applyFeedback(
            anySuccess ? Self.text("Import complete.\n%@\nSome changes apply after you restart the game.", result) : result,
            kind: anySuccess ? .success : .error
        )
        return result
    }

    private func readText(from url: URL) -> String? {
        guard let data = try? Data(contentsOf: url) else { return nil }
        return String(data: data, encoding: .utf8) ?? String(data: data, encoding: .ascii)
    }

    nonisolated static func importLabel(for url: URL) -> String {
        let raw = (url.lastPathComponent as NSString).deletingPathExtension
            .replacingOccurrences(of: "[", with: "(")
            .replacingOccurrences(of: "]", with: ")")
            .replacingOccurrences(of: "\n", with: " ")
            .replacingOccurrences(of: "\r", with: " ")
            .trimmingCharacters(in: .whitespacesAndNewlines)
        return raw.isEmpty ? "Imported" : String(raw.prefix(48))
    }

    // MARK: - Managed write (backup + atomic)

    private func writeManaged(text: String, to path: String) throws {
        let url = URL(fileURLWithPath: path)
        let directory = url.deletingLastPathComponent()
        try fileManager.createDirectory(at: directory, withIntermediateDirectories: true)

        var normalized = text
            .replacingOccurrences(of: "\r\n", with: "\n")
            .replacingOccurrences(of: "\r", with: "\n")
        if !normalized.hasSuffix("\n") { normalized.append("\n") }

        // Stage to a temp file so the original is touched only on success.
        let temp = directory.appendingPathComponent("\(url.lastPathComponent).download")
        if fileManager.fileExists(atPath: temp.path) { try fileManager.removeItem(at: temp) }
        try normalized.write(to: temp, atomically: true, encoding: .utf8)

        // Back up the existing file with a fresh copy each write, before replacing it. A
        // failed backup aborts here so the original is never destroyed without a recovery copy.
        if fileManager.fileExists(atPath: path) {
            let backup = backupURL(for: url)
            if fileManager.fileExists(atPath: backup.path) { try fileManager.removeItem(at: backup) }
            try fileManager.copyItem(at: url, to: backup)
            try fileManager.removeItem(at: url)
        }

        try fileManager.moveItem(at: temp, to: url)
    }

    private func backupURL(for url: URL) -> URL {
        let directory = url.deletingLastPathComponent().appendingPathComponent(".backup", isDirectory: true)
        try? fileManager.createDirectory(at: directory, withIntermediateDirectories: true)
        return directory.appendingPathComponent("\(url.lastPathComponent).bak")
    }

    // MARK: - Enable list helpers

    private func enableList(forISO iso: String, isCheat: Bool) -> [String] {
        let section = isCheat ? Self.cheatsSection : Self.patchesSection
        let target = (launchContext == .inGame && iso == isoName) ? nil : iso
        return ARMSX2Bridge.patchEnableList(forISO: target, section: section, key: Self.enableKey)
    }

    private func setEnableList(_ names: [String], forISO iso: String, isCheat: Bool) {
        let section = isCheat ? Self.cheatsSection : Self.patchesSection
        let target = (launchContext == .inGame && iso == isoName) ? nil : iso
        ARMSX2Bridge.setPatchEnableList(names, forISO: target, section: section, key: Self.enableKey)
    }

    // MARK: - Sidecar (records only the origin of an installed file)

    private static let sidecarFilename = "CheatsMetadata.json"

    private var sidecarURL: URL {
        let base = URL.applicationSupportDirectory
        let directory = base.appendingPathComponent("ARMSX2", isDirectory: true)
        try? fileManager.createDirectory(at: directory, withIntermediateDirectories: true)
        return directory.appendingPathComponent(Self.sidecarFilename)
    }

    private struct PatchSidecar: Codable {
        var schemaVersion: Int = 1
        var games: [String: [String: String]] = [:]
    }

    private func loadSidecar() -> PatchSidecar {
        guard let data = try? Data(contentsOf: sidecarURL) else { return PatchSidecar() }
        return (try? JSONDecoder().decode(PatchSidecar.self, from: data)) ?? PatchSidecar()
    }

    private func saveSidecar(_ sidecar: PatchSidecar) {
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        do {
            try encoder.encode(sidecar).write(to: sidecarURL, options: .atomic)
        } catch {
            NSLog("[ARMSX2 iOS Patches] sidecar save failed: %@", error.localizedDescription)
        }
    }

    private func gameID(forISO iso: String) -> String {
        if launchContext == .inGame && iso == isoName && !currentCRC.isEmpty {
            return "\(currentSerial.uppercased())|\(currentCRC)"
        }
        let info = ARMSX2Bridge.gameSettings(forISO: iso)
        let serial = ((info[.serial] as? String) ?? "").uppercased()
        let crc = PadLayoutGameIdentity.normalizedCRC((info[.crc] as? String))
        return "\(serial)|\(crc)"
    }

    // Reads the sidecar raw value and returns both the resolved source case and any DB
    // name suffix ("database:PCSX2 database" -> (.database, "PCSX2 database")). Older
    // sidecars stored a bare raw value, which still parses.
    private func sidecarSourceRaw(forISO iso: String, fileName: String) -> (source: PatchSource, detail: String?)? {
        guard let raw = loadSidecar().games[gameID(forISO: iso)]?[fileName] else { return nil }
        let parts = raw.split(separator: ":", maxSplits: 1).map(String.init)
        guard let head = parts.first, let source = PatchSource(rawValue: head) else { return nil }
        let detail = parts.count > 1 ? parts[1] : nil
        return (source, detail)
    }

    private func sidecarSource(forISO iso: String, fileName: String) -> PatchSource? {
        sidecarSourceRaw(forISO: iso, fileName: fileName)?.source
    }

    private func recordSidecar(forISO iso: String, fileName: String, source: PatchSource, detail: String? = nil) {
        var sidecar = loadSidecar()
        let id = gameID(forISO: iso)
        var perGame = sidecar.games[id] ?? [:]
        if source == .database, let detail, !detail.isEmpty {
            perGame[fileName] = "\(source.rawValue):\(detail)"
        } else {
            perGame[fileName] = source.rawValue
        }
        sidecar.games[id] = perGame
        saveSidecar(sidecar)
    }

    private func clearSidecar(forISO iso: String, fileName: String) {
        var sidecar = loadSidecar()
        let id = gameID(forISO: iso)
        var perGame = sidecar.games[id] ?? [:]
        perGame.removeValue(forKey: fileName)
        if perGame.isEmpty {
            sidecar.games.removeValue(forKey: id)
        } else {
            sidecar.games[id] = perGame
        }
        saveSidecar(sidecar)
    }

    // MARK: - UI messaging

    func dismissMessage() {
        showMessage = false
        lastMessage = nil
    }

    func applyFeedback(_ message: String, kind: PatchFeedbackKind = .information, beside cheats: Bool? = nil) {
        lastMessage = message
        lastMessageKind = kind
        messageBesideCheats = cheats
        showMessage = true
    }
}

#if ARMSX2_PS2_MODE
// MARK: - Whole files, for PS2 Mode

extension PatchStore {
    /// The open game's patch or cheat file as it is; nil without one.
    func fileText(asCheat: Bool) -> String? {
        managedPath(forISO: isoName, asCheat: asCheat).flatMap { Self.text(of: URL(fileURLWithPath: $0)) }
    }

    /// Older files are often not UTF-8; Latin-1 reads any of them.
    nonisolated static func text(of file: URL) -> String? {
        (try? Data(contentsOf: file)).flatMap { String(data: $0, encoding: .utf8) ?? String(data: $0, encoding: .isoLatin1) }
    }

    /// Puts `text` in that file's place, keeping a backup. What is switched on stays so; new entries start off.
    func replaceFile(with text: String, asCheat: Bool) -> InstallOutcome {
        guard canManageInstalledFiles, let path = managedPath(forISO: isoName, asCheat: asCheat), !path.isEmpty else { return .noIdentity }
        if case .invalid(let reason) = PnachParser.parse(text) { return .invalid(reason) }
        // One that is there but can't be read was never shown, so it isn't written over.
        guard !fileManager.fileExists(atPath: path) || fileText(asCheat: asCheat) != nil else { return .writeFailed((path as NSString).lastPathComponent) }
        do { try writeManaged(text: text, to: path) } catch { return .writeFailed(error.localizedDescription) }
        // Written by hand from here on, so no database vouches for it any more.
        recordSidecar(forISO: isoName, fileName: (path as NSString).lastPathComponent, source: .local)
        ARMSX2Bridge.reloadPatches()
        loadInstalled(forISO: isoName, launchContext: launchContext)
        return .success
    }

    /// Adds to the file of another game, by its name without the extension.
    func add(_ text: String, toFile name: String, asCheat: Bool) -> Bool {
        guard let path = managedPath(forISO: isoName, asCheat: asCheat) else { return false }
        let target = URL(fileURLWithPath: path).deletingLastPathComponent().appendingPathComponent("\(name).pnach")
        let existing = Self.text(of: target)
        guard existing != nil || !fileManager.fileExists(atPath: target.path) else { return false }
        return (try? writeManaged(text: existing.map { PnachParser.merging(existing: $0, new: text) } ?? text, to: target.path)) != nil
    }
}
#endif
