// GameDisplayNameStore.swift — The name a game is shown under: the player's own, the database's or the file's
// SPDX-License-Identifier: GPL-3.0+

import Foundation

@MainActor
final class GameDisplayNameStore {
    static let shared = GameDisplayNameStore()

    private static let defaultsKey = "ARMSX2iOSGameDisplayNames"
    private static let titlesKey = "ARMSX2iOSGameTitles"
    private var namesByIdentifier: [String: String]
    /// Kept, as a game started by a link has a name before the library is read.
    private var titlesByIdentifier: [String: String]

#if ARMSX2_PS2_MODE
    /// Off, every game goes by its own name; the given names are kept.
    static var showsCustomNames: Bool {
        get { UserDefaults.standard.object(forKey: "ps2.customNames") as? Bool ?? true }
        set { UserDefaults.standard.set(newValue, forKey: "ps2.customNames") }
    }
#endif

    private init(defaults: UserDefaults = .standard) {
        namesByIdentifier = defaults.dictionary(forKey: Self.defaultsKey)?
            .compactMapValues { $0 as? String } ?? [:]
        titlesByIdentifier = defaults.dictionary(forKey: Self.titlesKey)?
            .compactMapValues { $0 as? String } ?? [:]
    }

    /// Takes a boot name: a local game's file name, an external game's path.
    func displayName(for identifier: String) -> String {
#if ARMSX2_PS2_MODE
        guard Self.showsCustomNames else { return defaultName(for: identifier) }
#endif
        return namesByIdentifier[identifier] ?? defaultName(for: identifier)
    }

    /// The given name, also while given names are not shown: Rename starts from it, or it would be lost unseen.
    func givenName(for identifier: String) -> String? {
        namesByIdentifier[identifier]
    }

    private func defaultName(for identifier: String) -> String {
        titlesByIdentifier[identifier] ?? ((identifier as NSString).lastPathComponent as NSString).deletingPathExtension
    }

    /// Games with the same title, such as two versions of one, keep their file names.
    func setTitles(_ titles: [String: String]) {
        let games = Dictionary(grouping: titles.keys) { titles[$0]?.lowercased() }
        let unique = titles.filter { games[$0.value.lowercased()]?.count == 1 }
        guard unique != titlesByIdentifier else { return }
        titlesByIdentifier = unique
        UserDefaults.standard.set(unique, forKey: Self.titlesKey)
    }

    func setDisplayName(
        _ proposedName: String,
        for identifier: String
    ) {
        let name = sanitizedName(proposedName)
        if name.isEmpty || name == defaultName(for: identifier) {
            namesByIdentifier.removeValue(forKey: identifier)
        } else {
            namesByIdentifier[identifier] = name
        }
        UserDefaults.standard.set(
            namesByIdentifier,
            forKey: Self.defaultsKey
        )
    }

    func moveDisplayName(from oldIdentifier: String, to newIdentifier: String) {
        guard let name = namesByIdentifier.removeValue(forKey: oldIdentifier) else { return }
        namesByIdentifier[newIdentifier] = name
        UserDefaults.standard.set(namesByIdentifier, forKey: Self.defaultsKey)
    }

    func copyDisplayName(from oldIdentifier: String, to newIdentifier: String) {
        guard let name = namesByIdentifier[oldIdentifier] else { return }
        namesByIdentifier[newIdentifier] = name
        UserDefaults.standard.set(namesByIdentifier, forKey: Self.defaultsKey)
    }

    private func sanitizedName(_ value: String) -> String {
        value
            .components(separatedBy: .newlines)
            .joined(separator: " ")
            .trimmingCharacters(in: .whitespacesAndNewlines)
            .prefix(120)
            .description
    }
}
