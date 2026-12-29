// GameplayOverlayHost.swift — The game screen's pause card, quick menu and child panels
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

/// The pause card, its child panels and their sheets. It takes the overlay model whole, since its
/// builders read more of it than eight inputs would carry.
struct GameplayOverlayHost: View {
    let overlay: GameplayOverlayModel
    let feedback: GameplayFeedback
    @Binding var userVirtualPadVisible: Bool
    @Binding var fullScreen: Bool
    @Binding var menuButtonHidden: Bool
    let vmMenuAvailable: Bool
    let gameMenuAvailable: Bool
    let virtualPadHiddenByController: Bool
    let activePadLayoutDisplayName: String
    let effectivePadSkinDescriptor: VPadSkinDescriptor
    let runtimePadLayoutEditorContext: PadLayoutEditorContext
    let screenIsLandscape: Bool
    let applyControllerSkin: (VPadSkinDescriptor) -> Void
    let finishRuntimePadLayoutEditing: () -> Void

    @State private var appState = AppState.shared
    @State private var session = GameSession.shared
    @State private var settings = SettingsStore.shared
    @Environment(\.menuControllerInputRouter) private var controllerInput
    private let saveStateUndo = SaveStateUndoModel.shared

    var body: some View {
        Color.clear
            .allowsHitTesting(false)
            .overlay {
                runtimeQuickMenuOverlay
            }
            .overlay {
                // The same shortcut bar under the pause menu. It goes the moment the menu closes.
                if overlay.overlayRoute == .paused {
                    GeometryReader { geo in
                        let insets = geo.safeAreaInsets
                        let window = CGSize(width: geo.size.width + insets.leading + insets.trailing,
                                            height: geo.size.height + insets.top + insets.bottom)
                        // iPhone Duo's inner pause card shows the tiles in its footer instead.
                        if !(appState.hingePresent && usesLargeLayout(windowSize: window)), !usesPS2Menu {
                            GameplayControllerShortcutHelpOverlay(
                                settings: settings,
                                controllerInput: controllerInput,
                                overPauseMenu: true
                            )
                        }
                    }
                        .transition(.identity)
                }
            }
    }

    @ViewBuilder
    private var pauseMenuOverlay: some View {
        if case .paused = overlay.overlayRoute {
            // Only in `.paused`: a child covers the screen, and the card returns when it closes.
            GameOverlayContainer(
                onTapOutside: { overlay.resumeGameplayAfterControllerRelease(controllerInput: nil) },
                frameMode: .landscapePanel,
                // Room for the controller shortcut bar, which shows while this card is up.
                bottomReserve: controllerInput?.hasConnectedController == true
                    ? GameplayControllerShortcutHelpOverlay.pauseCardReserve : 0,
                spreadsAcrossFold: true
            ) { metrics in
                QuickMenuView(
                    settings: settings,
                    padVisible: $userVirtualPadVisible,
                    fullScreen: $fullScreen,
                    menuButtonHidden: $menuButtonHidden,
                    vmMenuAvailable: vmMenuAvailable,
                    gameMenuAvailable: gameMenuAvailable,
                    virtualPadHiddenByController: virtualPadHiddenByController,
                    // Presets are frontend work, so they stay when a build omits a renderer.
                    shaderChainAvailable: true,
                    gameTitle: session.currentRuntimeGameTitle(gameMenuAvailable: gameMenuAvailable),
                    variant: metrics.variant,
                    returningFrom: overlay.pauseMenuChild,
                    foldMemory: Bindable(overlay).pauseCardFoldMemory,
                    activePadLayoutName: activePadLayoutDisplayName,
                    activeControllerSkinName:
                        effectivePadSkinDescriptor.displayName,
                    capture: overlay.pauseCapture,
                    captureFinishing: overlay.pauseCaptureResumeRefused,
                    showStopConfirmation: Bindable(overlay).showStopConfirmation,
                    onCycleOSD: { overlay.shortcuts.cycleOsdPreset() },
                    onOpen: { destination in
                        // Its list opens at the top, so a row further down from last time would be selected out of sight.
                        if destination == .saveStates {
                            controllerInput?.rememberNavigationFocusKey(
                                ControllerAccessibilityNavigationSession.explicitKey(SaveStatesPanel.saveID(1)),
                                forScope: SaveStatesPanel.scopeKey
                            )
                        }
                        overlay.openPauseMenuChild(destination, gameMenuAvailable: gameMenuAvailable)
                    },
                    onBackToMenu: returnToMenu,
                    onStop: stopGame,
                    onResume: {
                        if settings.controller.hapticFeedback { GameEventHaptics.shared.light.impactOccurred() }
                        overlay.resumeGameplayAfterControllerRelease(controllerInput: controllerInput)
                    },
                    onCapture: capture
                )
                .sheet(item: Bindable(overlay).pauseCaptureSharing, content: captureSharing)
            }
        }
    }

