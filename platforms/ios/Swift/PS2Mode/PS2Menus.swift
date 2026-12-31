// PS2Menus.swift — what PS2 Mode's lists hold: the Browser's pages, System Configuration, Version Information
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Foundation
import SwiftUI
import UIKit

/// How PS2 Mode is set up, in its own settings.
@MainActor
enum PS2Choices {
    enum BrowserArt: Int { case icons, covers, covers3D }
    /// What lights the Browser's room: the console's white, the chosen icon's colours, every colour in
    /// turn, or the player's own.
    enum BrowserColor: Int { case standard, dynamic, cycle, custom }

    private static let defaults = UserDefaults.standard

    /// System Configuration shows several settings at once, or one at a time as the console does.
    static var showsList: Bool {
        get { defaults.object(forKey: "ps2.sysconf.list") as? Bool ?? true }
        set { defaults.set(newValue, forKey: "ps2.sysconf.list") }
    }

    static var browserArt: BrowserArt {
        get { BrowserArt(rawValue: defaults.integer(forKey: "ps2.browserArt")) ?? .icons }
        set { defaults.set(newValue.rawValue, forKey: "ps2.browserArt") }
    }

    /// The chosen icon turns, as on the console.
    static var iconsSpin: Bool {
        get { defaults.object(forKey: "ps2.browser.spin") as? Bool ?? true }
        set { defaults.set(newValue, forKey: "ps2.browser.spin") }
    }

    static var shape: PS2Renderer.Shape {
        get { PS2Renderer.Shape(rawValue: defaults.integer(forKey: "ps2.aspectMode")) ?? .full }
        set { defaults.set(newValue.rawValue, forKey: "ps2.aspectMode") }
    }

    static var asksBeforeLeaving: Bool {
        get { defaults.object(forKey: "ps2.browser.askLeave") as? Bool ?? true }
        set { defaults.set(newValue, forKey: "ps2.browser.askLeave") }
    }

    static var sortsByRecent: Bool {
        get { defaults.bool(forKey: "ps2.browser.sortRecent") }
        set { defaults.set(newValue, forKey: "ps2.browser.sortRecent") }
    }

    static var playsMusic: Bool {
        get { defaults.object(forKey: "ps2.music") as? Bool ?? true }
        set { defaults.set(newValue, forKey: "ps2.music") }
    }

    /// In percent.
    static var musicVolume: Double {
        get { min(max(defaults.object(forKey: "ps2.musicVolume") as? Double ?? 50, 0), 100) }
        set { defaults.set(newValue, forKey: "ps2.musicVolume") }
    }

    static var browserColor: BrowserColor {
        get { BrowserColor(rawValue: defaults.integer(forKey: "ps2.browserColor")) ?? .standard }
        set { defaults.set(newValue.rawValue, forKey: "ps2.browserColor") }
    }

    /// The player's own colour: red, green and blue, 0...255.
    static var customColor: [Double] {
        get {
            let kept = defaults.array(forKey: "ps2.browserColor.rgb") as? [Double] ?? []
            return kept.count == 3 ? kept.map { min(max($0, 0), 255) } : [74, 120, 230]
        }
        set { defaults.set(newValue, forKey: "ps2.browserColor.rgb") }
    }

    /// The menu over a game with nothing behind its words, the paused game showing through.
    static var isTransparentInGame: Bool {
        get { defaults.bool(forKey: "ps2.ingame.transparent") }
        set { defaults.set(newValue, forKey: "ps2.ingame.transparent") }
    }

    static var showsIconInGame: Bool {
        get { defaults.object(forKey: "ps2.ingame.icon") as? Bool ?? true }
        set { defaults.set(newValue, forKey: "ps2.ingame.icon") }
    }
}

/// One of the app's own screens, given the controller's input and how it closes.
typealias PS2Screen = @MainActor (MenuControllerInputRouter, @escaping () -> Void) -> AnyView

