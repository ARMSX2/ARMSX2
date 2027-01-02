// EmulationOnlyGameView.swift — Emulation-Only Mode gameplay and the layout helpers it shares
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit

extension View {
    func gameplayLaunchChrome(visible: Bool) -> some View {
#if ARMSX2_PS2_MODE
        let visible = visible && !PS2Mode.shared.isOverGame
#endif
        return opacity(visible ? 1 : 0)
            .allowsHitTesting(visible)
            .accessibilityHidden(!visible)
            .animation(.easeOut(duration: 0.30), value: visible)
    }
}

/// A layout ready to draw in its area.
struct PadPlacement {
    var layout: PadLayoutSnapshot
    /// Set where the pad is sized for its area, so stick badges and touch areas follow.
    var scale: CGFloat?
    /// The extra buttons that had no place of their own before the Duo's fit.
    var unplaced: Set<String> = []

    /// The buttons in a deck of `size`. With `v2` they are a full skin's, whose canvas starts `deckTop` higher.
    @MainActor
    func frames(size: CGSize, landscape: Bool, stickScale: Float, v2: SkinManifestRuntimeLayout?, deckTop: CGFloat) -> [CGRect] {
        guard let v2 else {
            return layout.controlGeometries(size: size, landscape: landscape, analogStickScale: CGFloat(SettingsStore.clampedAnalogStickScale(stickScale)))
                .map(\.visibleFrame)
        }
        let canvas = CGSize(width: size.width, height: size.height + deckTop)
        let fixed = v2.fixedAreas(canvasSize: canvas, deckTop: deckTop, fitsDeck: scale != nil && !landscape)
        let extras = layout.placingExtras(size: size, landscape: landscape, around: fixed, unplaced: unplaced)
            .controlGeometries(size: size, landscape: landscape, analogStickScale: 1).filter { PadLayoutStore.isExtra($0.id) }
        return fixed.controls + extras.map(\.visibleFrame)
    }
}

/// The portrait game height and the pad in the deck below, which the Duo fits any layout to.
/// The game gives up height so that a fitted or built-in pad keeps `PadPortraitFit.outerMinimumScale`.
@MainActor
func portraitGameSplit(
    width: CGFloat,
    deckHeight: CGFloat,
    bottomInset: CGFloat,
    fold: CGRect?,
    layout: PadLayoutSnapshot?,
    skin: VPadSkinDescriptor?,
    analogStickScale: Float
) -> (gameHeight: CGFloat, pad: PadPlacement?, fit: PadPortraitFit?) {
    let barBase = bottomInset - GameplayControllerShortcutHelpOverlay.homeIndicatorSink(bottomInset)
    let stickScale = CGFloat(SettingsStore.clampedAnalogStickScale(analogStickScale))
    let isBuiltIn = layout?.isDefault(landscape: false) == true && !ControllerAsset.placesButtons(skin, isLandscape: false)
    func reference(_ layout: PadLayoutSnapshot, deckWidth: CGFloat) -> PadLayoutSnapshot {
        isBuiltIn ? layout.filled(PadDefaultLayout.reference(deckWidth: deckWidth, stickScale: stickScale), landscape: false) : layout
    }
    let envelope = AppState.shared.hingePresent
        ? layout.map { reference($0, deckWidth: PadPortraitFit.referenceDeckWidth).portraitEnvelope(analogStickScale: stickScale) } : nil
    let padFloor = envelope.map { $0.height * PadPortraitFit.outerMinimumScale + PadPortraitFit.topGap + barBase }
        ?? (isBuiltIn ? PadDefaultLayout.minimumDeckHeight(bottom: bottomInset) : -.infinity)
    let gameHeight = fold?.minY ?? min(width * 3 / 4, deckHeight * 0.6, max(0, deckHeight - padFloor))
    let deck = CGSize(width: width, height: deckHeight - gameHeight - (fold?.height ?? 0))
    guard let layout else { return (gameHeight, nil, nil) }
    guard let envelope else {
        guard isBuiltIn else { return (gameHeight, PadPlacement(layout: layout), nil) }
        let pad = PadDefaultLayout(size: deck, bottom: bottomInset, landscape: false, stickScale: stickScale)
        return (gameHeight, PadPlacement(layout: layout.filled(pad.positions, landscape: false), scale: pad.scale), nil)
    }
    let fit = PadPortraitFit(envelope: envelope, deck: deck, barBase: barBase)
    let stored = reference(layout, deckWidth: width / (fit?.scale ?? 1))
    let fitted = fit.map { stored.fittedToPortraitDeck($0, size: deck, analogStickScale: stickScale) } ?? stored
    return (gameHeight, PadPlacement(layout: fitted, scale: fit?.scale ?? 1, unplaced: stored.unplacedExtras(landscape: false)), fit)
}