    private func capture(_ action: PauseCaptureAction) {
        overlay.pauseCaptureAction(action) { [controllerInput] in controllerInput?.anyButtonPressed == true }
        if action == .report {
            overlay.openPauseMenuChild(.reportProblem, gameMenuAvailable: gameMenuAvailable)
        }
    }

    private func captureSharing(_ item: ShareSheetItem) -> some View {
        ActivityShareSheet(activityItems: (try? FileManager.default.contentsOfDirectory(
            at: item.url, includingPropertiesForKeys: nil)) ?? [item.url])
    }

    /// PS2 Mode's own menu stands in place of the pause card.
    private var usesPS2Menu: Bool {
#if !ARMSX2_PS2_MODE
        false
#else
        PS2Mode.shared.session != nil && controllerInput != nil
#endif
    }

    private var pauseCard: some View {
        // Keyed on rotation, so its GeometryReader drops stale landscape metrics.
        pauseMenuOverlay.id(screenIsLandscape)
    }

#if ARMSX2_PS2_MODE
    private var ps2Menu: PS2InGame {
        PS2InGame(
            title: session.currentRuntimeGameName(gameMenuAvailable: gameMenuAvailable),
            resume: { overlay.resumeGameplayAfterControllerRelease(controllerInput: controllerInput) },
            open: { overlay.openPauseMenuChild($0, gameMenuAvailable: gameMenuAvailable) },
            reset: { overlay.resetCurrentROM() },
            returnToMenu: returnToMenu,
            close: stopGame,
            overlay: overlay,
            capture: capture
        )
    }
#endif

    private func returnToMenu() {
        session.returnToMenu()
        // The game stays open behind the menu, and the app can be closed from there.
        if settings.autoSaveEnabled, settings.autoSaveOnLeave {
            SaveStateAutoSave.shared.save(leaving: true) { _ in }
        }
    }

    private func stopGame() {
        MenuAudioPackManager.shared
            .playStoppingGameOnMainInterface()
        if settings.controller.hapticFeedback { GameEventHaptics.shared.medium.impactOccurred() }
        overlay.overlayRoute = .hidden
        // Leave now, so nobody watches gameplay through the card while NVRAM flushes.
        session.returnToMenu()
        session.stopGame()
    }