@MainActor
final class PS2Menus {
    private let controller: PS2Controller
    private let art: PS2Covers
    private unowned let ui: PS2Ui
    /// Puts one of the app's own screens over PS2 Mode.
    var present: (@escaping PS2Screen) -> Void = { _ in }
    /// Shows the system's file picker.
    var askForFile: (PS2FileRequest) -> Void = { _ in }
    var onMusic: () -> Void = {}
    private lazy var files = PS2Files(controller) { [weak self] in self?.askForFile($0) }
    private(set) lazy var cd = PS2Cd(controller) { [weak self] in self?.files.ask($0) }
    private(set) lazy var dvd = PS2Dvd(controller, device: ui.gl.device, queue: ui.gl.queue) { [weak self] in self?.files.ask($0) }
    private lazy var cardManager = PS2CardManager(controller, art) { [weak self] in self?.files.ask($0) }
    private lazy var savedStates = PS2SavedStates(controller, askForFile: { [weak self] in self?.files.ask($0) }) { [weak self] in
        self?.play($0, from: $1)
    }
    private lazy var bios = PS2BiosManager(controller) { [weak self] in self?.files.ask($0) }
    private(set) lazy var patches = PS2Patches(controller) { [weak self] in self?.files.ask($0) }
    private(set) lazy var textures = PS2Textures(controller) { [weak self] in self?.files.ask($0) }
    private(set) lazy var shaders = PS2Shaders(controller) { [weak self] in self?.files.ask($0) }
    private(set) lazy var skins = PS2Skins(controller) { [weak self] in self?.files.ask($0) }
    private(set) lazy var achievements = PS2Achievements(controller) { [weak self] in self?.files.ask($0) }
    private lazy var museum = PS2IconMuseum(controller)
    private lazy var onlineIcons = PS2OnlineIconsPage(controller)
#if !ARMSX2_APP_STORE
    private lazy var news = PS2News(controller)
#endif
    /// Where the cursor was on each of the Browser's pages.
    private var cursors: [Int: Int] = [:]

    init(_ controller: PS2Controller, _ art: PS2Covers, _ ui: PS2Ui) {
        (self.controller, self.art, self.ui) = (controller, art, ui)
        ui.tabs = [ps2Text("All Games"), ps2Text("Memory Card/Media"), ps2Text("Settings")]
        ui.onTab = { [weak self] in self?.turn(to: $0) }
        controller.asksBeforeLeaving = { PS2Choices.asksBeforeLeaving }
        art.cardsChanged(Self.cards().map(\.file))
        PS2SettingsHost.page = { [weak self] in $0 == .shaders ? self?.shaders.node() : self?.skins.node() }
    }

    private static func setting(_ key: String, _ title: String, _ editor: PS2Editor, details: String? = nil,
                                value: @escaping @MainActor () -> String) -> PS2Node {
        PS2Node(key: key, title: title, kind: .setting(editor), value: value, details: details)
    }

    private static func toggle(_ key: String, _ title: String, details: String? = nil,
                               _ get: @escaping @MainActor () -> Bool, _ set: @escaping @MainActor (Bool) -> Void) -> PS2Node {
        setting(key, title, .toggle(get: get, set: set), details: details) { ps2Text(get() ? "On" : "Off") }
    }

    private static func choice(_ key: String, _ title: String, _ labels: [String], details: String? = nil,
                               _ get: @escaping @MainActor () -> Int, _ set: @escaping @MainActor (Int) -> Void) -> PS2Node {
        setting(key, title, .choice(labels: labels, get: get, set: set), details: details) { labels[min(max(get(), 0), labels.count - 1)] }
    }

    private static func action(_ key: String, _ title: String, value: String? = nil, _ action: @escaping @MainActor () -> Void) -> PS2Node {
        PS2Node(key: key, title: title, kind: .action(action), value: { value })
    }

    // MARK: The Browser

