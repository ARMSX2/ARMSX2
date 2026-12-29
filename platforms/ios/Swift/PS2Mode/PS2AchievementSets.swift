// PS2AchievementSets.swift — the whole achievement set of a library game, for PS2 Mode
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import Security

/// Asks RetroAchievements for one game's set at a time, as its list opens, with the player's Web API key.
@MainActor
final class PS2AchievementSets {
    enum State {
        case loading, needKey, failed
        /// `fetched` is nil for a copy kept from before, shown while offline.
        case loaded([Part], fetched: Date?)
    }

    /// The game's own set, or a bonus set.
    struct Part: Sendable {
        var id: Int, title: String, entries: [RetroAchievementEntry]
        var unlocked: Int { entries.filter(\.isUnlocked).count }
    }

    private(set) var states: [Int: State] = [:]
    /// -1 until RetroAchievements has said.
    private(set) var retroPoints = -1
    private var pointsRead = Date.distantPast
    private var loading: Set<Int> = []
    /// The games whose bonus sets are known, if there are any.
    private var knowsBonus: Set<Int> = []
    private let changed: @MainActor () -> Void

    init(changed: @escaping @MainActor () -> Void) { self.changed = changed }

    /// `game` as RetroAchievements numbers it. With `withBonus` its bonus sets follow, asked for by its disc.
    func load(_ game: Int, disc: String, title: String, user: String, withBonus: Bool, force: Bool = false) {
        guard !loading.contains(game) else { return }
        if !force, case .loaded(_, let fetched?) = states[game], Date.now.timeIntervalSince(fetched) < 300, !withBonus || knowsBonus.contains(game) { return }
        let key = PS2AchievementKey.value
        guard !key.isEmpty, !user.isEmpty else {
            states[game] = .needKey
            return changed()
        }
        let before = states[game]
        var bonuses: [Part] = []
        if case .loaded(let parts, _) = before { bonuses = Array(parts.dropFirst()) } else { states[game] = .loading }
        loading.insert(game)
        Task {
            defer {
                loading.remove(game)
                changed()
            }
            guard let own = await Self.fetch(game, user, key) else {
                if case .loaded = before {} else { states[game] = .failed }
                return
            }
            // Logged out in the meantime.
            guard states[game] != nil else { return }
            let part = Part(id: 0, title: title, entries: own.entries)
            let fetched = own.isFresh ? Date.now : nil
            // Shown while the bonus sets are asked for, with those from before.
            states[game] = .loaded([part] + bonuses, fetched: fetched)
            changed()
            guard withBonus else { return }
            let answer: String = await withCheckedContinuation { done in
                ARMSX2Bridge.fetchRetroAchievementsSets(forImage: disc) { done.resume(returning: $0) }
            }
            guard !answer.isEmpty else { return }
            var asked: [Part] = []
            for set in Self.bonusSets(in: Data(answer.utf8)) {
                if let bonus = await Self.fetch(set.game, user, key) {
                    asked.append(Part(id: set.id, title: set.title, entries: bonus.entries))
                } else if let kept = bonuses.first(where: { $0.id == set.id }) {
                    asked.append(kept)
                }
            }
            guard states[game] != nil else { return }
            knowsBonus.insert(game)
            states[game] = .loaded([part] + asked, fetched: fetched)
        }
    }

    /// For who logs in next; the key belongs to who logs out.
    func forget() {
        PS2AchievementKey.value = ""
        (states, knowsBonus, retroPoints, pointsRead) = ([:], [], -1, .distantPast)
    }

    func readRetroPoints(user: String, force: Bool = false) {
        let key = PS2AchievementKey.value
        guard !key.isEmpty, !user.isEmpty else {
            retroPoints = -1
            return
        }
        guard force || Date.now.timeIntervalSince(pointsRead) > 300 else { return }
        pointsRead = .now
        Task {
            guard let data = await Self.ask("API_GetUserProfile", ["u": user, "y": key]),
                  let answer = try? JSONSerialization.jsonObject(with: data) as? [String: Any], let points = Self.number(answer["TotalTruePoints"]) else { return }
            retroPoints = points
            changed()
        }
    }

    // MARK: Asking

    private nonisolated static func ask(_ name: String, _ values: [String: String]) async -> Data? {
        var address = URLComponents(string: "https://retroachievements.org/API/\(name).php")!
        address.queryItems = values.map { URLQueryItem(name: $0.key, value: $0.value) }
        // Not kept by the system: the address holds the key.
        guard let url = address.url, let (data, answer) = try? await URLSession(configuration: .ephemeral).data(from: url),
              (answer as? HTTPURLResponse)?.statusCode == 200 else { return nil }
        return data
    }

