// GameScreenView.swift — Unified game screen (Metal + Virtual Pad + Menu)
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit
import GameController
import Observation

private struct GameScreenSizePreferenceKey: PreferenceKey {
    static let defaultValue: CGSize = .zero
    static func reduce(value: inout CGSize, nextValue: () -> CGSize) {
        value = nextValue()
    }
}

struct GameScreenView: View {
    let showsGameplayControllerShortcutHelp: Bool

    init(showsGameplayControllerShortcutHelp: Bool) {
        self.showsGameplayControllerShortcutHelp = showsGameplayControllerShortcutHelp
        // Built together so the coordinator and the overlay raise their toasts on the banners this view shows.
        let feedback = GameplayFeedback()
        let shortcuts = GameplayShortcutCoordinator(feedback: feedback)
        _feedback = State(initialValue: feedback)
        _shortcuts = State(initialValue: shortcuts)
        _overlay = State(initialValue: GameplayOverlayModel(feedback: feedback, shortcuts: shortcuts))
    }

    @State private var appState = AppState.shared
    @State private var session = GameSession.shared
    @State private var settings = SettingsStore.shared
    @State private var dynamicSettings = SettingsStore.shared.dynamicThumbsticks
    @State private var layoutPresets = PadLayoutPresetStore.shared
    @State private var skinLibrary = VPadSkinLibraryStore.shared
    @State private var touchActionSession = VirtualPadTouchActionSession()
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @State private var externalControllerConnected = false
    @State private var fullScreen = false
    @State private var menuButtonHidden = false
    @State private var vmMenuAvailable = false
    @State private var gameMenuAvailable = false
    @State private var noJITFallbackActive = false
    @State private var feedback: GameplayFeedback
    @State private var shortcuts: GameplayShortcutCoordinator
    @State private var overlay: GameplayOverlayModel
    private let saveStateUndo = SaveStateUndoModel.shared
    @State private var previousHideHomeIndicator = false
    @State private var previousHideStatusBar = false
    @State private var wasBackgrounded = false
    // Bumped when the pad editor closes, so the pad is rebuilt with fresh UIKit controls.
    @State private var padRebuildToken = 0
    // A tap on the game shows the hidden menu button for a moment.
    @State private var menuButtonRevealed = false
    @State private var menuRevealTask: Task<Void, Never>?
    // Only the pause menu is keyed on this. The per-game panel holds unsaved edits.
    @State private var screenIsLandscape = true
    /// The skin's own pause button takes the place of the menu button.
    @State private var skinHasPauseButton = false
    /// How far the pad's buttons reach into the performance overlay's corner, held sideways.
    @State private var cornerButtonReach: CGFloat = 0

    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.layoutDirection) private var layoutDirection

    var body: some View {
        GeometryReader { geo in
            // The window.
            let screen = CGSize(
                width: geo.size.width + geo.safeAreaInsets.leading + geo.safeAreaInsets.trailing,
                height: geo.size.height + geo.safeAreaInsets.top + geo.safeAreaInsets.bottom
            )
            let isLandscape = screen.width > screen.height

            Group {
                if isLandscape {
                    let padInsets = landscapePadInsets(geo, screen: screen)
                    let pad = effectiveVirtualPadVisible ? landscapePad(
                        geo,
                        screen: screen,
                        layout: effectivePadLayoutSnapshot ?? PadLayoutStore.shared.snapshot(),
                        skin: effectivePadSkinDescriptor,
                        analogStickScale: settings.controller.analogStickScale
                    ) : nil
                    let canvasSize = CGSize(width: max(0, screen.width - padInsets.leading - padInsets.trailing), height: screen.height)
                    let activeV2 = activeV2Layout(descriptor: effectivePadSkinDescriptor, isLandscape: true, screen: screen)
                    let screenRect = pad != nil ? activeV2?.resolvedScreenRect(in: canvasSize, fitsDeck: false) : nil
                    let hidesDefaultMenuButton = pad != nil && activeV2?.showsPauseButton(in: canvasSize, fitsDeck: false) == true
                    // Landscape: full-screen layout so pad coordinates match the layout editor.
                    ZStack {
                        if let screenRect, let pad {
                            Color.black
                            ZStack {
                                framedGameSurface(screenRect: screenRect)
                                virtualPadView(pad: pad, isLandscape: true, screen: screen, activeV2: activeV2)
                                    .id(padRebuildToken)
                                    .gameplayLaunchChrome(visible: session.gameplayLaunchControlsVisible)
                            }
                            .frame(width: canvasSize.width, height: canvasSize.height)
                            .padding(padInsets)
                        } else {
                            gameSurface.overlay { menuRevealTapCatcher }
                            AccessibilityHUDMirror()
                            if let pad {
                                virtualPadView(pad: pad, isLandscape: true, screen: screen, activeV2: activeV2)
                                    .padding(padInsets)
                                    .id(padRebuildToken)
                                    .gameplayLaunchChrome(visible: session.gameplayLaunchControlsVisible)
                            }
                            dynamicCrosshairOverlay
                        }
                        menuButtonOverlay(
                            noJITBelow: pad?.layout.reachesNoJITLabel(
                                size: canvasSize,
                                analogStickScale: CGFloat(settings.controller.analogStickScale)
                            ) == true,
                            hideMenuButton: hidesDefaultMenuButton
                        )
                            // The pad leaves the top right free for this, in every language.
                            .environment(\.layoutDirection, .leftToRight)
                            .padding(padInsets)
                            .gameplayLaunchChrome(visible: session.gameplayLaunchControlsVisible)
                    }
                    .onChange(of: hidesDefaultMenuButton, initial: true) { _, hides in skinHasPauseButton = hides }
                    .onChange(of: screenRect == nil ? buttonReach(pad: pad, activeV2: activeV2, canvas: canvasSize) + padInsets.trailing
                        - max(geo.safeAreaInsets.leading, geo.safeAreaInsets.trailing) : 0, initial: true) { _, reach in
                        cornerButtonReach = max(0, reach)
                    }
                    .ignoresSafeArea()
                } else {
                    // Portrait: game below the Dynamic Island; deck ignores the bottom inset to the foot of the window.
                    let deckHeight = screen.height - geo.safeAreaInsets.top
                    // Tabletop only: a fold running down a portrait window leaves the layout alone.
                    let fold = geo.activeFold(book: false)
                    let (gameHeight, pad, _) = portraitGameSplit(
                        width: geo.size.width,
                        deckHeight: deckHeight,
                        bottomInset: geo.safeAreaInsets.bottom,
                        fold: fold,
                        layout: effectiveVirtualPadVisible ? effectivePadLayoutSnapshot ?? PadLayoutStore.shared.snapshot() : nil,
                        skin: effectivePadSkinDescriptor,
                        analogStickScale: settings.controller.analogStickScale
                    )
                    let activeV2 = activeV2Layout(descriptor: effectivePadSkinDescriptor, isLandscape: false, screen: screen)
                    let portraitCanvasSize = CGSize(width: geo.size.width, height: deckHeight)
                    let screenRect = pad != nil ? activeV2?.resolvedScreenRect(in: portraitCanvasSize, fitsDeck: false) : nil
                    let padCanvasSize = screenRect != nil ? portraitCanvasSize
                        : CGSize(width: geo.size.width, height: deckHeight - gameHeight - (fold?.height ?? 0))
                    let hidesDefaultMenuButton = activeV2?.showsPauseButton(in: padCanvasSize, fitsDeck: pad?.scale != nil) == true && pad != nil

                    Group {
                        if let screenRect, let pad {
                            ZStack {
                                Color.black
                                framedGameSurface(screenRect: screenRect)
                                virtualPadView(pad: pad, isLandscape: false, screen: screen, activeV2: activeV2, deckTop: gameHeight)
                                    .frame(width: geo.size.width, height: deckHeight)
                                    .id(padRebuildToken)
                                    .gameplayLaunchChrome(visible: session.gameplayLaunchControlsVisible)
                            }
                            .frame(width: geo.size.width, height: deckHeight)
                        } else {
                            VStack(spacing: 0) {
                                gameSurface
                                    .frame(height: gameHeight)
                                    .clipped()
                                    .overlay { gameOverlays }
                                if let fold {
                                    Color.black.frame(height: fold.height)
                                }

                                if let pad {
                                    ZStack {
                                        Color.black
                                        virtualPadView(pad: pad, isLandscape: false, screen: screen, activeV2: activeV2)
                                            .frame(maxWidth: .infinity, maxHeight: .infinity)
                                            .gameplayLaunchChrome(visible: session.gameplayLaunchControlsVisible)
                                    }
                                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                                    .id(padRebuildToken)
                                }
                            }
                        }
                    }
                    .overlay(alignment: .topTrailing) {
                        if hidesDefaultMenuButton {
                            if noJITFallbackActive {
                                noJITLabel
                                    .padding(.top, 8)
                                    .padding(.trailing, 4)
                                    .gameplayLaunchChrome(visible: session.gameplayLaunchControlsVisible)
                            }
                        } else if showsMenuButton {
                            menuButtonCluster()
                                .padding(.top, 8)
                                .padding(.trailing, 4)
                                .gameplayLaunchChrome(visible: session.gameplayLaunchControlsVisible)
                        }
                    }
                    .onChange(of: hidesDefaultMenuButton, initial: true) { _, hides in skinHasPauseButton = hides }
                    .ignoresSafeArea(.container, edges: .bottom)
                    // Black fills the top safe area the game stays out of. The root is black only after a boot.
                    .background(Color.black.ignoresSafeArea())
                }
            }
            .preference(key: GameScreenSizePreferenceKey.self, value: screen)
            // Off the safe region, not the preference: the status bar moves one, not the other.
            .onChange(of: geo.size) { _, _ in syncFullscreenStateFromWindow() }
        }
        // Gameplay must not move when an overlay raises a keyboard.
        .ignoresSafeArea(.keyboard)
        // An overlay owns focus; the pad and menu button under it stay out of reach.
        .accessibilityHidden(overlay.overlayRoute != .hidden)
        .onPreferenceChange(GameScreenSizePreferenceKey.self) { size in
            // The window, so only a real rotation reaches this.
            let landscape = size.width > size.height
            if screenIsLandscape != landscape {
                screenIsLandscape = landscape
            }
        }
        .overlay {
            GameplayToastOverlays(feedback: feedback)
        }
        .overlay {
            if showsGameplayControllerShortcutHelp, overlay.overlayRoute == .hidden {
                GameplayControllerShortcutHelpOverlay(
                    settings: settings,
                    controllerInput: controllerInput
                )
                    .transition(.opacity.combined(with: .scale(scale: 0.96)))
            }
        }
        .overlay {
            GameplayOverlayHost(
                overlay: overlay,
                feedback: feedback,
                userVirtualPadVisible: $session.userVirtualPadVisible,
                fullScreen: $fullScreen,
                menuButtonHidden: $menuButtonHidden,
                vmMenuAvailable: vmMenuAvailable,
                gameMenuAvailable: gameMenuAvailable,
                virtualPadHiddenByController: virtualPadHiddenByController,
                activePadLayoutDisplayName: activePadLayoutDisplayName,
                effectivePadSkinDescriptor: effectivePadSkinDescriptor,
                runtimePadLayoutEditorContext: runtimePadLayoutEditorContext,
                screenIsLandscape: screenIsLandscape,
                applyControllerSkin: applyControllerSkin,
                finishRuntimePadLayoutEditing: finishRuntimePadLayoutEditing
            )
        }
        .overlay(alignment: .top) { topOverlay }
        // Over the pause menu, where a new skin is confirmed.
        .overlay(alignment: messageAtTop ? .top : .bottom) {
            GameScreenStatusToastOverlay(
                livePreview: overlay.runtimePerGameLivePreviewToast,
                fallback: feedback.statusBanner,
                edge: messageAtTop ? .top : .bottom
            )
        }
        .onChange(of: CGSize(width: overlaySideInset, height: overlayTopInset), initial: true) { _, inset in
            ARMSX2Bridge.setOverlayTopInset(inset.height, sideInset: inset.width)
        }
        .onDisappear { ARMSX2Bridge.setOverlayTopInset(0, sideInset: 0) }
        .animation(reduceMotion ? nil : .easeInOut(duration: 0.2), value: overlay.overlayRoute)
        .onAppear {
            let nativeEmulationOnlyMode = ARMSX2Bridge.isEmulationOnlyModeActive()
            // Back on a stripped VM, do not recreate what Emulation-Only Mode released.
            if !session.isEmulationOnlyMode && nativeEmulationOnlyMode {
                if session.restoreEmulationOnlyPresentation(makeEmulationOnlyPresentation) {
                    finishEmulationOnlyActivation()
                }
            } else if !session.isEmulationOnlyMode {
                FrameTimeDynamicResolutionController.shared.resumeAfterEmulationOnlyMode()
            }
            enterGameplaySystemChromeMode()
            syncFullscreenStateFromWindow()
            applyInitialFullscreenPreference()
            refreshExternalControllerConnectionState()
            refreshRuntimeMenuState()
            feedback.consumePendingRetroAchievementsToast()
            // A start that had to wait can get here after the app was left.
            overlay.appIsAway = UIApplication.shared.applicationState != .active
            offerToContinue()
            enterEmulationOnlyModeIfReady()
        }
        .onDisappear {
            overlay.resumeGameplayTask?.cancel()
            overlay.resumeGameplayTask = nil
            overlay.releaseAllQuickMenuPresentationResources()
            session.dropEmulationOnlyTransition()
            feedback.statusBanner.cancelDismiss()
            feedback.achievementsBanner.cancelDismiss()
            cancelMenuButtonReveal()
            leaveGameplaySystemChromeMode()
        }
        // Any route but `.hidden` keeps the VM paused.
        .onChange(of: overlay.overlayRoute) { _, route in
            if route == .hidden { (overlay.pauseMenuChild, overlay.pauseCardFoldMemory) = (nil, nil) }
            if route == .paused {
                // Child dismissal and background re-entry reach the card without an open action.
                refreshRuntimeMenuState()
            }
            overlay.updateRuntimeOverlayPause()
            updateRuntimeControllerMenuOwnership()
            overlay.scheduleInactiveQuickMenuResourceRelease(for: route, reduceMotion: reduceMotion)
        }
        .onChange(of: shortcuts.operationActive) { _, _ in
            overlay.updateRuntimeOverlayPause()
            updateRuntimeControllerMenuOwnership()
        }
        .onChange(of: overlay.runtimeOverlayPauseActive) { _, isPaused in
            // Entering Emulation-Only Mode resumes the game, so its delay starts again after a pause.
            if isPaused { session.cancelEmulationOnlyTransition() } else { enterEmulationOnlyModeIfReady() }
        }
        .onChange(of: controllerInput?.latestQuickPauseRequest) { _, request in
            // On a controller, the way to stop a recording.
            if request != nil, overlay.macroSession.isActive { return overlay.macroSession.finish() }
            // Escape closes the card too, or only the question on it. A controller only sends this during play.
            if request != nil, overlay.overlayRoute == .paused, overlay.pauseCaptureSharing == nil {
                guard !overlay.showStopConfirmation else { return overlay.showStopConfirmation = false }
                return overlay.resumeGameplayAfterControllerRelease(controllerInput: nil)
            }
            guard request != nil,
                  overlay.overlayRoute == .hidden,
                  !shortcuts.operationActive else { return }
            if settings.controller.hapticFeedback { GameEventHaptics.shared.medium.impactOccurred() }
            controllerInput?.setMenuActive(true)
            controllerInput?.playFeedback(.tabTransition)
            refreshRuntimeMenuState()
            overlay.overlayRoute = .paused
        }
        .onChange(of: controllerInput?.latestEmulationShortcutRequest) { _, request in
            guard let request, overlay.overlayRoute == .hidden, !overlay.macroSession.isActive else { return }
            shortcuts.handleEmulationControllerShortcut(request.shortcut)
        }
        // Not scenePhase: this view lives in SDL's UIKit scene, where it stays .background.
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.willResignActiveNotification)) { _ in
            SaveStateAutoSave.shared.appLeaves { overlay.appIsAway = true }
        }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.didEnterBackgroundNotification)) { _ in
            wasBackgrounded = true
        }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.didBecomeActiveNotification)) { _ in
            syncFullscreenStateFromWindow()
            // Back from the background, open the pause menu so resuming is deliberate.
            if wasBackgrounded, overlay.macroSession.isActive {
                overlay.macroSession.finish()
            } else if wasBackgrounded && overlay.overlayRoute == .hidden {
                refreshRuntimeMenuState()
                overlay.overlayRoute = .paused
            }
            wasBackgrounded = false
            // After the route, so the game never runs for a moment before the pause menu.
            SaveStateAutoSave.shared.appReturns()
            overlay.appIsAway = false
        }
        .onChange(of: fullScreen) { _, isEnabled in
            applyFullscreenState(isEnabled)
        }
        .onChange(of: session.gameplayLaunchTransition?.id) { previous, current in
            // Keep system chrome still until the launch card's transition has faded away.
            guard previous != nil, current == nil else { return }
            applyFullscreenState(fullScreen)
        }
        .onChange(of: settings.appearance.hideGameplayStatusBar) { _, _ in
            updateGameplayStatusBar(forFullscreen: fullScreen)
        }
        .onChange(of: settings.controller.hideMenuButton) { _, isHidden in
            if menuButtonHidden != isHidden {
                menuButtonHidden = isHidden
            }
            cancelMenuButtonReveal()
        }
        .onChange(of: settings.emulationOnlyModeEnabled) { _, isEnabled in
            if isEnabled {
                enterEmulationOnlyModeIfReady()
            } else {
                session.cancelEmulationOnlyTransition()
            }
        }
        .onChange(of: session.emulationOnlyStartupReady) { _, isReady in
            if isReady {
                enterEmulationOnlyModeIfReady()
            }
        }
        .onReceive(NotificationCenter.default.publisher(for: .ARMSX2iOSRuntimeMenuStateChanged)) { _ in
            refreshRuntimeMenuState()
            offerToContinue()
        }
        .onReceive(
            NotificationCenter.default.publisher(
                for: .ARMSX2iOSEmulationOnlyResourcesReleased
            )
        ) { _ in
            finishEmulationOnlyActivation()
        }
        .onReceive(NotificationCenter.default.publisher(for: .GCControllerDidConnect)) { _ in
            refreshExternalControllerConnectionState()
            enterEmulationOnlyModeIfReady()
        }
        .onReceive(NotificationCenter.default.publisher(for: .GCControllerDidDisconnect)) { _ in
            refreshExternalControllerConnectionState()
            if overlay.overlayRoute == .hidden, !overlay.macroSession.isActive { overlay.overlayRoute = .paused }
        }
        .onReceive(NotificationCenter.default.publisher(for: gameplaySurfaceTapNotification)) { _ in
            revealMenuButtonBriefly()
        }
        .onReceive(NotificationCenter.default.publisher(for: .ARMSX2RetroAchievements)) { _ in
            feedback.consumePendingRetroAchievementsToast()
        }
        .persistentSystemOverlays(.hidden)
    }

    /// Leaves Resume and the controller shortcut bar at the bottom free.
    private var messageAtTop: Bool {
        overlay.overlayRoute == .hidden
            ? showsGameplayControllerShortcutHelp
            : !overlay.runtimePerGameLivePreviewPresentation.hidesSettingsUI
    }

    private var runPadShortcut: ((PadShortcut) -> Void)? { overlay.macroSession.isActive ? nil : { shortcuts.run($0) } }
    private var showsMenuButton: Bool {
        (!menuButtonHidden || menuButtonRevealed) && !overlay.macroSession.isActive
            // It would stick out from behind the editor's bar.
            && overlay.overlayRoute != .pausedPresenting(.padLayout)
    }

    /// The performance overlay can sit in the menu button's corner: position 1 is top left, 3 is top right.
    private var overlayTopInset: CGFloat {
        let corner = layoutDirection == .rightToLeft && !screenIsLandscape ? 1 : 3
        return showsMenuButton && !skinHasPauseButton && settings.osdPreset != .off && settings.osdPerformancePosition == corner
            && !appState.externalDisplayConnected ? 46 : 0
    }

    /// Upright, a menu's panel stops 16 points from the edge, so the text behind it does too.
    private var overlaySideInset: CGFloat {
        guard !appState.externalDisplayConnected else { return 0 }
        if screenIsLandscape { return cornerButtonReach }
        return overlay.overlayRoute != .hidden && !overlay.runtimePerGameLivePreviewPresentation.hidesSettingsUI ? 16 : 0
    }

    private func buttonReach(pad: PadPlacement?, activeV2: SkinManifestRuntimeLayout?, canvas: CGSize) -> CGFloat {
        let position = settings.osdPerformancePosition
        guard let pad, settings.osdPreset != .off, position == 1 || position == 3 else { return 0 }
        let frames = activeV2?.controlFrames(in: canvas) ?? pad.layout.controlGeometries(
            size: canvas, landscape: true, analogStickScale: CGFloat(settings.controller.analogStickScale)
        ).map(\.visibleFrame)
        return frames.filter { $0.minY < 110 }.map { position == 3 ? canvas.width - $0.minX : $0.maxX }
            .filter { $0 < canvas.width / 3 }.max() ?? 0
    }

    private var gameSurface: some View {
        PhoneGameSurface()
            .onTapGesture { revealMenuButtonBriefly() }
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(Text("Game display"))
            .accessibilityAddTraits(.isImage)
            .accessibilityHint(Text("VoiceOver image recognition can read on-screen text."))
    }

    private var gameOverlays: some View {
        ZStack {
            menuRevealTapCatcher
            AccessibilityHUDMirror()
            dynamicCrosshairOverlay
        }
    }

    private func framedGameSurface(screenRect: CGRect) -> some View {
        gameSurface
            .overlay { gameOverlays }
            .frame(width: screenRect.width, height: screenRect.height)
            .clipped()
            .position(x: screenRect.midX, y: screenRect.midY)
    }

    private func virtualPadView(pad: PadPlacement, isLandscape: Bool, screen: CGSize, activeV2: SkinManifestRuntimeLayout?, deckTop: CGFloat = 0) -> some View {
        VirtualControllerView(
            isLandscape: isLandscape,
            layoutSnapshot: pad.layout,
            skinDescriptor: effectivePadSkinDescriptor,
            touchActionSession: touchActionSession,
            largeLayout: usesLargeLayout(windowSize: screen),
            fitScale: pad.scale,
            onShortcut: runPadShortcut,
            onPauseMenu: openPauseMenu,
            preloadedV2Layout: activeV2,
            usesParentV2Layout: true,
            deckTop: deckTop
        )
    }

    private func activeV2Layout(descriptor: VPadSkinDescriptor, isLandscape: Bool, screen: CGSize) -> SkinManifestRuntimeLayout? {
        SkinManifestRuntimeLayout.cached(
            for: descriptor,
            isLandscape: isLandscape,
            device: usesLargeLayout(windowSize: screen) ? .ipad : .iphone,
            screenClass: SkinManifestRuntimeLayout.currentScreenClass(),
            skinLibrary: skinLibrary
        )
    }

    private func openPauseMenu() {
        guard overlay.overlayRoute == .hidden, !shortcuts.operationActive, !overlay.macroSession.isActive else { return }
        controllerInput?.setMenuActive(true)
        MenuAudioPackManager.shared.playEvent(.tabTransition)
        if settings.controller.hapticFeedback { GameEventHaptics.shared.light.impactOccurred() }
        refreshRuntimeMenuState()
        overlay.overlayRoute = .paused
    }

    @ViewBuilder
    private func menuButtonOverlay(noJITBelow: Bool, hideMenuButton: Bool = false) -> some View {
        if hideMenuButton {
            if noJITFallbackActive {
                VStack {
                    HStack {
                        Spacer()
                        noJITLabel
                    }
                    .padding([.top, .trailing], 8)
                    Spacer()
                }
            }
        } else if showsMenuButton {
            VStack {
                HStack {
                    Spacer()
                    if noJITBelow {
                        VStack(alignment: .trailing, spacing: 0) {
                            menuButton()
                            noJITLabel
                        }
                    } else {
                        menuButtonCluster()
                    }
                }
                .padding([.top, .trailing], 8)
                Spacer()
            }
        }
    }

    private func menuButton() -> some View {
        Button {
            openPauseMenu()
        } label: {
            menuButtonLabel
        }
        .accessibilityLabel(settings.localized("Pause Menu"))
        .accessibilityHint(settings.localized("Opens the pause menu"))
    }

    private func menuButtonCluster() -> some View {
        HStack(spacing: 6) {
            noJITLabel
            menuButton()
        }
    }

    @ViewBuilder
    private var noJITLabel: some View {
        if noJITFallbackActive {
            Text(settings.localized("No JIT"))
                .font(.caption.weight(.semibold))
                .uiCriticalForegroundStyle()
                .padding(.horizontal, 9)
                .padding(.vertical, 6)
                .background(.black.opacity(0.40), in: Capsule())
                .allowsHitTesting(false)
                .accessibilityLabel(settings.localized("No JIT mode"))
        }
    }

    private func enterEmulationOnlyModeIfReady() {
        guard !overlay.runtimeOverlayPauseActive else { return }
        session.enterEmulationOnlyModeIfReady(presentation: makeEmulationOnlyPresentation)
    }

    @MainActor
    private func makeEmulationOnlyPresentation() -> EmulationOnlyPresentation {
        let hasExternalController = !GCController.controllers().isEmpty
        let keepsVirtualControls =
            !hasExternalController ||
            (!settings.emulationOnlyDisableVirtualControls && effectiveVirtualPadVisible)
        let keepsQuickMenu = !settings.emulationOnlyDisableQuickMenu
        return EmulationOnlyPresentation(
            showsVirtualControls: keepsVirtualControls,
            showsQuickMenu: keepsQuickMenu,
            padLayoutSnapshot: keepsVirtualControls ? effectivePadLayoutSnapshot : nil,
            padSkinDescriptor: keepsVirtualControls ? effectivePadSkinDescriptor : nil
        )
    }

    @MainActor
    private func finishEmulationOnlyActivation() {
        guard let presentation = session.takeEmulationOnlyActivation() else { return }
        overlay.overlayRoute = .hidden
        if presentation.showsQuickMenu {
            menuButtonHidden = false
        }
        feedback.statusBanner.clear()
        feedback.achievementsBanner.cancelDismiss()
        cancelMenuButtonReveal()

        overlay.releaseAllQuickMenuPresentationResources()
        overlay.runtimePadLayoutIdentity = nil
        session.finishEmulationOnlyActivation(presentation)
    }

    private var dynamicCrosshairOverlay: some View {
        DynamicAimCrosshairOverlay(
            settings: dynamicSettings,
            leftRuntime: touchActionSession.left.crosshairState,
            rightRuntime: touchActionSession.right.crosshairState
        )
        .gameplayLaunchChrome(visible: session.gameplayLaunchControlsVisible)
    }

    // The render view is non-interactive on iOS 27, so the reveal tap needs a SwiftUI surface.
    private var menuRevealTapCatcher: some View {
        Color.clear
            .contentShape(Rectangle())
            .onTapGesture { revealMenuButtonBriefly() }
            .accessibilityHidden(true)
    }

    @ViewBuilder
    private var menuButtonLabel: some View {
        // An SF Symbol: a bundled PNG loaded fine but was nearly invisible over gameplay.
        Image(systemName: "pause.circle.fill")
            .font(.system(size: 22, weight: .semibold))
            .symbolRenderingMode(.hierarchical)
            .foregroundStyle(.white)
            .frame(width: 30, height: 30)
            .padding(7)
            .background(.black.opacity(0.40), in: Circle())
    }

    private func applyControllerSkin(_ skin: VPadSkinDescriptor) {
        if let identity = overlay.runtimePadLayoutIdentity {
            layoutPresets.setSkin(
                skin.id,
                for: identity,
                using: skinLibrary
            )
        }

        let serial = PadLayoutGameIdentity.normalizedSerial(
            overlay.runtimePadLayoutIdentity?.serial ?? session.gameplayPadSerial
        )
        if !serial.isEmpty {
            layoutPresets.setAutomaticSkin(
                skin.id,
                forSerial: serial,
                using: skinLibrary
            )
        } else {
            // BIOS and serial-less ELF sessions have no per-game key, so keep the Global Default.
            skinLibrary.selectSkin(id: skin.id)
            settings.controller.virtualPadSkin = skin.virtualPadSkin
        }

        // UIKit controls cache their artwork and hit masks, so rebuild the pad now.
        padRebuildToken &+= 1
    }

    private func enterGameplaySystemChromeMode() {
        previousHideHomeIndicator = appState.hideHomeIndicator
        previousHideStatusBar = appState.hideStatusBar
        appState.hideHomeIndicator = true
        UIApplication.shared.isIdleTimerDisabled = true
    }

    private func leaveGameplaySystemChromeMode() {
        if case .menu = appState.currentScreen {
            appState.hideHomeIndicator = false
            appState.hideStatusBar = settings.appearance.hideMenuStatusBar
        } else {
            appState.hideHomeIndicator = previousHideHomeIndicator
            appState.hideStatusBar = previousHideStatusBar
        }
        UIApplication.shared.isIdleTimerDisabled = false
    }

    /// Keeps the SDL window, the status bar policy and the toggle in step, so Full Screen applies at once.
    private func applyFullscreenState(_ enabled: Bool) {
        // SDL's call can change system chrome itself, so it waits while the card zooms.
        if !enabled || session.gameplayLaunchTransition == nil {
            ARMSX2Bridge.setFullScreen(enabled)
        }
        updateGameplayStatusBar(forFullscreen: enabled)
    }

    private func applyInitialFullscreenPreference() {
        menuButtonHidden = settings.controller.hideMenuButton
        // Reconciled on every game entry, so a changed setting applies on the next boot.
        let desired = settings.controller.autoFullscreen
        if fullScreen != desired {
            fullScreen = desired
        }
        applyFullscreenState(desired)
    }

    private func syncFullscreenStateFromWindow() {
        let sdlFullscreen = ARMSX2Bridge.isSDLFullscreen()
        if fullScreen != sdlFullscreen {
            fullScreen = sdlFullscreen
        }
        updateGameplayStatusBar(forFullscreen: sdlFullscreen)
    }

    private func updateGameplayStatusBar(forFullscreen isFullscreen: Bool) {
        let shouldHide = session.gameplayLaunchTransition == nil
            ? settings.appearance.hideGameplayStatusBar && isFullscreen
            : settings.appearance.hideMenuStatusBar
        if appState.hideStatusBar != shouldHide {
            appState.hideStatusBar = shouldHide
        }
    }

    private func revealMenuButtonBriefly() {
        guard menuButtonHidden else { return }
        menuRevealTask?.cancel()
        withAnimation(.easeOut(duration: 0.18)) { menuButtonRevealed = true }
        menuRevealTask = Task { @MainActor in
            try? await Task.sleep(for: .seconds(4))
            guard !Task.isCancelled else { return }
            withAnimation(.easeIn(duration: 0.18)) { menuButtonRevealed = false }
        }
    }

    private func cancelMenuButtonReveal() {
        menuRevealTask?.cancel()
        menuRevealTask = nil
        menuButtonRevealed = false
    }

    private func updateRuntimeControllerMenuOwnership() {
        controllerInput?.setMenuActive(overlay.overlayRoute != .hidden || overlay.continueOfferOpen)
    }

    /// The game waits for the answer, and Emulation-Only Mode with it.
    private func offerToContinue() {
        let asks = !settings.automaticLoadLastSaveState && !ARMSX2Bridge.isRetroAchievementsHardcoreActive()
        // Automatic loading is done once the game runs.
        guard session.continueOfferPending, asks ? ARMSX2Bridge.hasValidSaveStateGame() : ARMSX2Bridge.isVMRunning() else { return }
        session.continueOfferPending = false
        guard asks else {
            if !ARMSX2Bridge.saveStateLoadedSinceBoot() { session.startFirstDisc() }
            return
        }
        overlay.continueOfferOpen = true
        updateRuntimeControllerMenuOwnership()
        Task { @MainActor in
            let rows = SaveStateSlot.rows(from: await SaveStateFile.current()) { _ in nil }
            let latest = SaveStateSlot.latest(in: rows)
            if session.continuesAtOnce, let newest = rows.first(where: { $0.slot == latest }) { return continueFrom(newest) }
            guard latest == SaveStateSlot.autoSlot,
                  let auto = rows.first(where: { $0.kind == .auto }), let savedAt = auto.modifiedDate else {
                closeContinueOffer()
                return session.startFirstDisc()
            }
            ControllerPrompt.shared.ask(
                settings.localized("Continue where you left off?"),
                message: "\(auto.title(settings)) · \(SaveStateFormat.savedAt(savedAt, settings: settings))",
                actions: [
                    .init(title: settings.localized("Continue")) { continueFrom(auto) },
                    .init(title: settings.localized("Start from the beginning"), isCancel: true) {
                        overlay.overlayRoute = .hidden
                        closeContinueOffer()
                        session.startFirstDisc()
                    },
                ],
                stacked: true
            )
        }
    }

    private func continueFrom(_ state: SaveStateSlot) {
        overlay.overlayRoute = .hidden
        session.autoProgressiveScanTask?.cancel()
        ARMSX2Bridge.loadState(
            fromSlot: state.slot, expectedModified: state.modifiedDate, keepingUndo: false
        ) { success, _, problem in
            Task { @MainActor in
                if success {
                    SaveStateAutoSave.shared.restart()
                } else {
                    feedback.presentImportantStatusMessage(
                        String(format: settings.localized("Could not load %@."), state.title(settings))
                            + (problem.map { " " + settings.localized($0) } ?? "")
                    )
                    // The next Auto-save replaces the older one, which may still be fine.
                    if appState.currentScreen == .playing { overlay.overlayRoute = .pausedPresenting(.saveStates) }
                }
                closeContinueOffer()
            }
        }
    }

    private func closeContinueOffer() {
        overlay.continueOfferOpen = false
        // The game can be stopped while its state is still loading.
        if appState.currentScreen == .playing { updateRuntimeControllerMenuOwnership() }
    }

    private func refreshRuntimeMenuState() {
        let vmRunning = ARMSX2Bridge.isVMRunning()
        let runtimeSettings = vmRunning
            ? ARMSX2Bridge.gameSettingsForCurrentGame()
            : nil
        let identity = runtimePadLayoutIdentity(from: runtimeSettings)
        // Some titles report their settings serial before save states are ready.
        let gameReady = identity != nil || ARMSX2Bridge.hasValidSaveStateGame()
        let noJITActive = ARMSX2Bridge.isNoJITFallbackActive()
        if vmMenuAvailable != vmRunning {
            vmMenuAvailable = vmRunning
        }
        if gameMenuAvailable != gameReady {
            gameMenuAvailable = gameReady
        }
        if noJITFallbackActive != noJITActive {
            noJITFallbackActive = noJITActive
        }
        if let identity {
            AutomaticCustomSkinManager.shared.materializeAcceptedAssignment(
                for: identity
            )
        }
        if overlay.runtimePadLayoutIdentity != identity {
            overlay.runtimePadLayoutIdentity = identity
        }
    }

    private func refreshExternalControllerConnectionState() {
        let connected = !GCController.controllers().isEmpty
        if externalControllerConnected != connected {
            externalControllerConnected = connected
        }
        overlay.updateIdleTimer()
    }

    /// The editor's only dismissal path. An onDisappear could land after Resume and leave a touch-eating overlay.
    private func finishRuntimePadLayoutEditing() {
        guard overlay.overlayRoute == .pausedPresenting(.padLayout) else { return }
        touchActionSession.reset()
        EmulatorBridge.shared.resetVirtualPadInput()
        padRebuildToken &+= 1
        overlay.overlayRoute = .paused
    }

    /// Over gameplay the toast sits at the top; inside Save States, at the bottom of the panel.
    @ViewBuilder
    private var topOverlay: some View {
        saveStateUndoOverlay
        if overlay.macroSession.isActive { PadMacroSessionPanel(session: overlay.macroSession) }
    }

    @ViewBuilder
    private var saveStateUndoOverlay: some View {
        // Not a Group: an empty one never runs the Auto-save clock below.
        ZStack {
            if saveStateUndo.item != nil, !overlay.macroSession.isActive, overlay.overlayRoute != .pausedPresenting(.saveStates) {
                SaveStateUndoToast(
                    undo: saveStateUndo,
                    settings: settings,
                    hint: externalControllerConnected
                        ? ControllerHintLine(parts: [.init(settings.controller.controllerMacroUndoSaveState, settings.localized("Undo"))])
                        : nil,
                    onUndo: shortcuts.undoSaveStateAction
                )
                .padding(.horizontal, 16)
                .padding(.top, 14)
                .transition(.move(edge: .top).combined(with: .opacity))
            }
        }
        .onChange(of: saveStateUndo.item?.id) { _, id in
            controllerInput?.saveStateUndoPending = id != nil
        }
        .onChange(of: controllerInput?.saveStateUndoRequest) { _, _ in
            shortcuts.undoSaveStateAction()
        }
        .task(id: session.emulationSessionID) {
            // Only play counts: not the pause card, the live preview, or time in the library.
            await SaveStateAutoSave.shared.runClock {
                overlay.overlayRoute == .hidden && !overlay.runtimeOverlayPauseActive && appState.currentScreen == .playing
            } onTick: {
                noteDeviceSlowdown()
            }
        }
    }

    /// Says once per game that the device, not the emulator, is what slows it down.
    private func noteDeviceSlowdown() {
        // Emulation-Only Mode clears the banner when it starts, a few seconds into the game.
        guard !settings.emulationOnlyModeEnabled || session.isEmulationOnlyMode,
              !session.deviceSlowdownNoted, !overlay.macroSession.isActive, feedback.statusBanner.content == nil else { return }
        let device = ProcessInfo.processInfo
        let message: String
        if device.isLowPowerModeEnabled {
            message = "Low Power Mode is on, so games can run slower. Turn it off in Settings > Battery."
        } else if device.thermalState == .serious || device.thermalState == .critical {
            message = "Your device is hot, so games can run slower. Take a short break or remove its case."
        } else {
            return
        }
        session.deviceSlowdownNoted = true
        feedback.presentImportantStatusMessage(settings.localized(message))
    }

    private var effectiveVirtualPadVisible: Bool {
        if session.isEmulationOnlyMode {
            return session.emulationOnlyPresentation.showsVirtualControls
        }
        return session.userVirtualPadVisible &&
            (!settings.controller.autoHideVirtualPadWhenControllerConnected || !externalControllerConnected) &&
            overlay.overlayRoute != .pausedPresenting(.padLayout)
    }

    private var effectivePadLayoutSnapshot: PadLayoutSnapshot? {
        layoutPresets.effectiveSnapshot(
            for: overlay.runtimePadLayoutIdentity ?? session.gameplayPadIdentity,
            fallbackSerial: session.gameplayPadSerial
        )
    }

    private var activePadLayoutDisplayName: String {
        if let preset = layoutPresets.effectivePreset(
            for: overlay.runtimePadLayoutIdentity ?? session.gameplayPadIdentity,
            fallbackSerial: session.gameplayPadSerial
        ) {
            return preset.title
        }
        return settings.localized("Current Layout")
    }

    private var effectivePadSkinDescriptor: VPadSkinDescriptor {
        layoutPresets.effectiveSkinDescriptor(
            for: overlay.runtimePadLayoutIdentity ?? session.gameplayPadIdentity,
            fallbackSerial: session.gameplayPadSerial,
            using: skinLibrary
        )
    }

    private var runtimePadLayoutEditorContext: PadLayoutEditorContext {
        PadLayoutEditorContext.forGame(
            overlay.runtimePadLayoutIdentity ?? session.gameplayPadIdentity,
            fallbackSerial: session.gameplayPadSerial,
            store: layoutPresets,
            skinDescriptor: effectivePadSkinDescriptor
        )
    }

    private func runtimePadLayoutIdentity(
        from info: [ARMSX2PerGameKey: Any]?
    ) -> PadLayoutGameIdentity? {
        guard let info else { return nil }
        return PadLayoutGameIdentity(
            serial: info[.serial] as? String,
            crc: info[.crc] as? String
        )
    }

    private var virtualPadHiddenByController: Bool {
        session.userVirtualPadVisible && settings.controller.autoHideVirtualPadWhenControllerConnected && externalControllerConnected
    }
}
