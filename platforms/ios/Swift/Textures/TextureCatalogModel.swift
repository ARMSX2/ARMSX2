// TextureCatalogModel.swift — the catalogue, what is installed, and the one install that runs at a time
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit

private enum TextureDownloadError: String, LocalizedError {
    case unreachable = "Can't reach the texture pack server. Check your connection and try again."
    case damaged = "The download was damaged, so nothing was installed. Try again."
    var errorDescription: String? { rawValue }
}

// The async download API reports progress only through the task it creates.
private final class TaskTap: NSObject, URLSessionTaskDelegate {
    let created: @Sendable (URLSessionTask) -> Void

    init(_ created: @escaping @Sendable (URLSessionTask) -> Void) {
        self.created = created
    }

    func urlSession(_ session: URLSession, didCreateTask task: URLSessionTask) {
        created(task)
    }
}

@MainActor
@Observable
final class TextureCatalogModel: Identifiable {
    // The game whose settings opened this, else the running one, which Android treats the same.
    let context: String?
    let isPerGame: Bool
    /// What to search for when no pack has the game's serial.
    let title: String?
    private(set) var packs: [TextureCatalogPack]?
    private(set) var creatorCount = 0
    private(set) var failed = false
    private(set) var stale = false
    private(set) var marks: [String: String] = [:]
    private(set) var library: Set<String> = []
    private(set) var active: String?
    // Nil while the active pack unpacks, which can't be cancelled.
    private(set) var progress: Progress?
    private(set) var finished: String?
    private(set) var removing = false
    private(set) var finishedLive = false
    // Packs the player hid from the catalogue on this device.
    private(set) var hidden = Set(UserDefaults.standard.stringArray(forKey: TextureCatalogModel.hiddenKey) ?? [])
    private static let hiddenKey = "TextureCatalogHiddenPacks"
    private var loading = false
    private var job: Task<Void, Never>?
    private var settings: SettingsStore { .shared }

    init(serial: String?, title: String? = nil) {
        self.title = title
        isPerGame = serial != nil
        context = TextureCatalog.normalizedSerial(serial ?? ARMSX2Bridge.currentTextureSerial())
    }

    func isMine(_ pack: TextureCatalogPack) -> Bool {
        pack.serials.contains { $0 == context || library.contains($0) }
    }

    func hide(_ pack: TextureCatalogPack) {
        // From the stored list: PS2 Mode's catalogue hides packs too.
        hidden = Set(UserDefaults.standard.stringArray(forKey: Self.hiddenKey) ?? []).union([pack.id])
        UserDefaults.standard.set(hidden.sorted(), forKey: Self.hiddenKey)
    }

    func showHidden() {
        hidden = []
        UserDefaults.standard.removeObject(forKey: Self.hiddenKey)
    }

    func action(for pack: TextureCatalogPack) -> TextureInstallAction {
        TextureCatalog.installAction(pack, marker: marks[pack.id])
    }

    func installSerial(for pack: TextureCatalogPack) -> String {
        TextureCatalog.serial(for: pack, context: context, owned: library)
    }

    func load() async {
        guard packs == nil, !loading else { return }
        loading = true
        failed = false
        defer { loading = false }
        guard let loaded = await TextureCatalog.load() else {
            failed = true
            return
        }
        packs = loaded.packs
        stale = loaded.stale
        creatorCount = TextureCatalog.creatorCount(loaded.packs)
    }

    func refreshInstalled() async {
        let root = TexturePackLibrary.root
        let running = ARMSX2Bridge.currentTextureSerial()
        let (titles, marks) = await Task.detached(priority: .utility) {
            (TexturePackLibrary.titlesBySerial(), TexturePackLibrary.catalogMarks(in: root))
        }.value
        library = Set((Array(titles.keys) + [running]).compactMap(TextureCatalog.normalizedSerial))
        self.marks = marks
    }

    func start(_ pack: TextureCatalogPack) {
        guard active == nil else { return }
        job = Task { await install(pack) }
    }

    func cancel() {
        job?.cancel()
    }

    func installedFolders(of pack: TextureCatalogPack) async -> (folders: [URL], shared: Bool) {
        let root = TexturePackLibrary.root
        return await Task.detached(priority: .utility) { TexturePackLibrary.folders(holding: pack.id, in: root) }.value
    }

