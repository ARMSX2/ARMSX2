// PS2InGame.swift — PS2 Mode's menu over a paused game, with its save states
// SPDX-License-Identifier: GPL-3.0+

#if ARMSX2_PS2_MODE
import SwiftUI
import UIKit

/// The pause menu as PS2 Mode shows it: the game's icon large at the left, as the Browser shows a
/// game's page, and what can be done at the right. It does what the app's own pause card does, by the
/// same actions.
@MainActor
struct PS2InGame {
    static let key = "ingame"

    let title: String?
    let resume: @MainActor () -> Void
    let open: @MainActor (QuickMenuDestination) -> Void
    let reset: @MainActor () -> Void
    let returnToMenu: @MainActor () -> Void
    let close: @MainActor () -> Void
    let overlay: GameplayOverlayModel
    let capture: @MainActor (PauseCaptureAction) -> Void

    func menu(_ controller: PS2Controller, _ menus: PS2Menus) -> PS2Node {
        let game = GameLibraryModel.shared.games.first { GameLibraryModel.shared.isRunning($0) }
        let name = game?.displayName ?? title ?? ps2Text("Paused")
        let states = PS2States(controller, resume: resume), app = SettingsStore.shared
        let settings = PS2GameSettings.running(title, controller, menus) { _ in open(.perGame) }
        let folder = PS2Folder(.detail) {
            @MainActor func item(_ key: String, _ title: String, _ action: @escaping @MainActor () -> Void) -> PS2Node {
                PS2Node(key: "ingame.\(key)", title: ps2Text(title), kind: .action(action))
            }
            @MainActor func toggle(_ key: String, _ title: String, _ isOn: Bool, _ set: @escaping @MainActor (Bool) -> Void) -> PS2Node {
                PS2Node(key: "ingame.\(key)", title: title, kind: .action {
                    set(!isOn)
                    controller.reload()
                }, value: { ps2Text(isOn ? "On" : "Off") })
            }
            var speed = toggle("speed", ps2Text("Fast Forward"), ARMSX2Bridge.limiterMode() == 1) {
                app.setRuntimeFastForwardEnabled($0)
                resume()
            }
            speed.options = [PS2Option(title: ps2Text("Speed / Fast Forward")) { open(.speed) }]
            return [
                item("resume", "Resume", resume), speed,
                item("reset", "Restart") {
                    controller.ask("\(ps2Text("Restart Game?"))\n\(ps2Text("Restart the current game? Unsaved progress will be lost."))", onYes: reset)
                },
                toggle("transparent", ps2Text("Transparent"), PS2Choices.isTransparentInGame) { PS2Choices.isTransparentInGame = $0 },
                toggle("icon", ps2Text("Icon"), PS2Choices.showsIconInGame) { PS2Choices.showsIconInGame = $0 },
                disc(controller, menus),
                item("capture", "Graphics Capture") { captureGraphics(controller) },
                item("report", "Report a Problem") { open(.reportProblem) },
                item("menu", "Back to Menu", returnToMenu),
                item("close", "Stop Game") { controller.ask(ps2Text("Are you sure?"), onYes: close) },
            ] + (ARMSX2Bridge.hasValidSaveStateGame() ? [states.list(saves: true, game), states.list(saves: false, game)] : []) + [
                PS2Node(key: "ingame.overlay", title: ps2Text("Overlay (OSD)"), kind: PS2SettingsHost.kind(.overlay, controller)),
            ] + [.graphics, .fixes, .cpu, .framePacing, .gameController, .pad].map(settings.page) + [
                menus.achievements.node(),
            ] + (DiscordPresence.shared.link == .unavailable ? [] : [PS2Friends.node(controller)]) + [
                menus.patches.node(iso: ARMSX2Bridge.currentGameISOName() ?? "", .inGame), menus.textures.node(),
                configuration(settings, menus, game?.metadata[.serial], name),
            ]
        }
        return PS2Node(key: Self.key, title: name, kind: .folder(folder), value: { game?.metadata[.serial] }, art: game.map { .game($0) })
    }

    /// The settings of this game and of all games.
    private func configuration(_ settings: PS2GameSettings, _ menus: PS2Menus, _ serial: String?, _ name: String) -> PS2Node {
        let folder = PS2Folder {
            var all = menus.systemConfiguration()
            all = PS2Node(key: "ingame.sysconf.all", title: ps2Text("All Games"), kind: all.kind)
            return [settings.node("ingame.sysconf.game", ps2Text("This Game"), value: name), all]
        }
        return PS2Node(key: "ingame.sysconf", title: ps2Text("System Configuration"), kind: .folder(folder), value: { serial })
    }