    func browser() -> PS2Node {
        ui.tab = 0
        let folder = PS2Folder(.grid) { [weak self] in
            guard let self else { return [] }
            return switch ui.tab {
            case 1: Self.cards().map(card) + [cd.node(), dvd.node()]
            case 2: browserSettings()
            default: games()
            }
        }
        return PS2Node(key: PS2Controller.browser, title: ps2Text("Browser"), kind: .folder(folder))
    }

    func turn(to tab: Int) {
        guard controller.levels.count == 1, controller.levels[0].node.key == PS2Controller.browser, !controller.isBusy,
              controller.cardFlight?.opening != true, ui.tabs.indices.contains(tab), tab != ui.tab else { return }
        // Only the cards' own page ends a card's way back.
        controller.finishCardFlight()
        cursors[ui.tab] = controller.levels[0].focus
        ui.tab = tab
        ui.showsDetails = false
        controller.levels[0].scroll = 0
        controller.levels[0].focus = 0
        controller.onSound(.sideways)
        controller.reload()
        let items = controller.levels[0].children, last = cursors[tab] ?? 0
        controller.levels[0].focus = items.indices.contains(last) && !items[last].isLine ? last : items.firstIndex { !$0.isLine } ?? 0
    }

    private func games() -> [PS2Node] {
        let library = GameLibraryModel.shared
        guard library.hasLoaded || !library.games.isEmpty else { return [.line("games.loading", ps2Text("Loading…"), .dim)] }
        guard !library.games.isEmpty else { return [.line("games.none", ps2Text("No games in the library yet."))] }
        let games = PS2Choices.sortsByRecent ? recentFirst(library.games)
            : library.games.sorted { $0.displayName.localizedStandardCompare($1.displayName) == .orderedAscending }
        return games.map { game in
            PS2Node(key: game.id, title: game.displayName,
                    kind: .game(game, launch: { [weak self] in self?.play(game) }, options: { [weak self] in self?.options(game) }),
                    value: { game.metadata[.serial] }, art: .game(game))
        }
    }

    private func recentFirst(_ games: [ISOEntry]) -> [ISOEntry] {
        let rank = Dictionary(PS2History.recentSerials().enumerated().map { ($1, $0) }, uniquingKeysWith: min)
        func place(_ game: ISOEntry) -> Int {
            game.metadata[.serial].flatMap { rank[$0.uppercased().filter { $0.isLetter || $0.isNumber }] } ?? .max
        }
        return games.enumerated().sorted { (place($0.element), $0.offset) < (place($1.element), $1.offset) }.map(\.element)
    }

    private func play(_ game: ISOEntry) {
        let session = GameSession.shared
        if GameLibraryModel.shared.isRunning(game) { return session.returnToGame() }
        guard ARMSX2Bridge.canResolveISO(game.bootName) else {
            controller.tell(ps2Text("This game file is no longer available. Refresh the library or import it again."))
            return GameLibraryModel.shared.loadGames()
        }
        session.prepareGameplayPadSelection(forSerial: game.metadata[.serial], crc: game.metadata[.crc])
        session.bootGame(isoName: game.bootName)
    }

    /// Starts a game that is not in the library.
    private func launchNode() -> PS2Node {
        Self.action("launchgame", ps2Text("Launch Game")) { [weak self] in
            self?.files.ask(.game { [weak self] url in
                // Kept open: the game reads its disc for as long as it runs.
                _ = url.startAccessingSecurityScopedResource()
                let session = GameSession.shared
                guard session.runningGameName != nil else {
                    session.bootGame(isoName: url.path)
                    return
                }
                self?.controller.ask(session.replaceRunningQuestion(startsWith: url.lastPathComponent)) {
                    session.shutdownAndBoot(isoName: url.path)
                }
            })
        }
    }

