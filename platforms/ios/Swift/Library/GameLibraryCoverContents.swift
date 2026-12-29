// GameLibraryCoverContents.swift — what the library's context menu and skin chooser covers show
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GameLibraryContextMenuCover: View {
    let controller: GameLibraryControllerCoordinator
    let library: GameLibraryModel
    let controllerInput: MenuControllerInputRouter?

    var body: some View {
        GameLibraryControllerContextMenuPresenter(
            state: controller.controllerContextMenuState
        ) { gameID, section, selectedAction in
            if let game = library.games.first(where: { $0.id == gameID }) {
                ControllerGameContextMenu(
                    game: game,
                    controllerInput: controllerInput,
                    sectionTitle: controller.controllerContextMenuTitle(
                        for: section
                    ),
                    items: controller.controllerContextMenuItems(
                        for: game,
                        section: section
                    ),
                    selectedAction: selectedAction,
                    isGameRunning: library.isRunning(game),
                    onPlayOrStop: {
                        controller.deferControllerContextMenuSelection(
                            .playOrStop,
                            for: game
                        )
                    },
                    onSelect: { action in
                        controller.performControllerContextMenuAction(
                            action,
                            for: game
                        )
                    },
                    onDismiss: {
                        controller.closeControllerContextMenu()
                    }
                )
                .isolatedMenuGlassContainer()
            }
        }
    }
}

struct GameLibrarySkinPickerCover: View {
    let controller: GameLibraryControllerCoordinator
    let controllerInput: MenuControllerInputRouter?

    var body: some View {
        if let pending = controller.pendingAutomaticCustomSkinLaunch {
            let launching = pending.purpose == .gameLaunch
            let dismiss = { controller.cancelAutomaticCustomSkinLaunch(playsReturnSound: true) }
            SkinPickerPanel(
                controllerInput: controllerInput,
                gameName: pending.game.displayName,
                message: launching ? "Apply the recommended skin and controller layout before launching?" : nil,
                proposals: pending.proposals,
                selection: binding(\.selectedProposalIndex, of: pending),
                setsLayout: binding(\.setCustomLayout, of: pending),
                doNotShowAgain: launching ? binding(\.doNotShowAgain, of: pending) : nil,
                onApply: { controller.completeAutomaticCustomSkinLaunch(apply: true) },
                onCancel: launching ? { controller.completeAutomaticCustomSkinLaunch(apply: false) } : dismiss,
                onDismiss: dismiss
            )
        }
    }

    private func binding<Value>(
        _ path: WritableKeyPath<PendingAutomaticCustomSkinLaunch, Value> & Sendable,
        of pending: PendingAutomaticCustomSkinLaunch
    ) -> Binding<Value> {
        // The closing cover still reads this once the launch is gone.
        Binding(
            get: { (controller.pendingAutomaticCustomSkinLaunch ?? pending)[keyPath: path] },
            set: { controller.pendingAutomaticCustomSkinLaunch?[keyPath: path] = $0 }
        )
    }
}