    func uninstall(_ pack: TextureCatalogPack) async {
        guard active == nil else { return }
        active = pack.id
        removing = true
        defer {
            active = nil
            removing = false
        }
        let folders = await installedFolders(of: pack).folders
        do {
            try await Task.detached(priority: .utility) { try folders.forEach { try TexturePackLibrary.uninstall(pack.id, from: $0) } }.value
        } catch {
            fail("\(settings.localized("Some files could not be removed:"))\n\(error.localizedDescription)")
        }
        if finished == pack.id { finished = nil }
        let running = ARMSX2Bridge.currentTextureSerial()
        if folders.contains(where: { $0.deletingLastPathComponent().lastPathComponent == running }) {
            ARMSX2Bridge.reloadTextureReplacements()
        }
        await refreshInstalled()
    }

    private func fail(_ message: String) {
        ControllerPrompt.shared.ask(settings.localized("Texture Packs"), message: message, actions: [.ok])
    }

    private func size(_ bytes: Int64) -> String {
        ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file)
    }

    private func install(_ pack: TextureCatalogPack) async {
        let root = TexturePackLibrary.root
        let staging = root.appendingPathComponent(".import-\(UUID().uuidString)", isDirectory: true)
        let tracker = Progress(totalUnitCount: 1)
        // A locked phone suspends the app, and the download with it.
        let keepAwake = !UIApplication.shared.isIdleTimerDisabled
        UIApplication.shared.isIdleTimerDisabled = true
        active = pack.id
        progress = tracker
        finished = nil
        defer {
            if keepAwake { UIApplication.shared.isIdleTimerDisabled = false }
            try? FileManager.default.removeItem(at: staging)
            active = nil
            progress = nil
        }

        do {
            try FileManager.default.createDirectory(at: staging, withIntermediateDirectories: true)
            // Android's margin: the archive, what it unpacks to (a zip's DDS barely compresses), and 512 MB.
            let needed = pack.bytes + (pack.isTarZstd ? pack.unpackedBytes : pack.bytes) + (512 << 20)
            let available = (try? staging.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey]))?
                .volumeAvailableCapacityForImportantUsage ?? .max
            guard available >= needed else {
                fail(String(format: settings.localized("%@ needs %@ of free space and %@ is available."),
                            pack.name, size(needed), size(available)))
                return
            }

            let archive = try await Self.download(pack, into: staging, tracker: tracker)
            progress = nil
            let serial = installSerial(for: pack)
            try await Task.detached(priority: .userInitiated) {
                let received = try archive.resourceValues(forKeys: [.fileSizeKey]).fileSize ?? 0
                guard Int64(received) == pack.bytes, try ShaderCatalogInstaller.sha256(of: archive) == pack.sha256 else {
                    throw TextureDownloadError.damaged
                }
                _ = try ARMSX2Bridge.installTexturePack(at: archive, serial: serial, fallbackSerial: "")
                try TexturePackLibrary.markCatalogPack(pack.id, revision: pack.revision, sha256: pack.sha256,
                                                       in: root.appendingPathComponent("\(serial)/replacements"))
            }.value
            marks[pack.id] = "\(pack.id) \(pack.revision) \(pack.sha256)"
            settings.loadTextureReplacements = true
            // Turning the setting on reloads the running game as well; only that game's own "off" keeps the pack out.
            finishedLive = serial == ARMSX2Bridge.currentTextureSerial()
                && ARMSX2Bridge.getPerGameINIBoolForCurrentGame("EmuCore/GS", key: "LoadTextureReplacements", defaultValue: true)
            finished = pack.id
            if finishedLive {
                ARMSX2Bridge.reloadTextureReplacements()
            }
        } catch is CancellationError {
        } catch {
            fail(settings.localized(error.localizedDescription))
        }
    }

    private static func download(_ pack: TextureCatalogPack, into folder: URL, tracker: Progress) async throws -> URL {
        let file: URL
        let response: URLResponse
        do {
            (file, response) = try await URLSession.shared.download(
                from: pack.download, delegate: TaskTap { tracker.addChild($0.progress, withPendingUnitCount: 1) })
        } catch {
            try Task.checkCancellation()
            throw TextureDownloadError.unreachable
        }
        defer { try? FileManager.default.removeItem(at: file) }
        guard (response as? HTTPURLResponse)?.statusCode == 200 else { throw TextureDownloadError.unreachable }
        // The bridge tells tar.zst from zip by the extension.
        let archive = folder.appendingPathComponent(pack.fileName)
        try FileManager.default.moveItem(at: file, to: archive)
        return archive
    }
}
