// GameLibraryControllerCoordinator+Alerts.swift — the library's controller alerts
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

extension GameLibraryControllerCoordinator {
    func controllerAlertTitle(
        for kind: GameLibraryControllerAlertKind
    ) -> String {
        switch kind {
        case .restart:
            return settings.localized("Restart game?")
        case .stop:
            return settings.localized("Stop Emulation?")
        case .deleteGameData:
            return settings.localized("Delete Game Data?")
        case .deleteGame:
            return settings.localized("Delete Game?")
        case .gameAction:
            return settings.localized(gameActionTitle.isEmpty ? "Game Action" : gameActionTitle)
        case .coverResult:
            return settings.localized("Cover Result")
        case .replaceFiles:
            return settings.localized("Replace existing files?")
        case .backgroundError:
            return settings.localized("Background image could not be loaded.")
        }
    }

    func controllerAlertMessage(
        for kind: GameLibraryControllerAlertKind
    ) -> String {
        switch kind {
        case .restart:
            let target = pendingGameName.isEmpty
                ? settings.localized("Boot BIOS")
                : GameDisplayNameStore.shared.displayName(for: pendingGameName)
            return "\(settings.localized("VM is currently running."))\n\(settings.localized("Shut down and start")) \(target)?"
        case .stop:
            return settings.localized("This will shut down the running game. All unsaved progress will be lost.")
        case .deleteGameData:
            return settings.localized("This clears save states, PNACH files, per-game settings, compatibility overrides, and generated cache for this game. Memory card contents are not deleted.")
        case .deleteGame:
            let question = settings.localized("Delete the selected game file? You can also remove its generated game data at the same time.")
            // A playlist takes its discs with it.
            guard let discs = pendingDeleteGame?.discs, discs.count > 1 else { return question }
            return ([question, ""] + discs).joined(separator: "\n")
        case .gameAction:
            return gameActionMessage ?? ""
        case .coverResult:
            return coverStore.lastCoverMessage ?? ""
        case .replaceFiles:
            return FileImportHandler.replacementConfirmationMessage(
                for: existingGameImportFileNames
            )
        case .backgroundError:
            return ""
        }
    }

    func controllerAlertActions(
        for kind: GameLibraryControllerAlertKind
    ) -> [ControllerNavigationAlertAction] {
        switch kind {
        case .restart:
            return [
                .init(id: "cancel", title: settings.localized("Cancel")),
                .init(id: "restart", title: settings.localized("Restart"), isDestructive: true),
            ]
        case .stop:
            return [
                .init(id: "cancel", title: settings.localized("Cancel")),
                .init(id: "stop", title: settings.localized("Stop"), isDestructive: true),
            ]
        case .deleteGameData:
            return [
                .init(id: "cancel", title: settings.localized("Cancel")),
                .init(id: "deleteData", title: settings.localized("Delete Game Data"), isDestructive: true),
            ]
        case .deleteGame:
            return [
                .init(id: "cancel", title: settings.localized("Cancel")),
                .init(id: "deleteROM", title: settings.localized("Delete ROM"), isDestructive: true),
                .init(id: "deleteAll", title: settings.localized("Delete ROM + Game Data"), isDestructive: true),
            ]
        case .replaceFiles:
            return [
                .init(id: "cancel", title: settings.localized("Cancel")),
                .init(id: "replace", title: settings.localized("Replace"), isDestructive: true),
            ]
        case .gameAction, .coverResult, .backgroundError:
            return [.init(id: "ok", title: settings.localized("OK"))]
        }
    }

    func handleControllerAlertCommand(
        _ command: MenuControllerCommand,
        kind: GameLibraryControllerAlertKind
    ) {
        let actionCount = controllerAlertActions(for: kind).count
        switch command {
        case .up, .upLeft, .upRight, .left, .down, .downLeft, .downRight, .right:
            let step = [.up, .upLeft, .upRight, .left].contains(command) ? -1 : 1
            let next = min(max(0, controllerAlertSelectedIndex + step), actionCount - 1)
            guard next != controllerAlertSelectedIndex else {
                controllerInput?.playFeedback(.boundary)
                return
            }
            controllerAlertSelectedIndex = next
            controllerInput?.playFeedback(.move(command))
        case .activate:
            performControllerAlertAction(controllerAlertSelectedIndex, for: kind)
            controllerInput?.playFeedback(.activate)
        case .back:
            dismissControllerAlert(kind)
            controllerInput?.playFeedback(.back)
        case .toggleFavorite, .showContextMenu:
            controllerInput?.playFeedback(.boundary)
        case .previousTab, .nextTab:
            break
        }
    }

