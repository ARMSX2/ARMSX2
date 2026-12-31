// LibraryArrangement.swift — The library page on screen, and arranging it by dragging
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UniformTypeIdentifiers

enum LibraryItem: Identifiable, Equatable {
    case game(ISOEntry)
    case folder(LibraryLayout.Folder, [ISOEntry])

    var id: String {
        switch self {
        case .game(let game): game.id
        case .folder(let folder, _): folder.id
        }
    }

    var game: ISOEntry? {
        if case .game(let game) = self { game } else { nil }
    }

    /// What the layout stores. A local game's id is a path that changes with every app update.
    var key: String { game?.libraryKey ?? id }
}

extension ISOEntry {
    var libraryKey: String { Self.libraryKey(bootName, isExternal: isExternal) }
}

enum LibraryFolderPhotos {
    private static let directory = URL.applicationSupportDirectory.appending(path: "LibraryFolderCovers")

    static func url(_ id: UUID) -> URL {
        directory.appending(path: "\(id.uuidString).jpg")
    }

    static func save(_ jpeg: Data) throws -> UUID {
        let id = UUID()
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        try jpeg.write(to: url(id), options: .atomic)
        return id
    }

    static func removeAll(except kept: Set<UUID>) {
        let kept = Set(kept.map { url($0).lastPathComponent })
        for name in (try? FileManager.default.contentsOfDirectory(atPath: directory.path)) ?? [] where !kept.contains(name) {
            try? FileManager.default.removeItem(at: directory.appending(path: name))
        }
    }
}

@MainActor
@Observable
final class LibraryArrangement {
    static let cardSizes = 0.72...1.32
    private static let layoutKey = "ARMSX2iOSLibraryLayout"
    private static let playedKey = "ARMSX2iOSLastPlayed"

    /// What Undo and Cancel bring back.
    private struct Snapshot: Equatable {
        let layout: LibraryLayout
        let portrait: GameLibraryViewOptionsValues
        let landscape: GameLibraryViewOptionsValues
        let display: String
        let coverFlow: Bool
    }

    private(set) var layout: LibraryLayout
    private(set) var items: [LibraryItem] = []
    private(set) var openFolderID: String?
    /// What a search found, shown as an open folder that is never saved.
    private(set) var searchResults: LibraryLayout.Folder?
    private(set) var isEditing = false
    var showsViewOptions = false
    /// The folder in the style panel, and the new folder whose games are being ticked.
    var styledFolder: LibraryLayout.Folder?
    var newFolder: LibraryLayout.Folder?

    @ObservationIgnored private(set) var lifted: String?
    /// The lifted item while it is over the library.
    private(set) var dragged: String?
    /// The tile that takes the dragged game in when it is dropped now.
    private(set) var groupTarget: String?
    @ObservationIgnored private var hovered: String?
    @ObservationIgnored private var hoverTask: Task<Void, Never>?
    @ObservationIgnored private var leaveTask: Task<Void, Never>?
    @ObservationIgnored private var preview: LibraryLayout?

    @ObservationIgnored private(set) var games: [String: ISOEntry] = [:]
    @ObservationIgnored private var gameKeys: [String] = []
    @ObservationIgnored private var starts = UserDefaults.standard.dictionary(forKey: playedKey) as? [String: Double] ?? [:]
    /// By serial, from before the app kept the starts itself.
    @ObservationIgnored private let coreHistory = LibraryArrangement.readCoreHistory()
    @ObservationIgnored private var played: [String: Double] = [:]
    @ObservationIgnored private var current: Snapshot?
    @ObservationIgnored private var undoSteps: [Snapshot] = []
    @ObservationIgnored private var redoSteps: [Snapshot] = []
    @ObservationIgnored private var repeatedChange: String?
    private(set) var canUndo = false
    private(set) var canRedo = false

    init() {
        let stored = UserDefaults.standard.data(forKey: Self.layoutKey)
            .flatMap { try? JSONDecoder().decode(LibraryLayout.self, from: $0) }
        layout = stored ?? LibraryLayout()
        if stored != nil { LibraryFolderPhotos.removeAll(except: Set(layout.folders.compactMap(\.photo))) }
    }

    var openFolder: LibraryLayout.Folder? { searchResults ?? layout.folders.first { $0.id == openFolderID } }
    var hasOwnOrder: Bool { layout.order != nil }
    var sort: LibraryLayout.Sort? { layout.sort ?? (hasOwnOrder ? nil : .name) }
    /// The player's own order is offered once there is one.
    var sorts: [(title: String, sort: LibraryLayout.Sort?)] {
        (hasOwnOrder ? [("My Order", nil)] : []) + [("Name", .name), ("Last Played", .lastPlayed)]
    }
    var sortsByName: Bool { sort == .name && openFolderID == nil }
    var hasLooseGames: Bool {
        let filed = Set(layout.folders.flatMap(\.members))
        return gameKeys.contains { !filed.contains($0) }
    }

