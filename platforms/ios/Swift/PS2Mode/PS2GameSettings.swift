// PS2GameSettings.swift — one game's own settings as PS2 Mode's lists
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import Observation
import SwiftUI

/// The pages of the app's per-game settings, each a list of its rows. A change is written as it is
/// made, as on Android: there is no Save.
@MainActor
@Observable
final class PS2GameSettings {
    /// Opens the app's own page of these settings.
    @ObservationIgnored private let openInApp: @MainActor (_ done: @escaping @MainActor () -> Void) -> Void
    @ObservationIgnored private let make: @MainActor () -> PerGameSettingsDraft?
    @ObservationIgnored private unowned let controller: PS2Controller
    @ObservationIgnored private unowned let menus: PS2Menus
    fileprivate private(set) var draft: PerGameSettingsDraft?

    private init(_ controller: PS2Controller, _ menus: PS2Menus, openInApp: @escaping @MainActor (_ done: @escaping @MainActor () -> Void) -> Void,
                 make: @escaping @MainActor () -> PerGameSettingsDraft?) {
        (self.controller, self.menus, self.openInApp, self.make) = (controller, menus, openInApp, make)
    }

    convenience init(of game: ISOEntry, _ controller: PS2Controller, _ menus: PS2Menus, openInApp: @escaping @MainActor (_ done: @escaping @MainActor () -> Void) -> Void) {
        self.init(controller, menus, openInApp: openInApp) { PerGameSettingsDraft(game: game, preloadedSettings: nil, savesToRunningGame: false) }
    }

    /// The running game's, read from the core: its disc is in use.
    static func running(_ name: String?, _ controller: PS2Controller, _ menus: PS2Menus, openInApp: @escaping @MainActor (_ done: @escaping @MainActor () -> Void) -> Void) -> PS2GameSettings {
        PS2GameSettings(controller, menus, openInApp: openInApp) {
            guard let name, let info = ARMSX2Bridge.gameSettingsForCurrentGame() else { return nil }
            let serial = (info[.serial] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
            let game = ISOEntry(name: name, fileURL: nil, bootPath: nil, coverURL: nil, coverSignature: nil,
                                metadata: [.serial: serial, .crc: (info[.crc] as? String) ?? ""].filter { !$0.value.isEmpty },
                                size: 0, isFavorite: false, displayName: name)
            return PerGameSettingsDraft(game: game, preloadedSettings: info, savesToRunningGame: true)
        }
    }

    /// Reads the game's settings again, as when the app's own page has changed them.
    func read() {
        draft = make()
        draft?.writesAtOnce = true
    }

    // MARK: The lists

    /// Every page of the game's settings.
    func node(_ key: String, _ title: String, value: String? = nil) -> PS2Node {
        let folder = PS2Folder { [self] in PerGameSettingsCategory.allCases.map { page($0) } }
        folder.onOpen = { [self] in read() }
        folder.tools = tools
        return PS2Node(key: key, title: title, kind: .folder(folder), value: { value })
    }

    private func tools() -> [PS2Option] {
        [PS2Option(title: ps2Text("Open in App Settings")) { [self] in openInApp { [weak self] in self?.read() } }]
    }

    func page(_ category: PerGameSettingsCategory) -> PS2Node {
        let key = "game.settings.\(category.rawValue)", title = ps2Text(category.titleKey)
        // A controller's buttons are the same for every game.
        if category == .gameController { return PS2Node(key: key, title: title, kind: PS2SettingsHost.kind(.gameController, controller)) }
        let folder = PS2SettingsHost.folder(controller) { [self] in
            draft == nil ? [.line("game.settings.none", ps2Text("Per-game settings need a running game."), .dim)] : rows(category, $0)
        } content: { [self] in
            PS2GamePage(settings: self, category: category)
        }
        let lay = folder.onOpen
        folder.onOpen = { [self] in
            // The disc may have been changed since.
            read()
            lay?()
        }
        // The page may be gone before it has told of the last change.
        let clear = folder.onClose
        folder.onClose = { [self] in
            write()
            clear?()
        }
        folder.tools = tools
        return PS2Node(key: key, title: title, kind: .folder(folder))
    }

    /// The rows that open a page of the app's have PS2 Mode's own list in their place.
    private func rows(_ category: PerGameSettingsCategory, _ rows: [PS2Node]) -> [PS2Node] {
        guard let draft, !rows.isEmpty else { return rows }
        func replacing(_ key: String, _ nodes: [PS2Node]) -> [PS2Node] { rows.flatMap { $0.key == key ? nodes : [$0] } }
        switch category {
        case .graphics:
            let target = PS2Shaders.Target(preset: { draft.perGameShaderPresetRef }) { [self] token in
                if !token.isEmpty { draft.perGameShaderChain = 1 }
                draft.perGameShaderPresetRef = token
                write()
                ARMSX2Bridge.retryShaderChain()
            }
            let own = (draft.perGameShaderChain == 1 ? menus.shaders.chosen(target) : []) + menus.shaders.more(target)
            return replacing("per-game.graphics.download-shaders", own)
                .filter { !["per-game.graphics.shader-preset", "per-game.graphics.clear-shader-preset"].contains($0.key) }
        case .textures:
            return rows + [menus.textures.node()]
        case .cheats:
            let game = draft.savesToRunningGame ? ARMSX2Bridge.currentGameISOName() ?? "" : draft.game.bootName
            return replacing("per-game.cheats.manager", [menus.patches.node(iso: game, draft.savesToRunningGame ? .inGame : .library)])
        case .pad:
            guard let identity = draft.padLayoutIdentity else { return rows }
            return replacing("per-game.pad.skin", [menus.skins.node(for: identity)])
        default:
            return rows
        }
    }

    // MARK: Writing

    fileprivate func write() {
        guard let draft, draft.hasGameSettingsIdentity, draft.hasPendingChanges else { return }
        guard draft.writeCurrentSettings(normalizesEditableValues: true) else { return controller.tell(ps2Text("Not saved")) }
        draft.savedFingerprint = draft.perGameFingerprint()
    }

    /// The pad's layout and skin live outside the game's file.
    fileprivate func askToResetAll() {
        controller.ask("\(ps2Text("Reset this game?"))\n\(ps2Text("This game goes back to your settings for all games. Its pad layout, skin and stick settings are reset too. Cheats stay as they are."))") { [self] in
            guard let draft, draft.resetAll() else { return controller.tell(ps2Text("Not saved")) }
            if let pad = draft.padLayoutIdentity { PadLayoutPresetStore.shared.clearVPadOverrides(for: pad) }
            draft.savedFingerprint = draft.perGameFingerprint()
        }
    }

    fileprivate func askToResetFramePacing() {
        controller.ask("\(ps2Text("Reset Frame Pacing?"))\n\(ps2Text("This game goes back to your Frame Pacing for all games."))") { [self] in
            draft?.selectFramePacingPreset(-1)
        }
    }
}

/// One page as the app lays it out, for `PS2SettingsHost` to read its rows.
private struct PS2GamePage: View {
    let settings: PS2GameSettings
    let category: PerGameSettingsCategory
    @State private var editsLayout = false