    /// Starts `game` from a state; one of the running game's own is loaded in place.
    private func play(_ game: ISOEntry, from state: PS2SavedStates.State) {
        let session = GameSession.shared
        guard !ARMSX2Bridge.isRetroAchievementsHardcoreActive() else {
            return controller.tell(ps2Text("Hardcore mode blocks loading save states."))
        }
        guard ARMSX2Bridge.canResolveISO(game.bootName) else {
            return controller.tell(ps2Text("This game file is no longer available. Refresh the library or import it again."))
        }
        guard session.runningGameName != nil else {
            session.prepareGameplayPadSelection(forSerial: game.metadata[.serial], crc: game.metadata[.crc])
            session.bootGame(isoName: game.bootName, saveState: state.url.path)
            return
        }
        let row = state.row
        if GameLibraryModel.shared.isRunning(game), !state.isBackup {
            // By its date too, as another version of the game has slots of its own.
            ARMSX2Bridge.loadState(fromSlot: row.slot, expectedModified: row.modifiedDate, keepingUndo: true) { [controller] loaded, undo, problem in
                Task { @MainActor in
                    guard loaded else { return controller.tell(ps2Text("Could not load %@.", row.title(.shared)) + (problem.map { " " + ps2Text($0) } ?? "")) }
                    SaveStateAutoSave.shared.restart()
                    if let undo { PS2States.offerUndo(.load(path: undo), ps2Text("Loaded"), row, "Undo load of %@") }
                    session.returnToGame()
                }
            }
            return
        }
        controller.ask(session.replaceRunningQuestion(startsWith: game.name)) {
            session.prepareGameplayPadSelection(forSerial: game.metadata[.serial], crc: game.metadata[.crc])
            session.shutdownAndBoot(isoName: game.bootName, saveState: state.url.path)
        }
    }

    private func options(_ game: ISOEntry) {
        let settings = PS2GameSettings(of: game, controller, self) { [weak self] done in
            self?.present { input, close in
                AnyView(LibraryPerGameSettingsOverlay(
                    game: game, preloadedSettings: nil, initiallySelectsShaders: false, controllerInput: input,
                    onDone: {
                        done()
                        close()
                    }
                ))
            }
        }
        let folder = PS2Folder(.detail) { [weak self] in
            guard let self else { return [] }
            return [Self.action("play", ps2Text("Play")) { [weak self] in self?.play(game) }] + [savedStates.list(of: game)].compactMap(\.self) + [
                settings.node("settings", ps2Text("Per-Game Settings")),
                patches.node(iso: game.bootName), bios.node(for: game), cardManager.node(for: game),
                Self.action("favorite", ps2Text(isFavorite(game) ? "Remove from Favourites" : "Add to Favourites")) {
                    _ = GameLibraryModel.shared.toggleFavorite(game)
                },
                Self.action("rename", ps2Text("Rename")) { [weak self] in
                    self?.controller.type(ps2Text("Rename"), GameDisplayNameStore.shared.givenName(for: game.bootName) ?? game.displayName) { [weak self] name in
                        GameLibraryModel.shared.renameGame(game, to: name)
                        self?.controller.close(to: 1)
                    }
                },
                Self.action("cover", ps2Text(game.coverURL == nil ? "Download Cover" : "Replace Cover")) { GameLibraryModel.shared.downloadCover(for: game) },
            ] + (game.isELF ? [linkedDisc(of: game)] : []) + [report()].compactMap(\.self)
        }
        controller.push(PS2Node(key: "game:\(game.id)", title: game.displayName, kind: .folder(folder),
                                value: { game.metadata[.serial] }, art: .game(game)), sound: nil)
    }

