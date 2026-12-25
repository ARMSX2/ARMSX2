// PS2Achievements.swift — RetroAchievements as PS2 Mode's lists
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import AVFoundation
import UIKit

/// The account, signed in to on the keyboard, and the running game's achievements as their badges, each
/// opening as a page, with its leaderboards. With no game running, the library's games with progress
/// stand in its place. The options are the app's own RetroAchievements pane.
@MainActor
final class PS2Achievements {
    private let controller: PS2Controller
    private var state: [ARMSX2RAStateKey: Any] = [:]
    private var entries: [RetroAchievementEntry] = []
    private var sets: [RetroAchievementSet] = []
    private var boards: [RetroLeaderboard] = []
    private var filter = RetroAchievementFilter.all
    private var isLoggingIn = false
    /// What was chosen, which the core takes a moment to hold.
    private var indicatorPlace: Int?
    private var watching: [any NSObjectProtocol] = []
    private var library: [PS2Node] = []
    private lazy var whole = PS2AchievementSets { [weak controller] in controller?.reload() }
    private var reading: Task<Void, Never>?
    private var boardErrors: [Int: String] = [:]

    private let askForFile: @MainActor (PS2FileRequest) -> Void

    init(_ controller: PS2Controller, askForFile: @escaping @MainActor (PS2FileRequest) -> Void) {
        (self.controller, self.askForFile) = (controller, askForFile)
    }

    private func bool(_ key: ARMSX2RAStateKey) -> Bool { (state[key] as? NSNumber)?.boolValue ?? false }
    private func int(_ key: ARMSX2RAStateKey) -> Int { (state[key] as? NSNumber)?.intValue ?? 0 }
    private func string(_ key: ARMSX2RAStateKey) -> String { state[key] as? String ?? "" }