/// The pad over a landscape window, which the Duo's inner screen plays from its book layout.
@MainActor
func landscapePad(
    _ geo: GeometryProxy,
    screen: CGSize,
    layout: PadLayoutSnapshot,
    skin: VPadSkinDescriptor?,
    analogStickScale: Float
) -> PadPlacement {
    let layout = PadEditorSlot.forWindow(screen) == .book ? layout.inBook() : layout
    guard layout.isDefault(landscape: true), !ControllerAsset.placesButtons(skin, isLandscape: true) else { return PadPlacement(layout: layout) }
    let insets = landscapePadInsets(geo, screen: screen)
    let pad = PadDefaultLayout(
        size: CGSize(width: screen.width - insets.leading - insets.trailing, height: screen.height),
        side: landscapePadSide(geo, screen: screen),
        landscape: true,
        stickScale: CGFloat(SettingsStore.clampedAnalogStickScale(analogStickScale))
    )
    return PadPlacement(layout: layout.filled(pad.positions, landscape: true), scale: pad.scale)
}

/// The safe area at the sides that still reaches into the landscape pad.
@MainActor
func landscapePadSide(_ geo: GeometryProxy, screen: CGSize) -> CGFloat {
    PadEditorSlot.forWindow(screen) == .book ? 0 : max(geo.safeAreaInsets.leading, geo.safeAreaInsets.trailing)
}

/// The Duo's inner screen keeps the landscape pad and menu button inside the safe area.
@MainActor
func landscapePadInsets(_ geo: GeometryProxy, screen: CGSize) -> EdgeInsets {
    AppState.shared.hingePresent && usesLargeLayout(windowSize: screen)
        ? EdgeInsets(top: 0, leading: geo.safeAreaInsets.leading, bottom: 0, trailing: geo.safeAreaInsets.trailing)
        : EdgeInsets()
}

/// Gameplay presentation used after Emulation-Only Mode finishes startup cleanup.
/// With every release switch enabled, this keeps only the existing Metal surface.
struct EmulationOnlyGameView: View {
    @State private var appState = AppState.shared
    @State private var session = GameSession.shared
    @State private var settings = SettingsStore.shared
    @State private var dynamicSettings = SettingsStore.shared.dynamicThumbsticks
    @State private var touchActionSession = VirtualPadTouchActionSession()

    var body: some View {
        presentation
            .task { await SaveStateAutoSave.shared.runClock { true } }
            .onReceive(NotificationCenter.default.publisher(for: UIApplication.willResignActiveNotification)) { _ in
                SaveStateAutoSave.shared.appLeaves { ARMSX2Bridge.setVMPaused(true) }
            }
            // No pause menu here, so the game goes on by itself.
            .onReceive(NotificationCenter.default.publisher(for: UIApplication.didBecomeActiveNotification)) { _ in
                SaveStateAutoSave.shared.appReturns()
                ARMSX2Bridge.setVMPaused(false)
            }
    }

