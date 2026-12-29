// StorageSettingsView.swift — cache cleanup tools
// SPDX-License-Identifier: GPL-3.0+

import Foundation
import SwiftUI
import UniformTypeIdentifiers

private struct StorageReport: Sendable, Equatable {
    var gameBytes: Int64 = 0
    var saveStateBytes: Int64 = 0
    var texturePackBytes: Int64 = 0
    var coverBytes: Int64 = 0
    var freeBytes: Int64?
    var appCacheBytes: Int64 = 0
    var textureDumpBytes: Int64 = 0
    var diagnosticLogBytes: Int64 = 0
    var stateSafetyBackupBytes: Int64 = 0
    /// Kept by the player, so not part of the generated total.
    var graphicsCaptureBytes: Int64 = 0

    var totalGeneratedBytes: Int64 {
        appCacheBytes + textureDumpBytes + diagnosticLogBytes + stateSafetyBackupBytes
    }
}

private struct StorageClearResult: Sendable {
    let bytesRemoved: Int64
    let failures: [String]
}

private struct StoragePaths: Sendable {
    let documentsURL: URL
    let emulatorCacheURL: URL
    let systemCachesURL: URL?
    let temporaryURL: URL
    let textureRootURL: URL
    let logsURL: URL
    let stateSafetyBackupsURL: URL
    let reportsURL: URL
    let liveLogURL: URL
    let graphicsCapturesURL: URL
    let coverURLs: [URL]

    @MainActor
    static func current() -> StoragePaths {
        let fileManager = FileManager.default
        let documentsURL = URL.documentsDirectory
        let systemCachesURL = fileManager.urls(for: .cachesDirectory, in: .userDomainMask).first
        return StoragePaths(
            documentsURL: documentsURL,
            emulatorCacheURL: documentsURL.appendingPathComponent("cache", isDirectory: true),
            systemCachesURL: systemCachesURL,
            temporaryURL: URL(fileURLWithPath: NSTemporaryDirectory(), isDirectory: true),
            textureRootURL: documentsURL.appendingPathComponent("textures", isDirectory: true),
            logsURL: documentsURL.appendingPathComponent("logs", isDirectory: true),
            stateSafetyBackupsURL: documentsURL.appendingPathComponent("memcard-state-backups", isDirectory: true),
            reportsURL: documentsURL.appendingPathComponent("Reports", isDirectory: true),
            liveLogURL: documentsURL.appendingPathComponent("pcsx2_log.txt", isDirectory: false),
            graphicsCapturesURL: GameplayOverlayModel.graphicsCapturesFolder,
            coverURLs: CoverStore.shared.managedCoverDirectories()
        )
    }
}

private struct StorageExternalGamesAlertCommandListener: View {
    let controllerInput: MenuControllerInputRouter
    let onCommand: (MenuControllerCommand) -> Void

    var body: some View {
        Color.clear
            .frame(width: 0, height: 0)
            .allowsHitTesting(false)
            .accessibilityHidden(true)
            .onChange(of: controllerInput.latestEvent) { _, event in
                guard let event,
                      event.captureOwner
                        == MenuControllerNavigationCaptureOwner
                            .storageExternalGamesAlert else {
                    return
                }
                onCommand(event.command)
            }
    }
}

private enum StorageClearAction: Identifiable, Sendable {
    case appCache
    case textureDumps
    case diagnosticLogs
    case allGenerated
    case graphicsCaptures

    var id: String {
        switch self {
        case .graphicsCaptures: return "graphicsCaptures"
        case .appCache: return "appCache"
        case .textureDumps: return "textureDumps"
        case .diagnosticLogs: return "diagnosticLogs"
        case .allGenerated: return "allGenerated"
        }
    }

    var title: String {
        switch self {
        case .appCache: return "Clear App Cache"
        case .textureDumps: return "Clear Texture Dumps"
        case .diagnosticLogs: return "Clear Diagnostic Logs"
        case .allGenerated: return "Clear All Generated Files"
        case .graphicsCaptures: return "Clear Graphics Captures"
        }
    }