    func performControllerAlertAction(
        _ index: Int,
        for kind: GameLibraryControllerAlertKind
    ) {
        switch kind {
        case .restart:
            guard index == 1 else {
                dismissControllerAlert(kind)
                return
            }
            showRestartAlert = false
            if pendingGameName.isEmpty {
                pendingGameplayLaunchTransition = nil
                pendingGameplayPadSerial = nil
                pendingGameplayPadCRC = nil
                session.shutdownAndBootBIOS()
            } else {
                let transition = pendingGameplayLaunchTransition
                pendingGameplayLaunchTransition = nil
                session.prepareGameplayPadSelection(
                    forSerial: pendingGameplayPadSerial,
                    crc: pendingGameplayPadCRC
                )
                pendingGameplayPadSerial = nil
                pendingGameplayPadCRC = nil
                session.shutdownAndBoot(
                    isoName: pendingGameName,
                    launchTransition: transition
                )
            }
        case .stop:
            if index == 1 {
                scheduleStopRunningGame()
            } else {
                showStopAlert = false
            }
        case .deleteGameData:
            if index == 1, let game = pendingDeleteDataGame {
                deleteGameData(game)
            }
            pendingDeleteDataGame = nil
        case .deleteGame:
            if let game = pendingDeleteGame {
                if index == 1 {
                    deleteGame(game, deleteData: false)
                } else if index == 2 {
                    deleteGame(game, deleteData: true)
                }
            }
            pendingDeleteGame = nil
        case .gameAction:
            gameActionMessage = nil
        case .coverResult:
            coverStore.showCoverAlert = false
        case .replaceFiles:
            if index == 1 {
                importGames(
                    pendingGameImportURLs,
                    allowReplacingExistingFiles: true
                )
            }
            showGameReplacementAlert = false
            clearPendingGameImport()
        case .backgroundError:
            showBackgroundAssetError = false
        }
    }

    func dismissControllerAlert(
        _ kind: GameLibraryControllerAlertKind
    ) {
        switch kind {
        case .restart:
            showRestartAlert = false
            pendingGameplayLaunchTransition = nil
            pendingGameplayPadSerial = nil
            pendingGameplayPadCRC = nil
        case .stop:
            showStopAlert = false
        case .deleteGameData:
            pendingDeleteDataGame = nil
        case .deleteGame:
            pendingDeleteGame = nil
        case .gameAction:
            gameActionMessage = nil
        case .coverResult:
            coverStore.showCoverAlert = false
        case .replaceFiles:
            showGameReplacementAlert = false
            clearPendingGameImport()
        case .backgroundError:
            showBackgroundAssetError = false
        }
    }

    /// Tapping the scrim or pressing Back dismisses the recommendation without
    /// launching the game. "Cancel and Launch" remains the only dismissal path
    /// which deliberately continues into gameplay.
    func cancelAutomaticCustomSkinLaunch(
        playsReturnSound: Bool = false
    ) {
        if playsReturnSound {
            MenuAudioPackManager.shared.playEvent(.return)
        }
        pendingAutomaticCustomSkinLaunch = nil
        pendingGameplayLaunchTransition = nil
        pendingGameplayPadSerial = nil
        pendingGameplayPadCRC = nil
    }

    @discardableResult
    func dismissControllerPresentation() -> Bool {
        if gameInfoTarget != nil {
            gameInfoTarget = nil
        } else if gameSettingsTarget != nil {
            gameSettingsTarget = nil
        } else if padLayoutEditorTarget != nil {
            padLayoutEditorTarget = nil
        } else if discLinkTarget != nil {
            discLinkTarget = nil
        } else if compressGamesTarget != nil {
            compressGamesTarget = nil
        } else if savesTarget != nil {
            savesTarget = nil
        } else if library.arrangement.styledFolder != nil {
            library.arrangement.styledFolder = nil
        } else if cheatsManagerTarget != nil {
            cheatsManagerTarget = nil
        } else if showRestartAlert {
            showRestartAlert = false
            pendingGameplayLaunchTransition = nil
            pendingGameplayPadSerial = nil
            pendingGameplayPadCRC = nil
        } else if showStopAlert {
            showStopAlert = false
        } else if pendingDeleteGame != nil {
            pendingDeleteGame = nil
        } else if pendingDeleteDataGame != nil {
            pendingDeleteDataGame = nil
        } else if gameActionMessage != nil {
            gameActionMessage = nil
        } else if coverStore.showCoverAlert {
            coverStore.showCoverAlert = false
        } else if showCoverTemplateEditor {
            showCoverTemplateEditor = false
        } else if showsSearchField {
            showsSearchField = false
        } else if showGameReplacementAlert {
            showGameReplacementAlert = false
            clearPendingGameImport()
        } else if showBackgroundAssetError {
            showBackgroundAssetError = false
        } else if showGameImporter {
            showGameImporter = false
        } else if showCoverImporter {
            showCoverImporter = false
            pendingCoverGameName = nil
        } else if showCoverPhotoPicker {
            showCoverPhotoPicker = false
            pendingCoverPhotoGameName = nil
        } else {
            return false
        }
        return true
    }
}