    @ViewBuilder
    private var presentation: some View {
        if session.emulationOnlyPresentation == .minimal {
            PhoneGameSurface()
                .ignoresSafeArea()
                .accessibilityElement(children: .ignore)
                .accessibilityLabel(Text("Game display"))
                .accessibilityAddTraits(.isImage)
                .persistentSystemOverlays(
                    settings.appearance.hideGameplayStatusBar ? .hidden : .automatic
                )
                .onAppear(perform: preparePresentation)
                .onDisappear(perform: releasePresentation)
        } else {
            retainedGameplayView
                .persistentSystemOverlays(
                    settings.appearance.hideGameplayStatusBar ? .hidden : .automatic
                )
                .onAppear(perform: preparePresentation)
                .onDisappear(perform: releasePresentation)
        }
    }

    private var retainedGameplayView: some View {
        GeometryReader { geometry in
            // The window.
            let screen = CGSize(
                width: geometry.size.width + geometry.safeAreaInsets.leading + geometry.safeAreaInsets.trailing,
                height: geometry.size.height + geometry.safeAreaInsets.top + geometry.safeAreaInsets.bottom
            )
            let isLandscape = screen.width > screen.height

            Group {
                if session.emulationOnlyPresentation.showsVirtualControls && !isLandscape {
                    let deckHeight = screen.height - geometry.safeAreaInsets.top
                    let fold = geometry.activeFold(book: false)
                    let (gameHeight, pad, _) = portraitGameSplit(
                        width: geometry.size.width,
                        deckHeight: deckHeight,
                        bottomInset: geometry.safeAreaInsets.bottom,
                        fold: fold,
                        layout: padLayout,
                        skin: session.emulationOnlyPresentation.padSkinDescriptor,
                        analogStickScale: settings.controller.analogStickScale
                    )
                    let activeV2 = activeV2Layout(isLandscape: false, screen: screen)
                    let portraitCanvasSize = CGSize(width: geometry.size.width, height: deckHeight)
                    let screenRect = pad != nil ? activeV2?.resolvedScreenRect(in: portraitCanvasSize, fitsDeck: false) : nil

                    Group {
                        if let screenRect, let pad {
                            ZStack {
                                Color.black
                                accessibleMetalSurface
                                    .overlay { dynamicCrosshairOverlay }
                                    .frame(width: screenRect.width, height: screenRect.height)
                                    .clipped()
                                    .position(x: screenRect.midX, y: screenRect.midY)
                                retainedVirtualControls(pad, isLandscape: false, screen: screen, preloadedV2Layout: activeV2, deckTop: gameHeight, topInset: geometry.safeAreaInsets.top)
                                    .frame(width: geometry.size.width, height: deckHeight)
                            }
                            .frame(width: geometry.size.width, height: deckHeight)
                        } else {
                            VStack(spacing: 0) {
                                accessibleMetalSurface
                                    .frame(height: gameHeight)
                                    .clipped()
                                    .overlay { dynamicCrosshairOverlay }
                                if let fold {
                                    Color.black.frame(height: fold.height)
                                }

                                ZStack {
                                    Color.black
                                    if let pad { retainedVirtualControls(pad, isLandscape: false, screen: screen, preloadedV2Layout: activeV2) }
                                }
                                .frame(maxWidth: .infinity, maxHeight: .infinity)
                            }
                        }
                    }
                    .ignoresSafeArea(.container, edges: .bottom)
                    // Same top safe-area strip as the full game screen, same reason.
                    .background(Color.black.ignoresSafeArea())
                } else {
                    let padInsets = landscapePadInsets(geometry, screen: screen)
                    let pad = session.emulationOnlyPresentation.showsVirtualControls ? landscapePad(
                        geometry,
                        screen: screen,
                        layout: padLayout,
                        skin: session.emulationOnlyPresentation.padSkinDescriptor,
                        analogStickScale: settings.controller.analogStickScale
                    ) : nil
                    let canvasSize = CGSize(width: max(0, screen.width - padInsets.leading - padInsets.trailing), height: screen.height)
                    let activeV2 = activeV2Layout(isLandscape: true, screen: screen)
                    let screenRect = pad != nil ? activeV2?.resolvedScreenRect(in: canvasSize, fitsDeck: false) : nil

                    ZStack {
                        if let screenRect, let pad {
                            Color.black
                            ZStack {
                                accessibleMetalSurface
                                    .overlay { dynamicCrosshairOverlay }
                                    .frame(width: screenRect.width, height: screenRect.height)
                                    .clipped()
                                    .position(x: screenRect.midX, y: screenRect.midY)
                                retainedVirtualControls(pad, isLandscape: true, screen: screen, preloadedV2Layout: activeV2)
                            }
                            .frame(width: canvasSize.width, height: canvasSize.height)
                            .padding(padInsets)
                        } else {
                            accessibleMetalSurface
                            if let pad {
                                retainedVirtualControls(pad, isLandscape: true, screen: screen, preloadedV2Layout: activeV2)
                                    .padding(padInsets)
                            }
                            dynamicCrosshairOverlay
                        }
                    }
                    .ignoresSafeArea()
                }
            }
        }
        .ignoresSafeArea(.keyboard)
    }