    var confirmationMessage: String {
        switch self {
        case .appCache:
            return "This removes emulator cache, iOS cache, temporary files, and save-state safety backups. Games, BIOS, saves, memory cards, covers, settings, and texture packs are preserved."
        case .textureDumps:
            return "This removes generated texture dump folders only. Replacement texture packs are preserved, and texture dumping will be turned off so storage does not refill immediately."
        case .diagnosticLogs:
            return "This removes the logs of past launches and old report zips. The logs of the launch that is running now are kept, and the log keeps recording."
        case .graphicsCaptures:
            return "This removes the graphics captures kept from the pause menu."
        case .allGenerated:
            return "This removes app cache, temporary files, save-state safety backups, generated texture dumps, and diagnostic logs. Games, BIOS, saves, memory cards, covers, settings, and replacement texture packs are preserved."
        }
    }

    var includesTextureDumps: Bool {
        self == .textureDumps || self == .allGenerated
    }

    var includesDiagnosticLogs: Bool {
        self == .diagnosticLogs || self == .allGenerated
    }
}

private enum StorageCleaner {
    static func report(paths: StoragePaths) async -> StorageReport {
        await Task.detached(priority: .utility) {
            awaitableReport(paths: paths)
        }.value
    }

    static func clear(action: StorageClearAction, paths: StoragePaths) async -> StorageClearResult {
        await Task.detached(priority: .utility) {
            let before = awaitableReport(paths: paths)
            var failures: [String] = []

            if action == .appCache || action == .allGenerated {
                clearContents(of: paths.emulatorCacheURL, recreate: true, failures: &failures)
                clearContents(of: paths.systemCachesURL, recreate: true, failures: &failures)
                clearContents(of: paths.temporaryURL, recreate: true, failures: &failures)
                clearContents(of: paths.stateSafetyBackupsURL, recreate: true, failures: &failures)
            }

            if action.includesTextureDumps {
                for dumpURL in textureDumpDirectories(in: paths.textureRootURL) {
                    removeItem(at: dumpURL, failures: &failures)
                }
            }

            if action.includesDiagnosticLogs {
                failures += SessionStore.clearPast()
            }

            if action == .graphicsCaptures {
                removeItem(at: paths.graphicsCapturesURL, failures: &failures)
            }

            let after = awaitableReport(paths: paths)
            return StorageClearResult(bytesRemoved: max(0, before.totalGeneratedBytes + before.graphicsCaptureBytes
                                                               - after.totalGeneratedBytes - after.graphicsCaptureBytes), failures: failures)
        }.value
    }

    private static func awaitableReport(paths: StoragePaths) -> StorageReport {
        let textureDumpBytes = textureDumpDirectories(in: paths.textureRootURL).reduce(Int64(0)) { partial, url in
            partial + directorySize(url)
        }
        return StorageReport(
            gameBytes: FileImportHandler.gameLocations(in: paths.documentsURL).reduce(0) { $0 + directorySize($1) },
            saveStateBytes: directorySize(paths.documentsURL.appendingPathComponent("sstates")),
            texturePackBytes: directorySize(paths.textureRootURL) - textureDumpBytes,
            coverBytes: paths.coverURLs.reduce(0) { $0 + directorySize($1) },
            freeBytes: ChdConverter.freeBytes(at: paths.documentsURL),
            appCacheBytes: directorySize(paths.emulatorCacheURL) + directorySize(paths.systemCachesURL) + directorySize(paths.temporaryURL),
            textureDumpBytes: textureDumpBytes,
            diagnosticLogBytes: directorySize(paths.logsURL) + directorySize(paths.reportsURL) + directorySize(paths.liveLogURL),
            stateSafetyBackupBytes: directorySize(paths.stateSafetyBackupsURL),
            graphicsCaptureBytes: directorySize(paths.graphicsCapturesURL)
        )
    }

    private static func directorySize(_ url: URL?) -> Int64 {
        guard let url else { return 0 }

        let fileManager = FileManager.default
        var isDirectory: ObjCBool = false
        guard fileManager.fileExists(atPath: url.path, isDirectory: &isDirectory) else { return 0 }

        if !isDirectory.boolValue {
            return fileSize(url)
        }

        var total: Int64 = 0
        let keys: [URLResourceKey] = [.isRegularFileKey, .fileAllocatedSizeKey, .totalFileAllocatedSizeKey]
        guard let enumerator = fileManager.enumerator(
            at: url,
            includingPropertiesForKeys: keys,
            options: [.skipsPackageDescendants],
            errorHandler: { _, _ in true }
        ) else {
            return 0
        }

        for case let fileURL as URL in enumerator {
            total += fileSize(fileURL)
        }

        return total
    }

