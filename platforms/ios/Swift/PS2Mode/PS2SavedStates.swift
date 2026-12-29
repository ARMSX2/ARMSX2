// PS2SavedStates.swift — every game's save states in PS2 Mode, whether the game is running or not
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import UIKit
import UniformTypeIdentifiers

/// Load / Manage Saves: the games that have save states in the Browser's room, each opening its states
/// with the chosen one's picture. Cross starts the game from a state; Triangle deletes it.
@MainActor
final class PS2SavedStates {
    /// A state file by its name: "SLUS-21050 (BEBF8793).01.p2s", or ".autosave.p2s".
    struct State: Sendable {
        let url: URL
        let serial: String
        /// "SLUS-21050 (BEBF8793)": the game and which version of it.
        let stem: String
        let file: SaveStateFile

        nonisolated init?(_ url: URL) {
            guard let match = url.lastPathComponent.wholeMatch(of: /((.+) \([0-9A-Fa-f]{8}\))\.(\d{2}|autosave)\.p2s/) else { return nil }
            let slot = Int(match.3) ?? SaveStateSlot.autoSlot
            guard slot <= 10 else { return nil }
            (self.url, stem, serial) = (url, String(match.1), String(match.2))
            file = SaveStateFile(slot: slot, fileName: url.lastPathComponent,
                                 modified: (try? url.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate ?? .distantPast)
        }

        /// One of the copies `backUp` makes, not one of the game's own.
        var isBackup: Bool { url.deletingLastPathComponent().deletingLastPathComponent().lastPathComponent == "backups" }

        @MainActor var row: SaveStateSlot {
            let kind: SaveStateSlot.Kind = switch file.slot {
            case SaveStateSlot.autoSlot: .auto
            case SaveStateSlot.quickSlot: .quick
            case 9...: .older
            default: .manual
            }
            return SaveStateSlot(file: file, kind: kind, metadata: SaveStateMetadataStore.shared.metadata(for: file))
        }
    }

    private let controller: PS2Controller
    private let askForFile: @MainActor (PS2FileRequest) -> Void
    private let play: @MainActor (ISOEntry, State) -> Void

    init(_ controller: PS2Controller, askForFile: @escaping @MainActor (PS2FileRequest) -> Void, play: @escaping @MainActor (ISOEntry, State) -> Void) {
        (self.controller, self.askForFile, self.play) = (controller, askForFile, play)
    }

    private static var folder: URL { URL(fileURLWithPath: ARMSX2Bridge.saveStateDirectory(), isDirectory: true) }
    private static var backupFolder: URL { folder.appendingPathComponent("backups", isDirectory: true) }