    /// The disc an ELF is started with.
    private func linkedDisc(of game: ISOEntry) -> PS2Node {
        func name(_ path: String) -> String { URL(fileURLWithPath: path).lastPathComponent }
        func link(_ key: String, _ title: String, _ disc: ISOEntry?, isActive: Bool = false) -> PS2Node {
            var node = Self.action("disc.\(key)", title) { [controller] in
                GameLibraryModel.shared.setLinkedDisc(disc, for: game)
                controller.close(to: controller.levels.count - 1)
            }
            node.value = { isActive ? ps2Text("Active") : nil }
            return node
        }
        let folder = PS2Folder(.rows) {
            let linked = ARMSX2Bridge.linkedDiscPath(forELF: game.bootName).flatMap { $0.isEmpty ? nil : name($0) }
            let discs = GameLibraryModel.shared.games.filter { !$0.isELF }
                .map { link($0.id, $0.displayName, $0, isActive: name($0.fileURL?.path ?? $0.bootName) == linked) }
            return (discs.isEmpty ? [.line("disc.empty", ps2Text("No disc images found. Import an ISO first, then link it here."))] : discs)
                + (linked == nil ? [] : [link("none", ps2Text("Remove Disc Link"), nil)])
        }
        return PS2Node(key: "disc", title: ps2Text("Disc Path"), kind: .folder(folder))
    }

    /// The app's report sheet, for the last session there was.
    private func report() -> PS2Node? {
        SessionStore.currentID.map { id in
            Self.action("report", ps2Text("Report a Problem")) { [weak self] in
                self?.present { _, close in AnyView(ReportSheet(request: ReportSheetRequest(sessionID: id), onClose: close)) }
            }
        }
    }

    private func isFavorite(_ game: ISOEntry) -> Bool {
        GameLibraryModel.shared.games.first { $0.id == game.id }?.isFavorite ?? game.isFavorite
    }

    /// The Browser's colour and, for Custom, its red, green and blue.
    private func colors() -> [PS2Node] {
        let choice = Self.choice("browser.color", ps2Text("Browser Colour"),
                                 [ps2Text("Default"), ps2Text("Dynamic"), ps2Text("Colour Cycle"), ps2Text("Custom")],
                                 { PS2Choices.browserColor.rawValue }) { PS2Choices.browserColor = .init(rawValue: $0) ?? .standard }
        guard PS2Choices.browserColor == .custom else { return [choice] }
        return [choice] + [ps2Text("Red"), ps2Text("Green"), ps2Text("Blue")].enumerated().map { index, name in
            Self.setting("browser.color.\(index)", name, .range(
                0...255, step: 5, get: { PS2Choices.customColor[index] }, set: { PS2Choices.customColor[index] = $0 }, format: { "\(Int($0.rounded()))" }
            )) { "\(Int(PS2Choices.customColor[index]))" }
        }
    }

    /// The shape of PS2 Mode's screens, in the Browser's settings and in System Configuration.
    private static func shape(_ key: String) -> PS2Node {
        choice(key, ps2Text("Aspect Ratio"), [ps2Text("Full Screen"), ps2Text("Widescreen"), "4:3"],
               details: ps2Text("Full Screen fills the whole screen, with no black bars. Widescreen widens PS2 Mode to the sides and keeps the console's bars above and below. 4:3 keeps the console's own shape, with bars at the sides."),
               { PS2Choices.shape.rawValue }) { PS2Choices.shape = .init(rawValue: $0) ?? .full }
    }

    private func coverSource() -> PS2Node {
        let store = CoverStore.shared, standard = ps2Text("Default (xlenore)")
        var node = Self.setting("browser.coverSource", ps2Text("Cover Source"), .text(
            get: { store.coverURLTemplate == CoverStore.defaultCoverURLTemplate ? "" : store.coverURLTemplate },
            set: { [weak self] typed in
                guard let template = PS2Covers.template(typed) else {
                    self?.controller.tell(ps2Text("Give a GitHub repository as owner/repo, or an http(s) address with {serial} in it."), isError: true)
                    return
                }
                store.coverURLTemplate = template
            }
        ), details: ps2Text("Where covers are downloaded from: a GitHub repository laid out like xlenore's ps2-covers, given as owner/repo, or an address with {serial} in it. Covers in the covers folder named by serial or title come first; end a name with _3d for the 3D style.")) {
            store.coverURLTemplate == CoverStore.defaultCoverURLTemplate ? standard : store.coverURLTemplate
        }
        node.options = [PS2Option(title: standard) { store.coverURLTemplate = CoverStore.defaultCoverURLTemplate }]
        return node
    }