    private static func fileSize(_ url: URL) -> Int64 {
        let values = try? url.resourceValues(forKeys: [.isRegularFileKey, .fileAllocatedSizeKey, .totalFileAllocatedSizeKey])
        guard values?.isRegularFile == true else { return 0 }
        return Int64(values?.totalFileAllocatedSize ?? values?.fileAllocatedSize ?? 0)
    }

    private static func clearContents(of url: URL?, recreate: Bool, failures: inout [String]) {
        guard let url else { return }

        let fileManager = FileManager.default
        var isDirectory: ObjCBool = false
        guard fileManager.fileExists(atPath: url.path, isDirectory: &isDirectory), isDirectory.boolValue else {
            if recreate {
                do {
                    try fileManager.createDirectory(at: url, withIntermediateDirectories: true)
                } catch {
                    failures.append("\(url.lastPathComponent): \(error.localizedDescription)")
                }
            }
            return
        }

        do {
            for child in try fileManager.contentsOfDirectory(at: url, includingPropertiesForKeys: nil) {
                removeItem(at: child, failures: &failures)
            }
            if recreate {
                try fileManager.createDirectory(at: url, withIntermediateDirectories: true)
            }
        } catch {
            failures.append("\(url.lastPathComponent): \(error.localizedDescription)")
        }
    }

    private static func removeItem(at url: URL, failures: inout [String]) {
        do {
            try FileManager.default.removeItem(at: url)
        } catch {
            failures.append("\(url.lastPathComponent): \(error.localizedDescription)")
        }
    }

    private static func textureDumpDirectories(in textureRootURL: URL) -> [URL] {
        let fileManager = FileManager.default
        var isDirectory: ObjCBool = false
        guard fileManager.fileExists(atPath: textureRootURL.path, isDirectory: &isDirectory), isDirectory.boolValue else {
            return []
        }

        let keys: [URLResourceKey] = [.isDirectoryKey]
        guard let enumerator = fileManager.enumerator(
            at: textureRootURL,
            includingPropertiesForKeys: keys,
            options: [.skipsHiddenFiles, .skipsPackageDescendants],
            errorHandler: { _, _ in true }
        ) else {
            return []
        }

        var dumpDirectories: [URL] = []
        for case let url as URL in enumerator {
            guard url.lastPathComponent == "dumps" else { continue }
            let values = try? url.resourceValues(forKeys: [.isDirectoryKey])
            if values?.isDirectory == true {
                dumpDirectories.append(url)
                enumerator.skipDescendants()
            }
        }

        return dumpDirectories
    }
}

struct StorageSettingsView: View {
    @State private var settings = SettingsStore.shared
    @State private var externalLibrary = ExternalGameLibrary.shared
    @State private var report = StorageReport()
    @State private var hasReport = false
    @State private var isWorking = false
    @State private var pendingAction: StorageClearAction?
    @State private var resultMessage: String?
    @State private var showResult = false
    @State private var showExternalGameFilePicker = false
    @State private var showExternalFolderPicker = false
    @State private var externalActionMessage: String?
    @AppStorage(FileImportHandler.gamesInBackupKey) private var gamesInBackup = true
    @Environment(\.menuControllerInputRouter) private var controllerInput
#if ARMSX2_PS2_MODE
    @Environment(\.ps2Collector) private var ps2Collector
#endif

    private var controllerTargetOrder: [String] {
        let cleanupActions = [
                "settings.storage.clear-cache",
                "settings.storage.clear-textures",
                "settings.storage.clear-logs",
                "settings.storage.clear-all",
            ]
        return ["settings.storage.compress-games", "settings.storage.games-in-backup"]
            + (isWorking ? [] : ["settings.storage.refresh"])
            + ["settings.storage.add-file", "settings.storage.add-folder"]
            + externalLibrary.directories.map { "settings.storage.remove.\($0.id)" }
            + ImportFolderGroup.order
            + (isWorking ? [] : cleanupActions)
            + (isWorking || report.graphicsCaptureBytes == 0 ? [] : ["settings.storage.clear-captures"])
    }