    /// The discs there are, the one in the drive marked. Cross puts one in; a game that asks for no disc
    /// can be started again with it.
    private func disc(_ controller: PS2Controller, _ menus: PS2Menus) -> PS2Node {
        func insert(_ disc: String) {
            overlay.changeDisc(to: disc)
            controller.close(to: 1)
        }
        let folder = PS2Folder(.rows) {
            guard let discs = overlay.discSwapNames else { return [.line("disc.loading", ps2Text("Loading"), .dim)] }
            let inside = ARMSX2Bridge.discInDriveName()
            let list = discs.map { disc in
                let isInside = disc == inside
                return PS2Node(
                    key: "disc:\(disc)", title: GameDisplayNameStore.shared.displayName(for: disc),
                    kind: .action { isInside ? controller.onSound(.error) : insert(disc) },
                    value: { isInside ? ps2Text("In drive") : nil },
                    options: [PS2Option(title: ps2Text("Restart With Disc")) {
                        controller.ask(ps2Text("Are you sure?")) { overlay.restartWithDisc(disc) }
                    }]
                )
            }
            return (list.isEmpty ? [.line("disc.none", ps2Text("No disc images found"), .dim)] : list) + [
                PS2Node(key: "disc.browse", title: ps2Text("Choose from Files"), kind: .action {
                    menus.askForFile(.game { url in
                        // Kept open: the game reads its disc for as long as it runs.
                        _ = url.startAccessingSecurityScopedResource()
                        insert(url.path)
                    })
                }),
                PS2Node(key: "disc.eject", title: ps2Text("Eject Disc"), kind: .action {
                    overlay.ejectDisc()
                    controller.close(to: 1)
                }),
            ]
        }
        folder.onOpen = {
            Task {
                await overlay.readDiscSwapNames()
                controller.reload()
            }
        }
        return PS2Node(key: "ingame.disc", title: ps2Text("Change Disc"), kind: .folder(folder))
    }

    /// Captures a moment of the game, then asks what to do with it.
    private func captureGraphics(_ controller: PS2Controller) {
        switch overlay.pauseCapture {
        case .ready:
            controller.choose(ps2Text("Graphics capture ready."), [
                PS2Option(title: ps2Text("Report It")) { capture(.report) },
                PS2Option(title: ps2Text("Keep Only")) {
                    capture(.keep)
                    captureGraphics(controller)
                },
            ])
        case .kept:
            controller.choose(ps2Text("Saved in Files > ARMSX2 > Graphics Captures."), [
                PS2Option(title: ps2Text("Share")) { capture(.share) }, PS2Option(title: ps2Text("OK")) { overlay.discardPauseCapture() },
            ], focus: 1)
        case .failed(let failure):
            overlay.discardPauseCapture()
            controller.tell(ps2Text(failure.message))
        case .running, nil:
            capture(.capture)
            guard overlay.pauseCapture == .running else { return controller.onSound(.error) }
            let bar = controller.startProgress(ps2Text("Capturing…")) { overlay.discardPauseCapture() }
            Task {
                while overlay.pauseCapture == .running { try? await Task.sleep(for: .milliseconds(100)) }
                controller.finish(bar)
                if overlay.pauseCapture != nil { captureGraphics(controller) }
            }
        }
    }
}

/// The running game's save states, each with its picture.
@MainActor
final class PS2States {
    private let controller: PS2Controller
    private let resume: @MainActor () -> Void
    private var files: [SaveStateFile] = []
    private var isBusy = false
    private var settings: SettingsStore { .shared }

    init(_ controller: PS2Controller, resume: @escaping @MainActor () -> Void) {
        (self.controller, self.resume) = (controller, resume)
        Task { await read() }
    }

    private func read() async {
        files = await SaveStateFile.current()
        controller.reload()
    }

    func list(saves: Bool, _ game: ISOEntry?) -> PS2Node {
        let folder = PS2Folder(.detail) { [self] in
            let rows = SaveStateSlot.rows(from: files) { SaveStateMetadataStore.shared.metadata(for: $0) }
                .filter { saves ? $0.hasSave : true }
            return rows.isEmpty ? [.line("state.none", ps2Text("Nothing here."))] : rows.map { node($0, saves: saves) }
        }
        return PS2Node(key: saves ? "ingame.save" : "ingame.load", title: ps2Text(saves ? "Save State" : "Load State"),
                       kind: .folder(folder), art: game.map { .game($0) })
    }