    private nonisolated static func fetch(_ game: Int, _ user: String, _ key: String) async -> (entries: [RetroAchievementEntry], isFresh: Bool)? {
        let folder = URL.cachesDirectory.appendingPathComponent("RetroAchievements", isDirectory: true)
        let kept = folder.appendingPathComponent("set-\(user.lowercased().filter { $0.isLetter || $0.isNumber })-\(game).json")
        if let data = await ask("API_GetGameInfoAndUserProgress", ["g": "\(game)", "u": user, "y": key]), let entries = entries(in: data) {
            try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            try? data.write(to: kept, options: .atomic)
            return (entries, true)
        }
        return (try? Data(contentsOf: kept)).flatMap(entries).map { ($0, false) }
    }

    // MARK: Reading

    /// The site writes some numbers as text.
    nonisolated static func number(_ value: Any?) -> Int? { (value as? NSNumber)?.intValue ?? (value as? String).flatMap { Int($0) } }

    /// The achievements of a game's answer in the set's own order; nil when it isn't one.
    nonisolated static func entries(in data: Data) -> [RetroAchievementEntry]? {
        guard let answer = try? JSONSerialization.jsonObject(with: data) as? [String: Any], let raw = answer["Achievements"] else { return nil }
        // By their ids, but a set without any comes as an empty list.
        let list = (raw as? [String: Any]).map { Array($0.values) } ?? raw as? [Any] ?? []
        let dates = DateFormatter()
        dates.locale = Locale(identifier: "en_US_POSIX")
        dates.timeZone = TimeZone(identifier: "UTC")
        dates.dateFormat = "yyyy-MM-dd HH:mm:ss"
        let order = { (item: [String: Any]) in (number(item["DisplayOrder"]) ?? 0, number(item["ID"]) ?? 0) }
        return list.compactMap { $0 as? [String: Any] }.sorted { order($0) < order($1) }.compactMap { item in
            func text(_ name: String) -> String { item[name] as? String ?? "" }
            let earned = [text("DateEarnedHardcore"), text("DateEarned")].first { !$0.isEmpty }
            let types = ["missable": 1, "progression": 2, "win_condition": 3]
            return RetroAchievementEntry(dictionary: [
                .id: (number(item["ID"]) ?? 0) as NSNumber, .title: text("Title"), .description: text("Description"),
                .points: (number(item["Points"]) ?? 0) as NSNumber, .state: (earned == nil ? 1 : 2) as NSNumber,
                .achievementType: (types[text("Type")] ?? 0) as NSNumber,
                .unlockTime: (earned.flatMap(dates.date)?.timeIntervalSince1970 ?? 0) as NSNumber,
                // The grey badge for one still locked.
                .badgePath: text("BadgeName").isEmpty ? "" : "https://media.retroachievements.org/Badge/\(text("BadgeName"))\(earned == nil ? "_lock" : "").png",
            ])
        }
    }

    /// The bonus sets of the core's answer, each with the game its achievements are listed under.
    nonisolated static func bonusSets(in data: Data) -> [(id: Int, game: Int, title: String)] {
        let answer = try? JSONSerialization.jsonObject(with: data) as? [String: Any]
        return (answer?["sets"] as? [[String: Any]] ?? []).compactMap { set in
            guard number(set["type"]) == 1, let id = number(set["id"]), let game = number(set[ARMSX2RAStateKey.gameId.rawValue]) else { return nil }
            return (id, game, set["title"] as? String ?? "")
        }
    }
}

/// The player's Web API key, in the Keychain of this device only.
@MainActor
enum PS2AchievementKey {
    /// Read once, as its row asks every frame.
    private static var known: String?
    private static let query: [String: any Sendable] = [
        kSecClass as String: kSecClassGenericPassword as String, kSecAttrService as String: "armsx2.retroachievements", kSecAttrAccount as String: "web-api-key",
    ]

    static var value: String {
        get {
            if let known { return known }
            var found: CFTypeRef?
            let read = query.merging([kSecReturnData as String: true]) { $1 }
            let answer = SecItemCopyMatching(read as CFDictionary, &found)
            // Locked, say: asked again later.
            guard answer == errSecSuccess || answer == errSecItemNotFound else { return "" }
            let value = (found as? Data).map { String(decoding: $0, as: UTF8.self) } ?? ""
            known = value
            return value
        }
        set {
            known = newValue
            SecItemDelete(query as CFDictionary)
            guard !newValue.isEmpty else { return }
            let add = query.merging([kSecValueData as String: Data(newValue.utf8), kSecAttrAccessible as String: kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly as String]) { $1 }
            SecItemAdd(add as CFDictionary, nil)
        }
    }
}
#endif