    var body: some View {
        ZStack {
            SettingsForm(order: controllerTargetOrder) {
                SettingsGroup {
                    SettingsLink(.compressGames, id: "settings.storage.compress-games",
                                 line: "Convert games to CHD to free space")
                    SettingsToggle("Include games in iPhone backup", id: "settings.storage.games-in-backup", isOn: $gamesInBackup,
                                   info: "Off, backups are much smaller and saves are still in them. On a new iPhone you then import your games again.",
                                   default: true)
                        .onChange(of: gamesInBackup) { FileImportHandler.applyGamesInBackup() }
                }

                SettingsGroup("Usage") {
                    usage("Games", report.gameBytes)
                    usage("Save States", report.saveStateBytes)
                    usage("Texture Packs", report.texturePackBytes)
                    usage("Covers", report.coverBytes)
                    usage("App Cache", report.appCacheBytes)
                    usage("Texture Dumps", report.textureDumpBytes)
                    usage("Diagnostic Logs", report.diagnosticLogBytes)
                    usage("State Safety Backups", report.stateSafetyBackupBytes)
                    usage("Generated Total", report.totalGeneratedBytes)
                    if report.graphicsCaptureBytes > 0 {
                        usage("Graphics Captures", report.graphicsCaptureBytes)
                    }
                    if let free = report.freeBytes {
                        usage("Free Space", free)
                    }

                    SettingsButton("Refresh Storage Usage", id: "settings.storage.refresh", icon: "arrow.clockwise") {
                        Task { @MainActor in await refreshReport() }
                    }
                    .disabled(isWorking)
                }

                SettingsGroup(
                    "External Games",
                    note: "Removing an entry here does not delete the game."
                ) {
                    SettingsButton("Add External Game File", id: "settings.storage.add-file", icon: "doc.badge.plus",
                                   info: "USB/SSD folders can be scanned and played directly. Removing an entry only removes ARMSX2's bookmark and does not delete the game.") {
                        ControllerPrompt.shared.askInPlace("Add External Game File") { showExternalGameFilePicker = true }
                    }

                    SettingsButton("Add External Game Folder", id: "settings.storage.add-folder", icon: "externaldrive.badge.plus") {
                        ControllerPrompt.shared.askInPlace("Add External Game Folder") { showExternalFolderPicker = true }
                    }

                    if externalLibrary.directories.isEmpty {
                        ContentUnavailableView(
                            settings.localized("No External Games"),
                            systemImage: "externaldrive",
                            description: Text(settings.localized("Add a folder or game file from Files to play without copying it into ARMSX2."))
                        )
                        .frame(maxWidth: .infinity)
                    } else {
                        ForEach(externalLibrary.directories) { location in
                            HStack(alignment: .top, spacing: 12) {
                                Image(systemName: location.isDirectory ? "externaldrive" : "doc")
                                    .foregroundStyle(.secondary)
                                    .frame(width: 24)

                                VStack(alignment: .leading, spacing: 4) {
                                    Text(location.displayName)
                                        .font(.body.weight(.medium))
                                    Text(location.path)
                                        .font(.caption)
                                        .foregroundStyle(.secondary)
                                        .lineLimit(2)
                                        .textSelection(.enabled)
                                }

                                Spacer()

                                Button(role: .destructive) {
                                    externalLibrary.removeDirectory(id: location.id)
                                } label: {
                                    Image(systemName: "trash")
                                }
                                .buttonStyle(.borderless)
                                .controllerAccessibilityActionTarget(
                                    id: "settings.storage.remove.\(location.id)",
                                    label: settings.localized("Remove") + " " + location.displayName
                                ) {
                                    externalLibrary.removeDirectory(id: location.id)
                                }
                            }
                            .padding(.vertical, 4)
                        }
                    }
                }

                ImportFolderGroup(onImported: refreshReport)

                SettingsGroup("Cleanup") {
                    SettingsButton("Clear App Cache", id: "settings.storage.clear-cache", icon: "trash",
                                   line: "Also empties the emulator cache.",
                                   info: "Deletes the cache, temporary files and save-state safety backups. Games, saves, memory cards, covers, settings and texture packs are kept.",
                                   role: .destructive) {
                        pendingAction = .appCache
                    }
                    .disabled(isWorking)

                    SettingsButton("Clear Texture Dumps", id: "settings.storage.clear-textures", icon: "photo.stack",
                                   role: .destructive) {
                        pendingAction = .textureDumps
                    }
                    .disabled(isWorking)

                    SettingsButton("Clear Diagnostic Logs", id: "settings.storage.clear-logs",
                                   icon: "doc.text.magnifyingglass", role: .destructive) {
                        pendingAction = .diagnosticLogs
                    }
                    .disabled(isWorking)

                    SettingsButton("Clear All Generated Files", id: "settings.storage.clear-all",
                                   icon: "externaldrive.badge.xmark", role: .destructive) {
                        pendingAction = .allGenerated
                    }
                    .disabled(isWorking)

                    if report.graphicsCaptureBytes > 0 {
                        SettingsButton("Clear Graphics Captures", id: "settings.storage.clear-captures",
                                       icon: "camera.viewfinder",
                                       info: "This removes the graphics captures kept from the pause menu.",
                                       role: .destructive) {
                            pendingAction = .graphicsCaptures
                        }
                        .disabled(isWorking)
                    }

                    if isWorking {
                        ProgressView(settings.localized("Cleaning..."))
                    }

                    SettingsNote("This never removes imported games, BIOS files, save states, memory cards, covers, settings, PNACH files, or replacement texture packs.")
                }
            }

            if showsExternalGamesControllerAlert,
               let externalActionMessage {
                ControllerNavigationAlert(
                    title: settings.localized("External Games"),
                    message: settings.localized(externalActionMessage),
                    actions: [
                        .init(id: "ok", title: settings.localized("OK")),
                    ],
                    selectedIndex: 0,
                    onSelect: { _ in
                        dismissExternalGamesAlert(feedback: .activate)
                    },
                    onDismiss: {
                        dismissExternalGamesAlert(feedback: .back)
                    }
                )
                // This modal owns its selection while the Settings session is
                // retained underneath it. Do not register the OK action as a
                // second target in that underlying Form graph.
                .environment(\.controllerAccessibilityNavigationActive, false)
                .environment(\.controllerAccessibilityNavigationSession, nil)
                .overlay {
                    if let controllerInput {
                        StorageExternalGamesAlertCommandListener(
                            controllerInput: controllerInput,
                            onCommand: handleExternalGamesAlertCommand
                        )
                    }
                }
                .zIndex(20_000)
            }
        }
        .navigationTitle(settings.localized("Storage"))
        .navigationBarTitleDisplayMode(.inline)
        .task {
            externalLibrary.reload()
            await refreshReport()
        }
        .onChange(of: externalActionMessage) { _, _ in
#if ARMSX2_PS2_MODE
            if let ps2Collector, let message = externalActionMessage {
                // Out of sight here, so PS2 Mode says it.
                externalActionMessage = nil
                ps2Collector.tell(settings.localized(message), isError: false)
                return
            }
#endif
            updateExternalGamesAlertCapture()
        }
        .onChange(of: controllerInput?.hasConnectedController) { _, _ in
            updateExternalGamesAlertCapture()
        }
        .onDisappear {
            controllerInput?.setNavigationCaptured(
                false,
                owner: MenuControllerNavigationCaptureOwner
                    .storageExternalGamesAlert,
                priority: 1_000
            )
        }
        .sheet(isPresented: $showExternalGameFilePicker) {
            ImportDocumentPicker(
                allowedContentTypes: [.item, .data, .content],
                allowsMultipleSelection: false,
                neverCopies: true
            ) { result in
                showExternalGameFilePicker = false
                switch result {
                case .success(let urls):
                    guard let url = urls.first else {
                        externalActionMessage = "No external game was selected."
                        return
                    }
                    externalActionMessage = externalLibrary.addLocation(url)
                case .failure(let error):
                    if !FileImportHandler.isUserCancelledPickerError(error) {
                        externalActionMessage = settings.localized("This could not be added.") + "\n" + error.localizedDescription
                    }
                }
            }
        }
        .sheet(isPresented: $showExternalFolderPicker) {
            ImportDocumentPicker(
                allowedContentTypes: [.folder, .directory],
                allowsMultipleSelection: false,
                neverCopies: true
            ) { result in
                showExternalFolderPicker = false
                switch result {
                case .success(let urls):
                    guard let url = urls.first else {
                        externalActionMessage = "No external folder was selected."
                        return
                    }
                    externalActionMessage = externalLibrary.addLocation(url)
                case .failure(let error):
                    if !FileImportHandler.isUserCancelledPickerError(error) {
                        externalActionMessage = settings.localized("This could not be added.") + "\n" + error.localizedDescription
                    }
                }
            }
        }
        .controllerPrompt(
            settings.localized(pendingAction?.title ?? "Clear Cache"),
            isPresented: Binding(
                get: { pendingAction != nil },
                set: { if !$0 { pendingAction = nil } }
            ),
            message: settings.localized(pendingAction?.confirmationMessage ?? ""),
            actions: [
                .cancel,
                .init(title: settings.localized(pendingAction?.title ?? "Clear Cache"), isDestructive: true) {
                    if let action = pendingAction {
                        Task { @MainActor in await clear(action) }
                    }
                },
            ]
        )
        .controllerPrompt(
            settings.localized("Storage Cleanup"),
            isPresented: $showResult,
            message: resultMessage ?? "",
            actions: [.ok]
        )
        .alert(
            settings.localized("External Games"),
            isPresented: Binding(
                get: {
#if ARMSX2_PS2_MODE
                    guard ps2Collector == nil else { return false }
#endif
                    return externalActionMessage != nil
                        && !showsExternalGamesControllerAlert
                },
                set: { if !$0 { externalActionMessage = nil } }
            )
        ) {
            Button(settings.localized("OK")) {
                externalActionMessage = nil
            }
        } message: {
            Text(externalActionMessage ?? "")
        }
    }