    static func states(in folder: URL) -> [State] {
        let files = try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.contentModificationDateKey])
        return (files ?? []).compactMap(State.init)
    }

    /// A game's states as the app lists them: by slot, then Auto-save and Quick Save.
    private static func states(of serial: String) -> [State] {
        func place(_ slot: Int) -> Int { slot > 0 ? slot : slot == SaveStateSlot.autoSlot ? 11 : 12 }
        return states(in: folder).filter { $0.serial == serial }.sorted { (place($0.file.slot), $0.stem) < (place($1.file.slot), $1.stem) }
    }

    private static func backups(of serial: String) -> [State] {
        allBackups().filter { $0.serial == serial }
    }

    private static func allBackups() -> [State] {
        let folders = try? FileManager.default.contentsOfDirectory(at: backupFolder, includingPropertiesForKeys: nil)
        return (folders ?? []).sorted { $0.lastPathComponent > $1.lastPathComponent }.flatMap(states(in:))
    }

    private static func game(_ serial: String) -> ISOEntry? {
        GameLibraryModel.shared.games.first { $0.metadata[.serial]?.caseInsensitiveCompare(serial) == .orderedSame }
    }

    // MARK: The lists

    func node() -> PS2Node {
        let folder = PS2Folder(.grid) { [unowned self] in
            // A game with only backups left stays, or they could not be reached.
            let newest = Dictionary(grouping: Self.states(in: Self.folder) + Self.allBackups(), by: \.serial)
                .mapValues { $0.compactMap(\.file.modifiedDate).max() ?? .distantPast }
            guard !newest.isEmpty else { return [.line("states.none", ps2Text("No save states yet"))] }
            return newest.sorted { ($1.value, $0.key) < ($0.value, $1.key) }.map { list(of: $0.key) }
        }
        return PS2Node(key: "states", title: ps2Text("Load / Manage Saves"), kind: .folder(folder))
    }

    /// Nil when the game has none.
    func list(of game: ISOEntry) -> PS2Node? {
        guard let serial = game.metadata[.serial], !Self.states(of: serial).isEmpty || !Self.backups(of: serial).isEmpty else { return nil }
        let list = list(of: serial)
        return PS2Node(key: list.key, title: ps2Text("Load State"), kind: list.kind, art: list.art)
    }

    private func list(of serial: String) -> PS2Node {
        let game = Self.game(serial), art = game.map { PS2Art.game($0) }
        let folder = PS2Folder(.detail) { [unowned self] in
            let states = Self.states(of: serial), kept = Self.backups(of: serial)
            var list = states.map { node($0, game) }
            if !kept.isEmpty {
                let folder = PS2Folder(.detail) { [unowned self] in Self.backups(of: serial).map { node($0, game) } }
                list.append(PS2Node(key: "states.backups", title: "\(ps2Text("Backups")) (\(kept.count))", kind: .folder(folder), art: art))
            }
            list.append(PS2Node(key: "states.import", title: ps2Text("Import"), kind: .action { [unowned self] in
                askForFile(.open([UTType(filenameExtension: "p2s"), .data].compactMap(\.self)) { [unowned self] in take($0, serial) })
            }))
            if states.contains(where: { $0.file.slot != SaveStateSlot.autoSlot }) {
                list.append(PS2Node(key: "states.backup", title: ps2Text("Backup"), kind: .action { [unowned self] in backUp(serial) }))
            }
            return list
        }
        return PS2Node(key: "states:\(serial)", title: game?.displayName ?? serial, kind: .folder(folder), value: { serial }, art: art)
    }

    private func node(_ state: State, _ game: ISOEntry?) -> PS2Node {
        let row = state.row, settings = SettingsStore.shared, title = row.title(settings), url = state.url
        let saved = row.modifiedDate.map { SaveStateFormat.savedAt($0, settings: settings) }
        let delete = PS2Option(title: ps2Text("Delete")) { [unowned self] in
            controller.ask("\(ps2Text("Delete save state"))\n\(ps2Text("Delete %1$@ of %2$@? This can't be undone.", title, game?.displayName ?? state.serial))") { [unowned self] in
                delete(state)
            }
        }
        return PS2Node(
            key: "state:\(url.path)", title: title,
            kind: .action { [unowned self] in
                guard let game else {
                    return controller.tell(ps2Text("This game isn't in your library, so its saves can be deleted or backed up but not loaded from here."))
                }
                play(game, state)
            },
            value: { saved }, options: row.isLocked && !state.isBackup ? [] : [delete],
            art: .picture(key: "state:\(url.path):\(row.modifiedDate?.timeIntervalSince1970 ?? 0)") {
                ARMSX2Bridge.saveStatePreviewPNG(atPath: url.path).flatMap { UIImage(data: $0) }
            }
        )
    }

    // MARK: Changing them

    private func delete(_ state: State) {
        SaveStateUndoModel.shared.finish()
        do {
            try FileManager.default.removeItem(at: state.url)
            if state.isBackup {
                // The last one takes its folder along; one with more in it stays.
                let folder = state.url.deletingLastPathComponent()
                if Self.states(in: folder).isEmpty { try? FileManager.default.removeItem(at: folder) }
            } else {
                // The core puts this back when the state itself is gone.
                try? FileManager.default.removeItem(atPath: state.url.path + ".backup")
                SaveStateMetadataStore.shared.set(nil, forFileNamed: state.file.fileName)
            }
        } catch {
            return controller.tell(ps2Text("Could not delete this save."))
        }
        controller.reload()
        if controller.levels.last?.children.contains(where: { $0.key.hasPrefix("state:") }) == false { _ = controller.back() }
    }

    private func take(_ url: URL, _ serial: String) {
        let states = Self.states(of: serial)
        // A state that names this game says which version of it; else it is taken for the newest's.
        let own = State(url).flatMap { $0.serial == serial ? $0.stem : nil }
        guard let stem = own ?? (states.isEmpty ? Self.backups(of: serial) : states).max(by: { ($0.file.modifiedDate ?? .distantPast) < ($1.file.modifiedDate ?? .distantPast) })?.stem else {
            return controller.tell(ps2Text("Couldn't import that file."))
        }
        let used = Set(states.filter { $0.stem == stem }.map(\.file.slot))
        guard let slot = (1...8).first(where: { !used.contains($0) }) else {
            return controller.tell(ps2Text("All slots are full. Free one, then import."))
        }
        let target = Self.folder.appendingPathComponent(String(format: "%@.%02d.p2s", stem, slot))
        let isScoped = url.startAccessingSecurityScopedResource()
        defer { if isScoped { url.stopAccessingSecurityScopedResource() } }
        guard Self.isState(url), (try? FileManager.default.copyItem(at: url, to: target)) != nil else {
            return controller.tell(ps2Text("Couldn't import that file."))
        }
        controller.tell(ps2Text("Imported into slot %d.", slot), isError: false)
    }

    /// A state is a zip.
    private static func isState(_ url: URL) -> Bool {
        guard let file = try? FileHandle(forReadingFrom: url) else { return false }
        defer { try? file.close() }
        return (try? file.read(upToCount: 4)) == Data([0x50, 0x4B, 3, 4])
    }

    private func backUp(_ serial: String) {
        let states = Self.states(of: serial).filter { $0.file.slot != SaveStateSlot.autoSlot }
        let folder = Self.backupFolder.appendingPathComponent("\(Int(Date().timeIntervalSince1970 * 1000))", isDirectory: true)
        Task {
            let isKept = await controller.work(ps2Text("Backup")) {
                let files = FileManager.default
                do {
                    try files.createDirectory(at: folder, withIntermediateDirectories: true)
                    for state in states { try files.copyItem(at: state.url, to: folder.appendingPathComponent(state.url.lastPathComponent)) }
                    return true
                } catch {
                    try? files.removeItem(at: folder)
                    return false
                }
            }
            controller.tell(isKept ? ps2Text("Backed up %d saves.", states.count) : ps2Text("Could not back up these saves."), isError: !isKept)
            controller.reload()
        }
    }
}
#endif