    func node() -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in rows() }
        folder.onOpen = { [unowned self] in
            read()
            whole.readRetroPoints(user: string(.username))
            guard watching.isEmpty else { return }
            watching = [Notification.Name.ARMSX2RetroAchievementsStateChanged, .ARMSX2RetroAchievements].map { name in
                NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                    MainActor.assumeIsolated {
                        self?.read()
                        self?.controller.reload()
                    }
                }
            }
        }
        folder.onClose = { [unowned self] in
            watching.forEach { NotificationCenter.default.removeObserver($0) }
            watching = []
        }
        return PS2Node(key: "ra", title: ps2Text("RetroAchievements"), kind: .folder(folder))
    }

    private func read() {
        state = ARMSX2Bridge.retroAchievementsState()
        entries = ARMSX2Bridge.retroAchievementsForCurrentGame().compactMap { RetroAchievementEntry(dictionary: $0) }
        sets = ARMSX2Bridge.retroAchievementsSubsets().map(RetroAchievementSet.init)
        boards = ARMSX2Bridge.retroAchievementsLeaderboards().map(RetroLeaderboard.init)
    }

    private func rows() -> [PS2Node] {
        let isLoggedIn = bool(.loggedIn), hasAccount = isLoggedIn || bool(.savedLogin)
        let logIn = PS2Node(key: "ra.logIn", title: ps2Text(isLoggingIn ? "Logging In..." : hasAccount ? "Log In Again" : "Log In"),
                            kind: .action { [unowned self] in self.logIn() })
        guard hasAccount else {
            return [
                .line("ra.about", ps2Text("Trophies for PS2 games, with a free account."), .dim), logIn,
                PS2Node(key: "ra.website", title: ps2Text("Create an account or browse sets on retroachievements.org ↗"), kind: .action {
                    UIApplication.shared.open(URL(string: "https://retroachievements.org")!)
                }),
                options(),
            ]
        }
        let retroPoints = whole.retroPoints < 0 ? "" : "  \(whole.retroPoints) RetroPoints"
        let points = isLoggedIn ? "\(int(.points)) HC  \(int(.softcorePoints)) SC\(retroPoints)" : ps2Text("Not connected — log in again")
        var list = [PS2Node(key: "ra.account", title: string(.displayName), kind: .action {}, value: { points })]
        if !isLoggedIn { list.append(logIn) }
        if !string(.richPresence).isEmpty { list.append(.line("ra.presence", string(.richPresence), .dim)) }
        if bool(.hasActiveGame) {
            if sets.count > 1 {
                list += sets.map { achievements("\($0.title) (\($0.unlocked)/\($0.total))", of: $0.id) }
            } else if entries.isEmpty {
                list.append(.line("ra.none", ps2Text("No achievements found for this game."), .dim))
            } else {
                list.append(achievements("\(ps2Text("Achievements")) (\(int(.unlockedAchievements))/\(int(.totalAchievements)))"))
            }
            if !boards.isEmpty { list.append(leaderboards()) }
        } else if isLoggedIn {
            list.append(libraryGames())
        }
        return list + [options(), webKey(), PS2Node(key: "ra.logOut", title: ps2Text("Log Out"), kind: .action { [unowned self] in
            controller.ask("\(ps2Text("Log Out"))\n\(ps2Text("Signs out of RetroAchievements on this device. Achievements you unlocked stay on your account."))") { [unowned self] in
                ARMSX2Bridge.logoutRetroAchievements()
                whole.forget()
            }
        })]
    }

    private func options() -> PS2Node {
        PS2Node(key: "ra.options", title: ps2Text("Options"), kind: PS2SettingsHost.kind(.retroAchievements, controller) { [unowned self] in popups() })
    }

    /// Where the pop-ups show, how large and how loud, which the app's own pane does not have.
    private func popups() -> [PS2Node] {
        let places = [
            ps2Text("Top Left"), ps2Text("Top"), ps2Text("Top Right"), ps2Text("Left"), ps2Text("Centre"), ps2Text("Right"),
            ps2Text("Bottom Left"), ps2Text("Bottom"), ps2Text("Bottom Right"),
        ]
        func place(_ key: String, _ title: String, get: @escaping @MainActor () -> Int, set: @escaping @MainActor (Int) -> Void) -> PS2Node {
            PS2Node(key: key, title: title, kind: .setting(.choice(labels: places, get: get, set: set)), value: { places.indices.contains(get()) ? places[get()] : nil })
        }
        func percent(_ key: String, _ title: String, _ setting: Setting<Int>, _ range: ClosedRange<Double>, _ details: String) -> PS2Node {
            PS2Node(key: key, title: title, kind: .setting(.range(range, step: 5, get: { Double(setting.load()) }, set: { setting.write(Int($0)) }, format: { "\(Int($0))%" })),
                    value: { "\(setting.load())%" }, details: details)
        }
        let sound = Self.unlockSound
        return [
            place("ra.popups.place", ps2Text("Notification Location"), get: { AchievementPopup.position.load() }, set: { AchievementPopup.position.write($0) }),
            percent("ra.popups.size", ps2Text("Notification size"), AchievementPopup.percent, 50...250, ps2Text("Size of achievement popups and in-game indicators, text and icons alike.")),
            place("ra.indicators.place", ps2Text("Indicator Location"),
                  get: { [unowned self] in indicatorPlace ?? (ARMSX2Bridge.retroAchievementsIndicators()[.overlayPosition] as? NSNumber)?.intValue ?? 8 },
                  set: { [unowned self] in
                      indicatorPlace = $0
                      ARMSX2Bridge.setRetroAchievementsOverlayPosition(Int32($0))
                  }),
            percent("ra.sound.volume", ps2Text("Sound Volume"), AchievementPopup.soundVolume, 0...100, ps2Text("Volume of the achievement unlock sound.")),
            PS2Node(key: "ra.sound.unlock", title: ps2Text("Achievement unlock sound"), kind: .action { [unowned self] in
                askForFile(.open([.audio]) { [unowned self] in takeSound($0) })
            }, value: { sound?.lastPathComponent ?? ps2Text("Default") }, options: sound == nil ? [] : [PS2Option(title: ps2Text("Reset")) { [unowned self] in takeSound(nil) }]),
        ]
    }

    private static let soundFolder = URL.documentsDirectory.appendingPathComponent("unlock-sound", isDirectory: true)
    private static var unlockSound: URL? {
        try? FileManager.default.contentsOfDirectory(at: soundFolder, includingPropertiesForKeys: nil, options: .skipsHiddenFiles).first
    }

    /// The player's own sound for an unlock; nil goes back to the app's.
    private func takeSound(_ url: URL?) {
        let manager = FileManager.default
        if let url, (try? AVAudioPlayer(contentsOf: url)) == nil { return controller.tell(ps2Text("This file can't be played.")) }
        do {
            if manager.fileExists(atPath: Self.soundFolder.path) { try manager.removeItem(at: Self.soundFolder) }
            if let url {
                try manager.createDirectory(at: Self.soundFolder, withIntermediateDirectories: true)
                try manager.copyItem(at: url, to: Self.soundFolder.appendingPathComponent(url.lastPathComponent))
            }
        } catch { controller.tell(error.localizedDescription) }
        controller.reload()
    }

    /// The key RetroAchievements gives for its lists, which its sign-in does not open.
    private func webKey() -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            [
                PS2Node(key: "ra.key", title: ps2Text("Web API key"), kind: .setting(.text(get: { PS2AchievementKey.value }, set: { [unowned self] in
                    PS2AchievementKey.value = $0.trimmingCharacters(in: .whitespacesAndNewlines)
                    whole.readRetroPoints(user: string(.username), force: true)
                }, isSecret: true)), value: { PS2AchievementKey.value.isEmpty ? nil : "********" },
                    details: ps2Text("While authenticated, visit %@ on the RetroAchievements website. Find the \"Keys\" section on the page. Copy the web API key value and input it to sync your library.", ps2Text("your control panel"))),
                PS2Node(key: "ra.key.page", title: ps2Text("your control panel"), kind: .action {
                    UIApplication.shared.open(URL(string: "https://retroachievements.org/controlpanel.php")!)
                }),
            ]
        }
        return PS2Node(key: "ra.webKey", title: ps2Text("Web API key"), kind: .folder(folder))
    }

    private func logIn() {
        guard !isLoggingIn else { return }
        controller.type(ps2Text("Username"), string(.username)) { [unowned self] typed in
            let name = typed.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !name.isEmpty else { return }
            controller.type(ps2Text("Password"), isSecret: true) { [unowned self] password in
                guard !password.isEmpty else { return }
                isLoggingIn = true
                ARMSX2Bridge.loginRetroAchievements(username: name, password: password) { [weak self] isDone, message in
                    Task { @MainActor in
                        guard let self else { return }
                        self.isLoggingIn = false
                        self.read()
                        self.controller.reload()
                        if !isDone { self.controller.tell("\(ps2Text("Login Failed"))\n\(ps2Text(message))") }
                    }
                }
            }
        }
    }

    // MARK: The running game

    /// The game's achievements, or with bonus sets loaded those of one `set`.
    private func achievements(_ title: String, of set: Int? = nil) -> PS2Node {
        let folder = PS2Folder(.grid) { [unowned self] in
            let shown = entries.filter { (set == nil || $0.subsetId == set) && filter.includes($0) }
            return shown.isEmpty ? [.line("ra.list.none", ps2Text("No achievements match this filter."))] : shown.map(page)
        }
        folder.tools = { [unowned self] in
            RetroAchievementFilter.allCases.map { choice in PS2Option(title: ps2Text(choice.rawValue)) { [unowned self] in filter = choice } }
        }
        return PS2Node(key: "ra.list:\(set ?? 0)", title: title, kind: .folder(folder))
    }

    private func page(_ entry: RetroAchievementEntry) -> PS2Node {
        let title = entry.title.isEmpty ? ps2Text("Untitled Achievement") : entry.title
        let badge = entry.badgePath.map { path in
            if path.hasPrefix("https:"), let url = URL(string: path) { return PS2Art.web(url) }
            return PS2Art.picture(key: path) {
                // The core is still downloading a badge asked for the first time.
                for _ in 0..<20 {
                    if let image = UIImage(contentsOfFile: path) { return image }
                    try? await Task.sleep(for: .milliseconds(500))
                }
                return nil
            }
        }
        let folder = PS2Folder(.text) {
            let status = if entry.isUnsupported { ps2Text("Unsupported") }
                else if entry.isUnofficial { ps2Text("Unofficial") }
                else if entry.isUnlocked { ps2Text("Unlocked") + (entry.unlockDate.map { " \(PS2Clock.date($0))" } ?? "") }
                else { ps2Text("Locked") }
            let facts = ["\(entry.points) \(ps2Text("points"))", entry.typeBadge.map { ps2Text($0.title) } ?? "", entry.measuredProgress, status]
            var lines = [
                PS2Node.line("ra.title", title, .heading), .line("ra.description", entry.description),
                .line("ra.facts", facts.filter { !$0.isEmpty }.joined(separator: "   "), .dim),
            ]
            if let badge { lines.insert(.picture("ra.badge", badge), at: 0) }
            return lines
        }
        return PS2Node(key: "ra:\(entry.id)", title: title, kind: .folder(folder), art: badge)
    }

    // MARK: Leaderboards

    private func leaderboards() -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            boards.map { board in
                let folder = PS2Folder(.rows) { [unowned self] in scores(board) }
                folder.onOpen = { [unowned self] in load(board) }
                return PS2Node(key: "ra.board:\(board.id)", title: board.title, kind: .folder(folder),
                               details: board.description.isEmpty ? nil : board.description)
            }
        }
        return PS2Node(key: "ra.boards", title: "\(ps2Text("Leaderboards")) (\(boards.count))", kind: .folder(folder))
    }

    private func scores(_ board: RetroLeaderboard) -> [PS2Node] {
        var list = board.description.isEmpty ? [] : [PS2Node.line("ra.board.about", board.description, .dim)]
        if let error = boardErrors[board.id] {
            return list + [.line("ra.board.error", error, .dim), PS2Node(key: "ra.board.again", title: ps2Text("Try Again"), kind: .action { [unowned self] in load(board) })]
        }
        guard let page = RetroLeaderboardCache.pages[board.id] else { return list + [.line("ra.board.loading", ps2Text("Loading"), .dim)] }
        func row(_ entry: RetroLeaderboardEntry, _ part: String) -> PS2Node {
            PS2Node(key: "ra.\(part).\(entry.id)", title: "#\(entry.rank) \(entry.user)", kind: .action {}, value: { entry.score })
        }
        if page.nearby.contains(where: \.isSelf) {
            list += [.line("ra.board.mine", ps2Text("Your Rank"), .dim)] + page.nearby.map { row($0, "near") }
        }
        return list + (page.top.isEmpty ? [.line("ra.board.none", ps2Text("Nobody has a score here yet."), .dim)]
            : [.line("ra.board.top", ps2Text("Top %d of %d", page.top.count, page.total), .dim)] + page.top.map { row($0, "top") })
    }

    /// As the app's leaderboard page loads one: the top 50, and the ten around the player.
    private func load(_ board: RetroLeaderboard) {
        let id = board.id
        if let page = RetroLeaderboardCache.pages[id], Date().timeIntervalSince(page.fetchedAt) < RetroLeaderboardCache.lifetime { return }
        boardErrors[id] = nil
        ARMSX2Bridge.fetchRetroAchievementsLeaderboard(id: id, first: 1, count: 50) { [weak self] top, total, error in
            ARMSX2Bridge.fetchRetroAchievementsLeaderboard(id: id, first: 0, count: 10) { nearby, _, _ in
                let best = top.map(RetroLeaderboardEntry.init), near = nearby.map(RetroLeaderboardEntry.init)
                // The bridge answers on the main queue.
                MainActor.assumeIsolated {
                    if let error {
                        self?.boardErrors[id] = error
                    } else {
                        RetroLeaderboardCache.pages[id] = RetroLeaderboardPage(top: best, nearby: near, total: total, fetchedAt: Date())
                    }
                    self?.controller.reload()
                }
            }
        }
    }

    // MARK: The library

    private func libraryGames() -> PS2Node {
        let folder = PS2Folder(.rows) { [unowned self] in
            if !library.isEmpty { return library }
            return [.line("ra.library.none", reading == nil ? ps2Text("No progress yet") : ps2Text("Loading"), .dim)]
        }
        folder.onOpen = { [unowned self] in readLibrary() }
        folder.onClose = { [unowned self] in reading?.cancel() }
        return PS2Node(key: "ra.library", title: ps2Text("Library progress"), kind: .folder(folder))
    }

    /// Every achievement of a game that isn't running; with bonus sets, a list of each.
    private func wholeSet(_ game: Int, _ disc: String, _ title: String) -> PS2Folder {
        let load: @MainActor (Bool) -> Void = { [unowned self] force in
            let withBonus = ARMSX2Bridge.getINIBool("Achievements", key: "BonusSets", defaultValue: true)
            whole.load(game, disc: disc, title: ps2Text("Achievements"), user: string(.username), withBonus: withBonus, force: force)
        }
        func list(_ part: PS2AchievementSets.Part) -> [PS2Node] {
            let shown = part.entries.filter(filter.includes)
            return shown.isEmpty ? [.line("ra.whole.none", part.entries.isEmpty ? ps2Text("No achievements found for this game.") : ps2Text("No achievements match this filter."))] : shown.map(page)
        }
        let filters: [PS2Option] = RetroAchievementFilter.allCases.map { choice in PS2Option(title: ps2Text(choice.rawValue)) { [unowned self] in filter = choice } }
        let folder = PS2Folder(.grid) { [unowned self] in
            switch whole.states[game] {
            case .loaded(let parts, _) where parts.count > 1:
                return parts.map { part in
                    let folder = PS2Folder(.grid) { list(part) }
                    folder.tools = { filters }
                    return PS2Node(key: "ra.whole:\(part.id)", title: "\(part.title) (\(part.unlocked)/\(part.entries.count))", kind: .folder(folder),
                                   art: part.entries.first?.badgePath.flatMap { URL(string: $0) }.map(PS2Art.web))
                }
            case .loaded(let parts, _): return parts.first.map(list) ?? []
            case .needKey: return [.line("ra.whole.key", ps2Text("Enter your Web API key to see every achievement in this game."))]
            case .failed: return [.line("ra.whole.failed", "\(ps2Text("Could not load the achievements"))\n\(ps2Text("Check your connection and your Web API key, then refresh."))")]
            case .loading, nil: return [.line("ra.whole.loading", ps2Text("Loading"))]
            }
        }
        folder.tools = { filters + [PS2Option(title: ps2Text("Refresh")) { load(true) }] }
        folder.onOpen = { load(false) }
        return folder
    }

    /// One game at a time, and no further once the list is closed: a disc not seen before is read for its
    /// hash, and a game can't boot during that.
    private func readLibrary() {
        reading?.cancel()
        library = []
        let games = GameLibraryModel.shared.games.sorted { $0.displayName.localizedStandardCompare($1.displayName) == .orderedAscending }
        reading = Task { [weak self] in
            for game in games {
                guard let path = game.fileURL?.path else { continue }
                let counts: [Int]? = await withCheckedContinuation { done in
                    ARMSX2Bridge.fetchRetroAchievementsProgress(forImage: path) { progress in
                        func number(_ key: ARMSX2RAStateKey) -> Int? { (progress?[key] as? NSNumber)?.intValue }
                        guard let unlocked = number(.unlockedAchievements), let total = number(.totalAchievements) else { return done.resume(returning: nil) }
                        done.resume(returning: [unlocked, total, number(.unlockedHardcore) ?? 0, number(.gameId) ?? 0])
                    }
                }
                guard let self, !Task.isCancelled else { return }
                guard let counts else { continue }
                let value = ps2Text("%d of %d", counts[0], counts[1]) + (counts[2] > 0 ? "  \(ps2Text("%d in Hardcore", counts[2]))" : "")
                library.append(PS2Node(key: "ra.game:\(game.id)", title: game.displayName, kind: .folder(wholeSet(counts[3], path, game.displayName)), value: { value }))
                controller.reload()
            }
            self?.reading = nil
            self?.controller.reload()
        }
    }
}
#endif