    private var showsExternalGamesControllerAlert: Bool {
#if ARMSX2_PS2_MODE
        guard ps2Collector == nil else { return false }
#endif
        return externalActionMessage != nil
            && controllerInput?.hasConnectedController == true
    }

    private func usage(_ title: String, _ bytes: Int64) -> some View {
        let size = !hasReport ? "…" : bytes == 0 ? settings.localized("Empty") : formatBytes(bytes)
        return LabeledContent(settings.localized(title), value: size)
#if ARMSX2_PS2_MODE
            .ps2Line(settings.localized(title), size)
#endif
    }

    @MainActor
    private func updateExternalGamesAlertCapture() {
        guard let controllerInput else { return }
        if showsExternalGamesControllerAlert {
            // A document picker is usually touch-owned. Restore controller
            // presentation before claiming the modal so OK is immediately
            // visible and the first press cannot reach Storage underneath.
            controllerInput.claimPresentedNavigationFocus()
        }
        controllerInput.setNavigationCaptured(
            showsExternalGamesControllerAlert,
            owner: MenuControllerNavigationCaptureOwner
                .storageExternalGamesAlert,
            priority: 1_000
        )
    }

    @MainActor
    private func handleExternalGamesAlertCommand(
        _ command: MenuControllerCommand
    ) {
        guard showsExternalGamesControllerAlert else { return }
        switch command {
        case .activate:
            dismissExternalGamesAlert(feedback: .activate)
        case .back:
            dismissExternalGamesAlert(feedback: .back)
        case .up, .upLeft, .left, .downLeft,
             .upRight, .right, .downRight, .down,
             .toggleFavorite, .showContextMenu,
             .previousTab, .nextTab:
            controllerInput?.playFeedback(.boundary)
        }
    }