    private func node(_ row: SaveStateSlot, saves: Bool) -> PS2Node {
        let title = row.title(settings), preview = row.file.preview
        let delete = PS2Option(title: ps2Text("Delete")) { [self] in
            controller.ask("\(ps2Text("Delete"))\n\(title)") { [self] in delete(row) }
        }
        return PS2Node(
            key: "state.\(row.slot)", title: title,
            kind: .action { [self] in
                if !saves {
                    row.occupied ? load(row) : controller.onSound(.error)
                } else if row.isLocked {
                    controller.tell(ps2Text("This state is locked."))
                } else if row.occupied {
                    controller.ask("\(ps2Text("Do you wish to overwrite previous data?"))\n\(title)") { [self] in save(row) }
                } else {
                    save(row)
                }
            },
            value: { [settings] in row.modifiedDate.map { SaveStateFormat.savedAt($0, settings: settings) } ?? ps2Text("Empty") },
            options: row.occupied && !row.isLocked ? [delete] : [],
            art: preview.map { data in .picture(key: "state:\(row.file.fileName):\(row.modifiedDate?.timeIntervalSince1970 ?? 0)") { UIImage(data: data) } }
        )
    }

    private func save(_ row: SaveStateSlot) {
        guard !isBusy else { return }
        isBusy = true
        SaveStateUndoModel.shared.finishIfTouching(slot: row.slot)
        ARMSX2Bridge.saveState(toSlot: row.slot) { [self] saved, backup, problem in
            Task { @MainActor in
                let played = ARMSX2Bridge.currentGamePlayedSeconds()
                await read()
                isBusy = false
                guard saved, let file = files.first(where: { $0.slot == row.slot }) else {
                    return controller.tell("\(ps2Text("Could not save to %@.", row.title(settings))) \(ps2Text(problem ?? "Try again after gameplay has fully loaded."))")
                }
                SaveStateMetadataStore.shared.recordSave(of: file, playedSeconds: played, fresh: backup == nil)
                SaveStateAutoSave.shared.didWrite()
                if let backup {
                    Self.offerUndo(.overwrite(slot: row.slot, backupToken: backup, fileName: row.file.fileName, previous: row.metadata),
                              ps2Text("Replaced"), row, "Undo save over %@")
                }
                resume()
            }
        }
    }

    private func load(_ row: SaveStateSlot) {
        guard !isBusy else { return }
        guard !ARMSX2Bridge.isRetroAchievementsHardcoreActive() else {
            return controller.tell(ps2Text("Hardcore mode blocks loading save states."))
        }
        isBusy = true
        ARMSX2Bridge.loadState(fromSlot: row.slot, expectedModified: row.modifiedDate, keepingUndo: true) { [self] loaded, undo, problem in
            Task { @MainActor in
                isBusy = false
                guard loaded else {
                    await read()
                    return controller.tell("\(ps2Text("Could not load %@.", row.title(settings))) \(ps2Text(problem ?? "Make sure it has a saved state first."))")
                }
                SaveStateAutoSave.shared.restart()
                if let undo { Self.offerUndo(.load(path: undo), ps2Text("Loaded"), row, "Undo load of %@") }
                resume()
            }
        }
    }

    private func delete(_ row: SaveStateSlot) {
        SaveStateUndoModel.shared.finishIfTouching(slot: row.slot)
        ARMSX2Bridge.deleteSaveState(inSlot: row.slot) { [self] deleted in
            Task { @MainActor in
                if deleted {
                    Self.offerUndo(.delete(slot: row.slot, fileName: row.file.fileName), ps2Text("Deleted"), row, "Undo delete of %@")
                } else {
                    controller.tell(ps2Text("Could not delete this save."))
                }
                await read()
            }
        }
    }

    /// The app's own undo, which waits over the game.
    static func offerUndo(_ action: SaveStateUndoModel.Action, _ verb: String, _ row: SaveStateSlot, _ label: String) {
        let name = row.title(.shared)
        SaveStateUndoModel.shared.show(
            .init(action: action, caption: verb, name: name, preview: row.file.preview, undoLabel: ps2Text(label, name)),
            announcement: ps2Text("%1$@ %2$@. Undo is available.", verb, name)
        )
    }
}

/// The menu on the screen, in place of the pause card while PS2 Mode is on.
struct PS2InGameView: View {
    let session: PS2Session
    let menu: PS2InGame
    let controllerInput: MenuControllerInputRouter

    var body: some View {
        PS2ModeView(session: session, controllerInput: controllerInput, onExit: {})
            .onAppear {
                session.enterGame(menu)
                PS2Mode.shared.isOverGame = true
            }
            .onDisappear {
                session.leaveGame()
                PS2Mode.shared.isOverGame = false
            }
    }
}
#endif