    /// One host for the whole Quick Menu tree. In gameplay it is EmptyView, so none of it is mounted.
    @ViewBuilder
    private var runtimeQuickMenuOverlay: some View {
        switch overlay.overlayRoute {
        case .hidden:
            EmptyView()
        case .paused:
#if !ARMSX2_PS2_MODE
            pauseCard
#else
            if let ps2Session = PS2Mode.shared.session, let controllerInput {
                PS2InGameView(session: ps2Session, menu: ps2Menu, controllerInput: controllerInput)
                    .sheet(item: Bindable(overlay).pauseCaptureSharing, content: captureSharing)
                    // The menu under the sheet must not move.
                    .onChange(of: overlay.pauseCaptureSharing == nil) { _, isClosed in ps2Session.controller.isPadTaken = !isClosed }
            } else {
                pauseCard
            }
#endif
        case .pausedPresenting(let destination):
            switch destination {
            case .padLayout:
                PadEditorView(
                    context: runtimePadLayoutEditorContext,
                    backdrop: .pausedGame,
                    onDismiss: { finishRuntimePadLayoutEditing() }
                )
                .frame(
                    maxWidth: .infinity,
                    maxHeight: .infinity,
                    alignment: .top
                )
            case .perGame, .gameController, .shaders:
                ZStack {
                    // Not keyed: a rebuild would discard unsaved per-game edits.
                    GameOverlayContainer(frameMode: .landscapePanel) { _ in
                        runtimePerGameSettingsContent
                    }
                    .opacity(
                        overlay.runtimePerGameLivePreviewPresentation.hidesSettingsUI
                            ? 0
                            : 1
                    )
                    .allowsHitTesting(
                        overlay.runtimePerGameLivePreviewPresentation == .editing
                    )
                    .accessibilityHidden(
                        overlay.runtimePerGameLivePreviewPresentation.hidesSettingsUI
                    )

                    if overlay.runtimePerGameLivePreviewPresentation.hidesSettingsUI {
                        PerGameLivePreviewExitOverlay(
                            controllerInput: controllerInput,
                            stopsWithCircle:
                                settings.appearance.perGameLivePreviewStopsWithCircle
                        ) {
                            overlay.runtimePerGameLivePreviewDismissRequest &+= 1
                        }
                        .transition(.opacity)
                        .zIndex(20_100)
                    }
                }
            case .controllerSkin:
                RuntimeControllerSkinPicker(
                    serial: PadLayoutGameIdentity.normalizedSerial(
                        overlay.runtimePadLayoutIdentity?.serial ?? session.gameplayPadSerial
                    ),
                    identity: overlay.runtimePadLayoutIdentity,
                    currentSkinID: effectivePadSkinDescriptor.id,
                    gameName: session.currentRuntimeGameTitle(gameMenuAvailable: gameMenuAvailable),
                    controllerInput: controllerInput,
                    feedback: feedback,
                    onApplied: applyControllerSkin,
                    onDismiss: overlay.dismissRuntimeControllerSkinPicker
                )
            case .saveStates:
                GameOverlayContainer(frameMode: .landscapePanel, ipadPortraitHeightCap: .infinity) { metrics in
                    SaveStatesPanel(
                        settings: settings,
                        undo: saveStateUndo,
                        // A portrait leaf beside iPhone Duo's fold is phone-sized, so it takes the phone rows.
                        variant: metrics.isLandscape || !screenIsLandscape ? metrics.variant : .phonePortrait,
                        landscape: screenIsLandscape,
                        gameTitle: session.currentRuntimeGameTitle(gameMenuAvailable: gameMenuAvailable),
                        statusHandler: { message, isImportant in
                            feedback.presentStatusMessage(
                                message,
                                displayDuration: isImportant
                                    ? GameplayFeedback.importantStatusDisplayDuration
                                    : GameplayFeedback.briefStatusDisplayDuration
                            )
                        },
                        onLoaded: { overlay.resumeGameplayAfterControllerRelease(controllerInput: controllerInput) },
                        onClose: { overlay.overlayRoute = .paused },
                        onOpenControllerMacros: { overlay.openPauseMenuChild(.gameController, gameMenuAvailable: gameMenuAvailable) }
                    )
                }
            case .changeDisc:
                GameOverlayContainer(frameMode: .landscapePanel) { metrics in
                    ChangeDiscPanel(
                        settings: settings,
                        variant: metrics.variant,
                        discs: overlay.discSwapNames ?? [],
                        isLoading: overlay.discSwapNames == nil,
                        driveDisc: ARMSX2Bridge.discInDriveName(),
                        onEject: {
                            overlay.ejectDisc()
                            overlay.overlayRoute = .paused
                        },
                        onInsert: { disc in
                            overlay.changeDisc(to: disc)
                            overlay.overlayRoute = .paused
                        },
                        onRestart: { disc in
                            ControllerPrompt.shared.ask(
                                String(format: settings.localized("Restart with %@?"), GameDisplayNameStore.shared.displayName(for: disc)),
                                message: settings.localized("Unsaved progress will be lost."),
                                actions: [
                                    .cancel,
                                    .init(title: settings.localized("Restart"), isDestructive: true) { overlay.restartWithDisc(disc) },
                                ]
                            )
                        },
                        onClose: { overlay.overlayRoute = .paused }
                    )
                }
            case .resetROM:
                runtimeConfirmation(
                    "Restart Game?",
                    message: "Restart the current game? Unsaved progress will be lost.",
                    confirm: "Restart Game",
                    scopeKey: "runtime.reset-rom-confirmation",
                    action: overlay.resetCurrentROM
                )
            case .clearCache:
                runtimeConfirmation(
                    "Clear this game's cache?",
                    message: "Removes files the app made for this game. Saves, states and settings stay.",
                    confirm: "Clear Cache",
                    scopeKey: "runtime.clear-cache-confirmation"
                ) {
                    overlay.overlayRoute = .hidden
                    overlay.clearCurrentGameCache(gameMenuAvailable: gameMenuAvailable)
                }
            case .speed:
                GameOverlayContainer(frameMode: .landscapePanel) { _ in
                    SpeedControlPanel(settings: settings, onClose: { overlay.overlayRoute = .paused })
                        .modifier(PauseMenuPanel())
                }
                .accessibilityElement(children: .contain)
                .accessibilityAction(.escape) { overlay.overlayRoute = .paused }
            case .macroStudio:
                GameOverlayContainer(frameMode: .landscapePanel) { _ in
                    PadMacroStudioPanel(session: overlay.macroSession, onClose: { overlay.overlayRoute = .paused })
                        .modifier(PauseMenuPanel())
                }
                .accessibilityElement(children: .contain)
                .accessibilityAction(.escape) { overlay.overlayRoute = .paused }
            case .retroAchievements:
                GameOverlayContainer(frameMode: .landscapePanel) { _ in
                    RetroAchievementsGamePanel(
                        settings: settings,
                        onClose: { overlay.overlayRoute = .paused },
                        onRestartForHardcore: { overlay.openPauseMenuChild(.resetROM, gameMenuAvailable: gameMenuAvailable) }
                    )
                        .modifier(PauseMenuPanel())
                }
                .accessibilityElement(children: .contain)
                .accessibilityAction(.escape) { overlay.overlayRoute = .paused }
            case .cheats:
                GameOverlayContainer(frameMode: .landscapePanel) { _ in
                    CheatsPatchesManagerView(
                        isoName: ARMSX2Bridge.currentGameISOName() ?? "",
                        gameTitle: session.currentRuntimeGameTitle(gameMenuAvailable: gameMenuAvailable) ?? "",
                        launchContext: .inGame,
                        controllerInput: controllerInput,
                        onClose: { overlay.overlayRoute = .paused },
                        session: overlay.cheatsSession
                    )
                    .modifier(PauseMenuPanel())
                }
                .accessibilityElement(children: .contain)
                .accessibilityAction(.escape) { overlay.overlayRoute = .paused }
            case .reportProblem:
                if let request = overlay.reportRequest {
                    GameOverlayContainer(frameMode: .landscapePanel) { _ in
                        ReportSheet(request: request, capture: overlay.gsCapture, onClose: {
                            overlay.reportRequest = nil
                            overlay.overlayRoute = .paused
                        })
                        .modifier(PauseMenuPanel())
                    }
                    .accessibilityElement(children: .contain)
                    .accessibilityAction(.escape) {
                        overlay.reportRequest = nil
                        overlay.overlayRoute = .paused
                    }
                }
            }
        }
    }