    private var accessibleMetalSurface: some View {
        PhoneGameSurface()
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(Text("Game display"))
            .accessibilityAddTraits(.isImage)
    }

    private var padLayout: PadLayoutSnapshot {
        session.emulationOnlyPresentation.padLayoutSnapshot ?? PadLayoutStore.shared.snapshot()
    }

    private func activeV2Layout(isLandscape: Bool, screen: CGSize) -> SkinManifestRuntimeLayout? {
        session.emulationOnlyPresentation.padSkinDescriptor.flatMap {
            SkinManifestRuntimeLayout.cached(
                for: $0,
                isLandscape: isLandscape,
                device: .current(largeLayout: usesLargeLayout(windowSize: screen)),
                screenClass: SkinManifestRuntimeLayout.currentScreenClass()
            )
        }
    }

    private func retainedVirtualControls(_ pad: PadPlacement, isLandscape: Bool, screen: CGSize, preloadedV2Layout: SkinManifestRuntimeLayout?, deckTop: CGFloat = 0, topInset: CGFloat = 0) -> some View {
        VirtualControllerView(
            isLandscape: isLandscape,
            layoutSnapshot: pad.layout,
            skinDescriptor: session.emulationOnlyPresentation.padSkinDescriptor,
            touchActionSession: touchActionSession,
            largeLayout: usesLargeLayout(windowSize: screen),
            fitScale: pad.scale,
            unplacedExtras: pad.unplaced,
            onPauseMenu: nil,
            preloadedV2Layout: preloadedV2Layout,
            usesParentV2Layout: true,
            deckTop: deckTop,
            topInset: topInset
        )
        .gameplayLaunchChrome(visible: session.gameplayLaunchControlsVisible)
    }

    private var dynamicCrosshairOverlay: some View {
        DynamicAimCrosshairOverlay(
            settings: dynamicSettings,
            leftRuntime: touchActionSession.left.crosshairState,
            rightRuntime: touchActionSession.right.crosshairState
        )
        .gameplayLaunchChrome(visible: session.gameplayLaunchControlsVisible)
    }

    private func preparePresentation() {
        appState.hideStatusBar = settings.appearance.hideGameplayStatusBar
        appState.hideHomeIndicator = true
        UIApplication.shared.isIdleTimerDisabled = true

        // GameScreenView's onDisappear can run later in the same SwiftUI update.
        // Reassert the retained presentation state after that teardown completes.
        DispatchQueue.main.async {
            guard session.isEmulationOnlyMode else { return }
            appState.hideStatusBar = settings.appearance.hideGameplayStatusBar
            appState.hideHomeIndicator = true
            UIApplication.shared.isIdleTimerDisabled = true
        }
    }

    private func releasePresentation() {
        if case .menu = appState.currentScreen {
            appState.applyMenuStatusBar()
            appState.hideHomeIndicator = false
        }
        UIApplication.shared.isIdleTimerDisabled = false
    }
}