    func title(of key: String) -> String {
        games[key]?.displayName ?? layout.folders.first { $0.id == key }?.name ?? ""
    }

    func update(_ entries: [ISOEntry]) {
        games = Dictionary(entries.map { ($0.libraryKey, $0) }, uniquingKeysWith: { first, _ in first })
        // Documents and its iso folder can hold a file of the same name.
        var seen = Set<String>()
        gameKeys = entries.map(\.libraryKey).filter { seen.insert($0).inserted }
        updatePlayed()
    }

    func recordStart(of bootName: String) {
        starts[ISOEntry.libraryKey(bootName, isExternal: bootName.hasPrefix("/"))] = Date.now.timeIntervalSince1970
        updatePlayed()
    }

    private func updatePlayed() {
        UserDefaults.standard.set(starts, forKey: Self.playedKey)
        played = games.compactMapValues { starts[$0.libraryKey] ?? coreHistory[$0.metadata[.serial] ?? ""] }
        rebuild()
    }

    /// Lines of serial, seconds played and time of the last stop.
    private static func readCoreHistory() -> [String: Double] {
        let file = URL.documentsDirectory.appending(path: "inis/playtime.dat")
        let lines = ((try? String(contentsOf: file, encoding: .utf8)) ?? "").split(whereSeparator: \.isNewline)
        return Dictionary(lines.compactMap { line in
            let parts = line.split(separator: " ")
            guard parts.count == 3, let time = Double(parts[2]) else { return nil }
            return (String(parts[0]), time)
        }, uniquingKeysWith: max)
    }

    func open(_ folder: String?) {
        searchResults = nil
        openFolderID = folder
        rebuild()
    }

    /// Returns false, and leaves the page as it is, when nothing matches.
    func search(_ text: String) -> Bool {
        let found = gameKeys.filter { games[$0]?.matches(text) == true }
        guard !found.isEmpty else { return false }
        let results = LibraryLayout.Folder(name: text, symbol: "magnifyingglass", members: found)
        searchResults = results
        openFolderID = results.id
        rebuild()
        return true
    }

    private func rebuild() {
        var layout = preview ?? layout
        if let searchResults { layout.folders.append(searchResults) }
        if openFolderID != nil, layout.keys(in: openFolderID, games: gameKeys).isEmpty {
            openFolderID = nil
            searchResults = nil
        }
        let favorites = Set(games.filter(\.value.isFavorite).keys)
        let updated: [LibraryItem] = layout.keys(in: openFolderID, games: gameKeys, played: played, favorites: favorites).compactMap { key in
            if let game = games[key] { return .game(game) }
            guard let folder = layout.folders.first(where: { $0.id == key }) else { return nil }
            let members = layout.keys(in: key, games: gameKeys, favorites: favorites).compactMap { games[$0] }
            return members.isEmpty ? nil : .folder(folder, members)
        }
        if updated != items { items = updated }
    }

    private func change(_ next: LibraryLayout) {
        show(next)
        recordChange()
    }

    private func show(_ next: LibraryLayout) {
        layout = next
        preview = nil
        UserDefaults.standard.set(try? JSONEncoder().encode(layout), forKey: Self.layoutKey)
        withAnimation(Self.animation) { rebuild() }
    }

    static var animation: Animation? {
        UIAccessibility.isReduceMotionEnabled ? nil : .snappy(duration: 0.28)
    }

    // MARK: Folders

    func createNewFolder() {
        guard var folder = newFolder else { return }
        folder.members = gameKeys.filter(folder.members.contains)
        newFolder = nil
        var next = layout
        next.insert(folder)
        change(next)
    }

    func saveStyle(of folder: LibraryLayout.Folder) {
        guard let index = layout.folders.firstIndex(where: { $0.id == folder.id }) else { return }
        var next = layout
        next.folders[index] = folder
        change(next)
    }

    func dissolve(_ folder: String) {
        var next = layout
        next.dissolve(folder)
        change(next)
    }

    func takeOut(_ game: String) {
        guard let folder = openFolderID else { return }
        var next = layout
        next.release(game, from: folder)
        change(next)
    }

    func group(_ game: String, with target: String) {
        var next = layout
        let created = next.group(game, with: target, name: SettingsStore.shared.localized("New Folder"), games: gameKeys)
        change(next)
        styledFolder = created
    }

    func rename(_ key: String, to newKey: String) {
        var next = layout
        next.rename(key, to: newKey)
        starts[newKey] = starts[key]
        updatePlayed()
        change(next)
    }

