// LibraryLayout.swift — The player's own folders and order for the game library
// SPDX-License-Identifier: GPL-3.0+

import Foundation

/// Games are stored by key, so a folder survives a partial scan or a disconnected drive.
struct LibraryLayout: Codable, Equatable {
    struct Folder: Codable, Equatable, Identifiable {
        var id = "folder:" + UUID().uuidString
        var name = ""
        var symbol = "folder.fill"
        /// Nil follows the app's accent colour.
        var color: SavedPaletteColor?
        var transparency = 0.5
        /// The one game or photo on the cover. With neither, the first covers are stacked.
        var coverGame: String?
        var photo: UUID?
        var members: [String] = []
    }

    var folders: [Folder] = []
    /// Nil until something is moved: the folders, then the games as they are always sorted.
    var order: [String]?

    func keys(in folder: String?, games: [String]) -> [String] {
        if let folder {
            let present = Set(games)
            return folders.first { $0.id == folder }?.members.filter(present.contains) ?? []
        }
        let filed = Set(folders.flatMap(\.members))
        let keys = folders.map(\.id) + games.filter { !filed.contains($0) }
        guard let order else { return keys }
        let present = Set(keys), known = Set(order)
        return order.filter(present.contains) + keys.filter { !known.contains($0) }
    }

    mutating func move(_ key: String, beside target: String, after: Bool, in folder: String?, games: [String]) {
        if let index = folders.firstIndex(where: { $0.id == folder }) {
            folders[index].members.move(key, beside: target, after: after)
        } else {
            keepOrder(games: games)
            order?.move(key, beside: target, after: after)
        }
    }

    /// Returns the folder that two games dropped on each other become.
    mutating func group(_ game: String, with target: String, name: String, games: [String]) -> Folder? {
        keepOrder(games: games)
        if let index = folders.firstIndex(where: { $0.id == target }) {
            order?.removeAll { $0 == game }
            folders[index].members.append(game)
            return nil
        }
        let folder = Folder(name: name, members: [target, game])
        insert(folder, at: target)
        return folder
    }

    mutating func insert(_ folder: Folder, at target: String? = nil) {
        folders.append(folder)
        guard let target = target ?? order?.first(where: folder.members.contains),
              let index = order?.firstIndex(of: target) else { return }
        order?.insert(folder.id, at: index)
        order?.removeAll(where: folder.members.contains)
    }

    mutating func release(_ game: String, from id: String) {
        guard let index = folders.firstIndex(where: { $0.id == id }) else { return }
        folders[index].members.removeAll { $0 == game }
        if folders[index].coverGame == game { folders[index].coverGame = nil }
        if let place = order?.firstIndex(of: id) { order?.insert(game, at: place + 1) }
        if folders[index].members.isEmpty { dissolve(id) }
    }

    mutating func dissolve(_ id: String) {
        guard let index = folders.firstIndex(where: { $0.id == id }) else { return }
        let folder = folders.remove(at: index)
        if let place = order?.firstIndex(of: id) {
            order?.replaceSubrange(place...place, with: folder.members)
        }
    }

    /// The game's file has a new name, such as a CHD that took the place of its ISO.
    mutating func rename(_ key: String, to newKey: String) {
        guard !folders.contains(where: { $0.members.contains(newKey) }) else { return }
        // The new file was listed on its own until now.
        order?.removeAll { $0 == newKey }
        order = order?.map { $0 == key ? newKey : $0 }
        for index in folders.indices {
            folders[index].members = folders[index].members.map { $0 == key ? newKey : $0 }
            if folders[index].coverGame == key { folders[index].coverGame = newKey }
        }
    }

    private mutating func keepOrder(games: [String]) {
        let known = Set(order ?? [])
        order = (order ?? []) + keys(in: nil, games: games).filter { !known.contains($0) }
    }
}

private extension [String] {
    mutating func move(_ key: String, beside target: String, after: Bool) {
        guard key != target, let from = firstIndex(of: key), contains(target) else { return }
        remove(at: from)
        insert(key, at: firstIndex(of: target)! + (after ? 1 : 0))
    }
}