    private func runtimeConfirmation(
        _ title: String,
        message: String,
        confirm: String,
        scopeKey: String,
        action: @escaping () -> Void
    ) -> some View {
        ControllerNavigationAlert(
            title: settings.localized(title),
            message: settings.localized(message),
            actions: [
                .init(
                    id: "cancel",
                    title: settings.localized("Cancel")
                ),
                .init(
                    id: "confirm",
                    title: settings.localized(confirm),
                    isDestructive: true
                ),
            ],
            selectedIndex: 0,
            onSelect: { index in
                if index == 0 {
                    overlay.overlayRoute = .paused
                } else {
                    action()
                }
            },
            onDismiss: {
                overlay.overlayRoute = .paused
            }
        )
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            scopeKey: scopeKey,
            priority: 320,
            orbStyle: .plain,
            onBack: {
                overlay.overlayRoute = .paused
                return true
            },
            usesExplicitTargetGeometryOnly: true,
            preferredInitialFocusLabel: settings.localized("Cancel")
        )
    }

    @ViewBuilder
    private var runtimePerGameSettingsContent: some View {
        if let runtimePerGameSettingsEntry = overlay.runtimePerGameSettingsEntry {
            PerGameSettingsPanel(
                game: runtimePerGameSettingsEntry,
                preloadedSettings: overlay.runtimePerGameSettings,
                savesToRunningGame: true,
                initiallySelectsGameController:
                    overlay.runtimePerGameStartsInGameController,
                initiallySelectsShaders: overlay.runtimePerGameStartsInShaders,
                controllerInput: controllerInput,
                livePreviewDismissRequest:
                    overlay.runtimePerGameLivePreviewDismissRequest,
                onLivePreviewPresentationChange: { presentation in
                    guard case .pausedPresenting(let destination) = overlay.overlayRoute,
                          destination == .perGame
                            || destination == .gameController
                            || destination == .shaders else { return }
                    overlay.runtimePerGameLivePreviewPresentation = presentation
                    ARMSX2Bridge.setPerGameLivePreviewAudioMuted(
                        presentation != .editing
                    )
                    if presentation == .editing || presentation == .finishing {
                        overlay.runtimePerGameLivePreviewToast?.clear()
                    }
                    overlay.updateRuntimeOverlayPause()
                },
                onLivePreviewStatusChange: { status in
                    overlay.runtimePerGameLivePreviewToast?.present(status)
                }
            ) {
                overlay.closePerGameSettingsOverlay()
            }
        } else {
            NavigationStack {
                ContentUnavailableView(
                    settings.localized("No Game Active"),
                    systemImage: "gamecontroller",
                    description: Text(settings.localized("Start a game before changing per-game settings."))
                )
                .navigationTitle(settings.localized("Per-Game Settings"))
                .navigationBarTitleDisplayMode(.inline)
                .toolbar {
                    ToolbarItem(placement: .confirmationAction) {
                        Button(settings.localized("Done")) {
                            overlay.closePerGameSettingsOverlay()
                        }
                    }
                }
            }
        }
    }
}

/// The look of a page from the pause menu, with room under it for the keyboard.
private struct PauseMenuPanel: ViewModifier {
    @Environment(\.overlayKeyboardOverlap) private var keyboardOverlap

    func body(content: Content) -> some View {
        content
            .contextMenuPanelTextAppearance(text: .white)
            .safeAreaInset(edge: .bottom, spacing: 0) { Color.clear.frame(height: keyboardOverlap) }
            .glassSurface(clear: false, cornerRadius: 26)
    }
}