    private func browserSettings() -> [PS2Node] {
        [
            .line("browser.note", ps2Text("The rest of ARMSX2's settings are in System Configuration."), .dim),
            Self.shape("browser.aspect"),
            Self.toggle("browser.askLeave", ps2Text("Ask Before Leaving"), details: ps2Text("Asks before you leave the Browser for the main menu."), { PS2Choices.asksBeforeLeaving }) { PS2Choices.asksBeforeLeaving = $0 },
            Self.choice("browser.art", ps2Text("Browser shows"), [ps2Text("Memory card icons"), ps2Text("Covers (2D)"), ps2Text("Covers (3D)")],
                        { PS2Choices.browserArt.rawValue }) { PS2Choices.browserArt = .init(rawValue: $0) ?? .icons },
        ] + colors() + [
            coverSource(),
            Self.action("browser.covers", ps2Text("Download Missing Covers")) { [weak self] in
                GameLibraryModel.shared.downloadMissingCovers()
                self?.ui.notify(ps2Text("Downloading…"))
            },
            Self.choice("browser.spin", ps2Text("Icon motion"), [ps2Text("Spin"), ps2Text("No spin")],
                        { PS2Choices.iconsSpin ? 0 : 1 }) { PS2Choices.iconsSpin = $0 == 0 },
            Self.choice("browser.sort", ps2Text("Sort by"), [ps2Text("Title"), ps2Text("Recently Played")],
                        { PS2Choices.sortsByRecent ? 1 : 0 }) { PS2Choices.sortsByRecent = $0 == 1 },
            Self.toggle("browser.names", ps2Text("Custom names"), { GameDisplayNameStore.showsCustomNames }) {
                GameDisplayNameStore.showsCustomNames = $0
                GameLibraryModel.shared.loadGames()
            },
            Self.toggle("browser.music", ps2Text("Music"), { PS2Choices.playsMusic }) { [weak self] in
                PS2Choices.playsMusic = $0
                self?.onMusic()
            },
            Self.setting("browser.musicVolume", ps2Text("Music volume"), .range(
                0...100, step: 5, get: { PS2Choices.musicVolume },
                set: { [weak self] in
                    PS2Choices.musicVolume = $0
                    self?.onMusic()
                },
                format: { "\(Int($0.rounded()))%" }
            )) { "\(Int(PS2Choices.musicVolume))%" },
            Self.action("browser.rescan", ps2Text("Refresh Library")) { [weak self] in
                GameLibraryModel.shared.loadGames()
                self?.ui.notify(ps2Text("Refreshing the library"))
            },
            cardManager.node(), savedStates.node(), onlineIcons.node(), museum.node(), textures.node(), PS2IconMuseum.about(),
        ]
    }

    // MARK: Memory cards

    static func cards() -> [(slot: Int, file: URL)] {
        (1...2).compactMap { slot in
            guard let name = ARMSX2Bridge.memoryCardName(forSlot: slot), !name.isEmpty else { return nil }
            let file = URL(fileURLWithPath: ARMSX2Bridge.memoryCardDirectory()).appendingPathComponent(name)
            return FileManager.default.fileExists(atPath: file.path) ? (slot, file) : nil
        }
    }

    static func cardName(_ slot: Int) -> String { "\(ps2Text("Memory Card")) (PS2)/\(slot)" }

    private func card(_ slot: Int, _ file: URL) -> PS2Node {
        PS2Node(key: "card\(slot)", title: Self.cardName(slot), kind: .folder(PS2CardPages.folder(slot, file, controller, art)),
                value: { ps2Text("Slot %d", slot) }, art: .card(slot: slot, file: file))
    }

    // MARK: System Configuration