    func move(_ key: String, beside target: String, after: Bool) {
        var next = layout
        next.move(key, beside: target, after: after, in: openFolderID, games: gameKeys, played: played)
        change(next)
    }

    // MARK: Editing

    func beginEditing(showingViewOptions: Bool = false) {
        undoSteps.removeAll()
        redoSteps.removeAll()
        if searchResults != nil { open(nil) }
        restore(snapshot())
        showsViewOptions = showingViewOptions
        isEditing = true
    }

    func endEditing(keepingChanges: Bool) {
        lifted = nil
        endDrag()
        recordChange()
        isEditing = false
        showsViewOptions = false
        if !keepingChanges, let first = undoSteps.first { restore(first) }
    }

    /// Changes in a row with the same name are undone together.
    func recordChange(repeating name: String? = nil) {
        guard isEditing, let current else { return }
        let next = snapshot()
        guard next != current else { return }
        if name == nil || name != repeatedChange || undoSteps.isEmpty { undoSteps.append(current) }
        redoSteps.removeAll()
        restore(next)
        repeatedChange = name
    }

    func undo() {
        guard let current, let last = undoSteps.popLast() else { return }
        redoSteps.append(current)
        restore(last)
    }

    func redo() {
        guard let current, let next = redoSteps.popLast() else { return }
        undoSteps.append(current)
        restore(next)
    }

    func sort(by sort: LibraryLayout.Sort?) {
        var next = layout
        next.sort = sort
        change(next)
    }

    private func snapshot() -> Snapshot {
        let appearance = GameLibraryAppearance.shared
        return Snapshot(
            layout: layout,
            portrait: appearance.snapshot(isLandscape: false),
            landscape: appearance.snapshot(isLandscape: true),
            display: appearance.libraryLayout,
            coverFlow: appearance.landscapeCoverFlowEnabled
        )
    }

    private func restore(_ next: Snapshot) {
        let appearance = GameLibraryAppearance.shared, now = snapshot()
        if next.portrait != now.portrait { appearance.restore(next.portrait, isLandscape: false) }
        if next.landscape != now.landscape { appearance.restore(next.landscape, isLandscape: true) }
        if next.display != now.display { appearance.libraryLayout = next.display }
        if next.coverFlow != now.coverFlow { appearance.landscapeCoverFlowEnabled = next.coverFlow }
        if next.layout != layout { show(next.layout) }
        current = next
        repeatedChange = nil
        canUndo = !undoSteps.isEmpty
        canRedo = !redoSteps.isEmpty
    }

    // MARK: Dragging

    /// Nothing shows until the drag is over the library: a hold can end without one, and the system does not tell.
    func beginDrag(_ key: String) -> NSItemProvider {
        lifted = key
        let provider = NSItemProvider()
        provider.registerDataRepresentation(forTypeIdentifier: UTType.data.identifier, visibility: .ownProcess) { reply in
            reply(Data(), nil)
            return nil
        }
        return provider
    }

    func dragEntered() {
        leaveTask?.cancel()
        if dragged != lifted { dragged = lifted }
    }

    /// On the way from one drop target to the next the drag is over neither for a moment.
    func dragExited() {
        stopHovering()
        leaveTask?.cancel()
        leaveTask = Task { [weak self] in
            try? await Task.sleep(for: .milliseconds(200))
            if !Task.isCancelled { self?.endDrag() }
        }
    }

    func hover(over target: String, middle: Bool, after: Bool) {
        guard let dragged, dragged != target else { return }
        guard middle, openFolderID == nil, games[dragged] != nil else {
            stopHovering()
            var next = layout
            next.move(dragged, beside: target, after: after, in: openFolderID, games: gameKeys, played: played)
            guard next != preview else { return }
            preview = next
            withAnimation(Self.animation) { rebuild() }
            return
        }
        guard hovered != target else { return }
        stopHovering()
        hovered = target
        hoverTask = Task { [weak self] in
            try? await Task.sleep(for: .milliseconds(450))
            if !Task.isCancelled { self?.groupTarget = target }
        }
    }

    private func stopHovering() {
        hoverTask?.cancel()
        hovered = nil
        groupTarget = nil
    }

    func drop(outOfFolder: Bool = false) -> Bool {
        guard let dragged else { return false }
        if outOfFolder {
            takeOut(dragged)
        } else if let groupTarget {
            group(dragged, with: groupTarget)
        } else if let preview {
            change(preview)
        }
        lifted = nil
        endDrag()
        return true
    }

    private func endDrag() {
        leaveTask?.cancel()
        stopHovering()
        dragged = nil
        guard preview != nil else { return }
        preview = nil
        withAnimation(Self.animation) { rebuild() }
    }
}