    var body: some View {
        if let draft = settings.draft {
            page(draft)
                .id(ObjectIdentifier(draft))
                .environment(\.usesPerGamePanelRows, true)
                .onChange(of: draft.perGameFingerprint()) { settings.write() }
                .fullScreenCover(isPresented: $editsLayout) {
                    let layouts = PadLayoutPresetStore.shared, identity = draft.padLayoutIdentity
                    PadEditorView(context: .forGame(
                        identity, store: layouts, skinDescriptor: layouts.effectiveSkinDescriptor(for: identity, using: .shared)
                    ), backdrop: .cover(draft.game.coverURL)) { editsLayout = false }
                        .appStatusBarHidden()
                }
        }
    }

    @ViewBuilder
    private func page(_ draft: PerGameSettingsDraft) -> some View {
        switch category {
        case .general: GeneralTab(draft: draft, showResetAllConfirmation: asking(settings.askToResetAll))
        case .graphics: GraphicsTab(draft: draft) {}
        case .textures: PerGameTab(page: .textures, draft: draft) { PerGameTextureReplacement(draft: draft) }
        case .framePacing: FramePacingTab(draft: draft, showResetConfirmation: asking(settings.askToResetFramePacing))
        case .audio: AudioTab(draft: draft)
        case .cpu: CPUTab(draft: draft)
        case .gameController: EmptyView()
        case .pad: PadTab(draft: draft, showPadLayoutEditor: $editsLayout)
        case .fixes: FixesTab(draft: draft)
        case .cheats: CheatsTab(draft: draft, showCheatsManager: .constant(false))
        case .retroAchievements: RetroAchievementsTab(draft: draft)
        }
    }

    /// PS2 Mode asks where the app shows its own prompt.
    private func asking(_ ask: @escaping @MainActor () -> Void) -> Binding<Bool> {
        Binding(get: { false }, set: { if $0 { ask() } })
    }
}
#endif