    @MainActor
    private func dismissExternalGamesAlert(
        feedback: MenuControllerFeedback
    ) {
        guard externalActionMessage != nil else { return }
        controllerInput?.setNavigationCaptured(
            false,
            owner: MenuControllerNavigationCaptureOwner
                .storageExternalGamesAlert,
            priority: 1_000
        )
        externalActionMessage = nil
        controllerInput?.playFeedback(feedback)
    }

    @MainActor
    private func refreshReport() async {
        let paths = StoragePaths.current()
        report = await StorageCleaner.report(paths: paths)
        hasReport = true
    }

    @MainActor
    private func clear(_ action: StorageClearAction) async {
        isWorking = true
        let paths = StoragePaths.current()
        let result = await StorageCleaner.clear(action: action, paths: paths)

        if action.includesTextureDumps {
            settings.dumpReplaceableTextures = false
        }

        report = await StorageCleaner.report(paths: paths)
        isWorking = false

        var message = result.bytesRemoved == 0 ? settings.localized("There was nothing to remove.")
            : String(format: settings.localized("Removed about %@ of generated data."), formatBytes(result.bytesRemoved))
        if !result.failures.isEmpty {
            message += "\n\n\(settings.localized("Some files could not be removed:"))\n\(result.failures.prefix(5).joined(separator: "\n"))"
        }
        resultMessage = message
        showResult = true
    }

    private func formatBytes(_ bytes: Int64) -> String {
        ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file)
    }
}