    func systemConfiguration() -> PS2Node {
        let folder = PS2Folder { [weak self] in
            guard let self else { return [] }
            // PS2 Mode's own pages stand in for the app's panes.
            let own: [SettingsPane: PS2Node] = [
                .memoryCards: cardManager.node(), .texturePacks: textures.node(),
                .retroAchievements: achievements.node(), .discord: PS2Friends.node(controller),
            ]
            let panes = PS2SettingsHost.folders(controller).map { pane in
                own.first { pane.key == "settings.root.\($0.key.rawValue)" }?.value ?? pane
            }
            var last = [launchNode(), PS2About.node(controller), report()].compactMap(\.self)
#if !ARMSX2_APP_STORE
            last.insert(news.node(), at: 1)
#endif
            return ownSettings() + [bios.node(), patches.node()] + panes + last
        }
        return PS2Node(key: PS2Controller.systemConfiguration, title: ps2Text("System Configuration"), kind: .folder(folder))
    }

    private func ownSettings() -> [PS2Node] {
        [
            Self.choice("sysconf.menuStyle", ps2Text("Menu Style"), [ps2Text("List"), ps2Text("Original")],
                        details: ps2Text("List shows several settings at once. Original shows one at a time, as the PS2 does."),
                        { PS2Choices.showsList ? 0 : 1 }) { PS2Choices.showsList = $0 == 0 },
            Self.setting("sysconf.clock", ps2Text("Clock Adjustment"), .clock(
                start: { Date(timeIntervalSince1970: (PS2Clock.now.timeIntervalSince1970 / 60).rounded(.down) * 60) },
                set: { PS2Clock.set($0) }
            ), details: ps2Text("Sets PS2 Mode's own clock. Your device's clock stays as it is.")) {
                let now = PS2Clock.now
                return "\(PS2Clock.date(now))  \(PS2Clock.time(now))"
            },
            Self.toggle("sysconf.deviceTime", ps2Text("Use Device Time"), details: ps2Text("On: PS2 Mode shows the device's own date and time. Off: it runs on the clock set in Clock Adjustment. Setting the clock turns this off."),
                        { PS2Clock.usesDeviceTime }) { PS2Clock.usesDeviceTime = $0 },
            Self.choice("sysconf.timeNotation", ps2Text("Time Notation"), [ps2Text("12 Hour Clock"), ps2Text("24 Hour Clock")],
                        { PS2Clock.is24Hour ? 1 : 0 }) { PS2Clock.is24Hour = $0 == 1 },
            Self.choice("sysconf.dateNotation", ps2Text("Date Notation"), ["YYYY/MM/DD", "MM/DD/YYYY", "DD/MM/YYYY"],
                        { PS2Clock.order.rawValue }) { PS2Clock.order = .init(rawValue: $0) ?? .yearFirst },
            Self.shape("sysconf.aspect"),
        ]
    }

    // MARK: Version Information

    func version() -> PS2Node {
        let folder = PS2Folder(.version) { [controller] in
            [
                Self.action("version.app", ps2Text("Console"), value: ARMSX2Bridge.buildVersion()) {},
                Self.action("version.bios", ps2Text("BIOS"), value: ARMSX2Bridge.defaultBIOSName()) {},
                PS2About.node(controller),
            ]
        }
        return PS2Node(key: "version", title: ps2Text("Version Information"), kind: .folder(folder))
    }
}

extension PS2History {
    /// The app's play history. The first time it is the one on the card in slot 1, else in slot 2, as the
    /// console reads it; with none there, the games already played.
    @MainActor static func saved() -> PS2History {
        if let data = UserDefaults.standard.data(forKey: key) { return PS2History(data: data) }
        let times = URL.documentsDirectory.appendingPathComponent("inis/playtime.dat")
        let first = PS2Menus.cards().lazy.compactMap { PS2History(card: PS2MemoryCard.histories($0.file)) }.first
            ?? PS2History(playTimes: (try? String(contentsOf: times, encoding: .utf8)) ?? "")
        UserDefaults.standard.set(Data(first.data), forKey: key)
        return first
    }
}
#endif
