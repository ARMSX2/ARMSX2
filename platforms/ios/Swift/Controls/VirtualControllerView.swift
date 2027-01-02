// VirtualControllerView.swift — PS2 DualShock2 virtual controller
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit

// Posted when a dynamic input zone classifies a touch as a tap, so the game
// screen can reveal a hidden menu button the zones would otherwise swallow.
let gameplaySurfaceTapNotification = Notification.Name("ARMSX2iOSGameplaySurfaceTap")

struct VirtualControllerView: View {
    @State private var settings = SettingsStore.shared
    @State private var dynamicSettings = SettingsStore.shared.dynamicThumbsticks
    @State private var skinLibrary = VPadSkinLibraryStore.shared
    @State private var swipeInput = SwipeCameraInputDriver()
    @State private var gyroscopeInput = VirtualPadGyroscopeController()
    @State private var ownedTouchActionSession = VirtualPadTouchActionSession()
    @State private var inputSessionGeneration = 0
    var isLandscape: Bool = false
    let layoutSnapshot: PadLayoutSnapshot
    var skinDescriptor: VPadSkinDescriptor? = nil
    var touchActionSession: VirtualPadTouchActionSession? = nil
    var largeLayout = false
    /// The scale of a layout sized for its area, which keeps skins and touch areas inside a portrait deck.
    /// Sticks get it through their layout scale, the L3/R3 badge from here.
    var fitScale: CGFloat? = nil
    var unplacedExtras: Set<String> = []
    /// Runs a shortcut button. Nil leaves those buttons out.
    var onShortcut: ((PadShortcut) -> Void)? = nil
    var onPauseMenu: (() -> Void)? = nil
    var preloadedV2Layout: SkinManifestRuntimeLayout? = nil
    var usesParentV2Layout: Bool = false
    /// Where the deck starts when a skin also covers the game above it. Extra buttons keep to the deck.
    var deckTop: CGFloat = 0
    /// The bar around the camera above a skin that covers the game, for the skin's background.
    var topInset: CGFloat = 0

    private var activeTouchActionSession: VirtualPadTouchActionSession {
        touchActionSession ?? ownedTouchActionSession
    }

    private var analogStickScale: CGFloat {
        CGFloat(SettingsStore.clampedAnalogStickScale(settings.controller.analogStickScale))
    }

    private var effectiveSkinDescriptor: VPadSkinDescriptor {
        skinDescriptor ?? skinLibrary.selectedDescriptor
    }

    // MARK: - Manifest v2 runtime rendering

    private var v2AssetsDirectory: URL? {
        let descriptor = effectiveSkinDescriptor
        guard descriptor.manifestVersion == 2 else { return nil }
        return skinLibrary.assetsDirectory(for: descriptor)
    }

    private var resolvedV2Layout: SkinManifestRuntimeLayout? {
        if usesParentV2Layout {
            return preloadedV2Layout
        }
        return SkinManifestRuntimeLayout.cached(
            for: effectiveSkinDescriptor,
            isLandscape: isLandscape,
            device: .current(largeLayout: largeLayout),
            screenClass: SkinManifestRuntimeLayout.currentScreenClass(),
            skinLibrary: skinLibrary
        )
    }

    private func v2ControllerOverlay(layout: SkinManifestRuntimeLayout, assetsDirectory: URL, descriptor: VPadSkinDescriptor, w: CGFloat, h: CGFloat) -> some View {
        SkinManifestControllerOverlay(
            layout: layout,
            assetsDirectory: assetsDirectory,
            descriptor: descriptor,
            w: w,
            h: h,
            topInset: topInset,
            fitScale: fitScale,
            isLandscape: isLandscape,
            legacyThumbsticks: dynamicSettings.legacyThumbsticks,
            swipeCamera: dynamicSettings.swipeCamera,
            inputSessionGeneration: inputSessionGeneration,
            onPauseMenu: onPauseMenu,
            inputZones: dynamicInputZones(w: w, h: h, usesLayoutZones: false)
        )
    }

    var body: some View {
        GeometryReader { geo in
            let descriptor = effectiveSkinDescriptor
            let skin = descriptor.virtualPadSkin
            let usesFullSkin = ControllerAsset.gameplayFullSkinImage(descriptor: descriptor, isLandscape: isLandscape) != nil
            let v2Assets = v2AssetsDirectory
            let activeV2 = resolvedV2Layout

            ZStack {
                if isLandscape {
                    Group {
                        if let v2 = activeV2, let assets = v2Assets {
                            v2ControllerOverlay(layout: v2, assetsDirectory: assets, descriptor: descriptor, w: geo.size.width, h: geo.size.height)
                        } else {
                            landscapeLayout(w: geo.size.width, h: geo.size.height)
                        }
                    }
                    .environment(\.padOpacity, Double(settings.controller.padOpacity))
                    .environment(\.padSkin, skin)
                    .environment(\.padSkinDescriptor, descriptor)
                    .environment(\.padUsesFullSkin, usesFullSkin)
                } else {
                    Group {
                        if let v2 = activeV2, let assets = v2Assets {
                            v2ControllerOverlay(layout: v2, assetsDirectory: assets, descriptor: descriptor, w: geo.size.width, h: geo.size.height)
                        } else {
                            portraitLayout(w: geo.size.width, h: geo.size.height)
                        }
                    }
                    .environment(\.padOpacity, Double(settings.controller.padOpacity))
                    .environment(\.padSkin, skin)
                    .environment(\.padSkinDescriptor, descriptor)
                    .environment(\.padUsesFullSkin, usesFullSkin)
                }
                let deck = CGSize(width: geo.size.width, height: geo.size.height - deckTop)
                let fixed = activeV2?.fixedAreas(canvasSize: geo.size, deckTop: deckTop, fitsDeck: fitScale != nil && !isLandscape)
                let placed = fixed.map { layoutSnapshot.placingExtras(size: deck, landscape: isLandscape, around: $0, unplaced: unplacedExtras) } ?? layoutSnapshot
                Group {
                    if let onShortcut {
                        ForEach(PadShortcut.allCases.filter { isVisible($0.id) }) { shortcut in
                            let p = placed.position(for: shortcut.id, landscape: isLandscape)
                            PadShortcutButton(shortcut: shortcut, position: p, run: onShortcut)
                                .position(x: p.x * deck.width, y: deckTop + p.y * deck.height)
                        }
                    }
                    ForEach(layoutSnapshot.customButtons.filter { isVisible($0.id) }) { button in
                        let p = placed.position(for: button.id, landscape: isLandscape)
                        PadCustomButtonView(button: button, position: p)
                            .position(x: p.x * deck.width, y: deckTop + p.y * deck.height)
                    }
                }
                .environment(\.padOpacity, Double(settings.controller.padOpacity))
                .environment(\.padSkinDescriptor, descriptor)
            }
        }
        // A DualShock does not mirror in Arabic or Kurdish, and layouts and touch areas are in left-to-right points.
        .environment(\.layoutDirection, .leftToRight)
        // Prepare mask images before gameplay input so the first press cannot decode/scan on the hot path.
        .onAppear {
            ARMSX2VirtualPadMaskImageCache.prewarm(descriptor: effectiveSkinDescriptor)
            activeTouchActionSession.refreshHardcoreAutomaticFireRestriction()
            configureAuxiliaryInputs()
        }
        .onChange(of: skinLibrary.selectedSkinID) { _, _ in
            ARMSX2VirtualPadMaskImageCache.prewarm(descriptor: effectiveSkinDescriptor)
        }
        .onChange(of: skinDescriptor) { _, _ in
            ARMSX2VirtualPadMaskImageCache.prewarm(descriptor: effectiveSkinDescriptor)
        }
        .onChange(of: dynamicSettings.swipeCamera) { _, _ in
            resetDynamicInputs()
            configureAuxiliaryInputs()
        }
        .onChange(of: dynamicSettings.gyroscopeCamera) { _, _ in
            configureAuxiliaryInputs()
        }
        .onChange(of: dynamicSettings.legacyThumbsticks) { _, _ in
            resetDynamicInputs()
        }
        .onChange(of: dynamicSettings.dynamicThumbsticks) { _, _ in
            resetDynamicInputs()
        }
        .onChange(of: dynamicSettings.convertSwipeToDynamicJoystick) { _, _ in
            resetDynamicInputs()
        }
        .onChange(of: dynamicSettings.leftThumbstickActionsEnabled) { _, _ in
            resetDynamicInputs()
        }
        .onChange(of: dynamicSettings.rightThumbstickActionsEnabled) { _, _ in
            resetDynamicInputs()
        }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.willResignActiveNotification)) { _ in
            cancelActiveInputSession()
        }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.didBecomeActiveNotification)) { _ in
            activeTouchActionSession.refreshHardcoreAutomaticFireRestriction()
            configureAuxiliaryInputs()
        }
        .onReceive(
            NotificationCenter.default.publisher(
                for: .ARMSX2RetroAchievementsStateChanged
            )
        ) { _ in
            activeTouchActionSession.refreshHardcoreAutomaticFireRestriction()
        }
        .onDisappear {
            stopAuxiliaryInputs()
        }
        // A fold moves the pad to the other screen and its touches never end.
        .onChange(of: largeLayout) { resetDynamicInputs() }
        .onChange(of: layoutSnapshot) { EmulatorBridge.shared.releaseHeldButtons() }

    }

    private func pos(_ id: String, landscape: Bool) -> PadGroupPosition {
        layoutSnapshot.position(for: id, landscape: landscape)
    }

    private func perButtonPos(_ id: String, landscape: Bool, w: CGFloat, h: CGFloat) -> PadGroupPosition {
        layoutSnapshot.perButtonPosition(for: id, landscape: landscape, areaW: w, areaH: h)
    }

    private func isVisible(_ id: String) -> Bool {
        layoutSnapshot.isControlVisible(id)
    }

    /// A button that stays pressed needs its own taps, so its cluster gives up the shared surface.
    private func sharesTouches(_ cluster: String) -> Bool {
        PadLayoutStore.clusterMembers[cluster]?.allSatisfy { isVisible($0) && !layoutSnapshot.tapToHold.contains($0) } ?? false
    }

    /// The widest circle around `center` that stays below a fitted portrait deck's top edge, which borders the game.
    private func deckCaptureLimit(_ center: CGPoint, landscape: Bool) -> CGFloat? {
        guard fitScale != nil && !landscape else { return nil }
        return 2 * max(0, center.y)
    }

    @ViewBuilder
    private func placedPadButton(
        id: String,
        label: String,
        w: CGFloat,
        h: CGFloat,
        btn: ARMSX2PadButton,
        landscape: Bool,
        areaW: CGFloat,
        areaH: CGFloat,
        perButton: Bool = false
    ) -> some View {
        let p = perButton ? perButtonPos(id, landscape: landscape, w: areaW, h: areaH) : pos(id, landscape: landscape)
        PadBtn(label: label, w: w, h: h, btn: btn, visibleScaleX: p.scaleX, visibleScaleY: p.scaleY, hitScaleX: p.hitScaleX, hitScaleY: p.hitScaleY, holds: layoutSnapshot.tapToHold.contains(id))
            .position(x: p.x * areaW, y: p.y * areaH)
            .opacity(p.opacity)
    }

    /// Each arrow shows on its own key, else the old editor's "dpad" group key. The 8-way surface needs
    /// all four, as the face buttons' combo surface does; otherwise each shown arrow stands alone.
    @ViewBuilder
    private func placedDPad(landscape: Bool, areaW: CGFloat, areaH: CGFloat) -> some View {
        let dpadW = VirtualPadButtonOffset.dpadButtonWidth(isLandscape: landscape)
        if settings.controller.dpadDiagonalsEnabled && sharesTouches("dpad") {
            placedCompositeDPad(landscape: landscape, areaW: areaW, areaH: areaH)
        } else {
            if isVisible("up") {
                placedPadButton(id: "up", label: "▲", w: dpadW, h: dpadW, btn: .up, landscape: landscape, areaW: areaW, areaH: areaH, perButton: true)
            }
            if isVisible("down") {
                placedPadButton(id: "down", label: "▼", w: dpadW, h: dpadW, btn: .down, landscape: landscape, areaW: areaW, areaH: areaH, perButton: true)
            }
            if isVisible("left") {
                placedPadButton(id: "left", label: "◀", w: dpadW, h: dpadW, btn: .left, landscape: landscape, areaW: areaW, areaH: areaH, perButton: true)
            }
            if isVisible("right") {
                placedPadButton(id: "right", label: "▶", w: dpadW, h: dpadW, btn: .right, landscape: landscape, areaW: areaW, areaH: areaH, perButton: true)
            }
        }
    }

    // 8-way D-pad for diagonals. Its capture circle and deadzone come from the four
    // cardinal buttons, so it follows custom layouts, per-orientation sizing and hit scaling.
    private func placedCompositeDPad(landscape: Bool, areaW: CGFloat, areaH: CGFloat) -> some View {
        let entries: [(id: String, button: ARMSX2PadButton, label: String)] = [
            ("up", .up, "▲"), ("down", .down, "▼"), ("left", .left, "◀"), ("right", .right, "▶")
        ]
        let dpadW = VirtualPadButtonOffset.dpadButtonWidth(isLandscape: landscape)

        var faces: [CompositeDPadFaceInfo] = []
        var centers: [CGPoint] = []
        for entry in entries {
            let p = perButtonPos(entry.id, landscape: landscape, w: areaW, h: areaH)
            let center = CGPoint(x: p.x * areaW, y: p.y * areaH)
            centers.append(center)
            faces.append(CompositeDPadFaceInfo(
                button: entry.button,
                label: entry.label,
                center: center,
                baseSize: dpadW,
                visibleScaleX: p.scaleX,
                visibleScaleY: p.scaleY,
                hitScaleX: p.hitScaleX,
                hitScaleY: p.hitScaleY,
                opacity: p.opacity
            ))
        }

        let centroid = CGPoint(
            x: centers.reduce(0, { $0 + $1.x }) / CGFloat(centers.count),
            y: centers.reduce(0, { $0 + $1.y }) / CGFloat(centers.count)
        )
        let distances = centers.map { hypot($0.x - centroid.x, $0.y - centroid.y) }
        let maxTouchHalf = faces.map { PadLayoutMetrics.touchLength(baseLength: dpadW, hitScale: $0.hitScaleX) / 2 }.max() ?? 0
        let captureRadius = (distances.max() ?? 0) + maxTouchHalf
        let nearestDistance = distances.min() ?? captureRadius
        let deadzone = nearestDistance * 0.20

        return CompositeDPadView(
            faces: faces,
            centroid: centroid,
            captureDiameter: min(captureRadius * 2, deckCaptureLimit(centroid, landscape: landscape) ?? .infinity),
            deadzone: deadzone
        )
    }

    // Composite face-button cluster used when face-button combo zones are enabled.
    // Derives its centroid and capture circle from the four action-button positions.
    private func placedCompositeFaceButtons(landscape: Bool, areaW: CGFloat, areaH: CGFloat) -> some View {
        let entries: [(id: String, button: ARMSX2PadButton, sym: String, clr: Color)] = [
            ("triangle", .triangle, "△", .green),
            ("cross", .cross, "✕", .blue),
            ("square", .square, "□", .pink),
            ("circle", .circle, "○", .red)
        ]
        let actionSz = VirtualPadButtonOffset.actionButtonSize

        var faces: [CompositeFaceButtonInfo] = []
        var centers: [CGPoint] = []
        for entry in entries {
            let p = perButtonPos(entry.id, landscape: landscape, w: areaW, h: areaH)
            let center = CGPoint(x: p.x * areaW, y: p.y * areaH)
            centers.append(center)
            faces.append(CompositeFaceButtonInfo(
                button: entry.button,
                symbol: entry.sym,
                color: entry.clr,
                center: center,
                baseSize: actionSz,
                visibleScaleX: p.scaleX,
                visibleScaleY: p.scaleY,
                hitScaleX: p.hitScaleX,
                hitScaleY: p.hitScaleY,
                opacity: p.opacity
            ))
        }

        let centroid = CGPoint(
            x: centers.reduce(0, { $0 + $1.x }) / CGFloat(centers.count),
            y: centers.reduce(0, { $0 + $1.y }) / CGFloat(centers.count)
        )
        let captureRadius = faces.map { face in
            let centerDistance = hypot(face.center.x - centroid.x, face.center.y - centroid.y)
            let halfW = PadLayoutMetrics.touchLength(baseLength: face.baseSize, hitScale: face.hitScaleX) / 2
            let halfH = PadLayoutMetrics.touchLength(baseLength: face.baseSize, hitScale: face.hitScaleY) / 2
            return centerDistance + hypot(halfW, halfH)
        }.max() ?? 0

        return CompositeFaceView(
            faces: faces,
            centroid: centroid,
            captureDiameter: min(captureRadius * 2, deckCaptureLimit(centroid, landscape: landscape) ?? .infinity)
        )
    }

    @ViewBuilder
    private func placedPSButton(
        id: String,
        sym: String,
        clr: Color,
        sz: CGFloat,
        btn: ARMSX2PadButton,
        landscape: Bool,
        areaW: CGFloat,
        areaH: CGFloat
    ) -> some View {
        let p = perButtonPos(id, landscape: landscape, w: areaW, h: areaH)
        PSBtn(sym: sym, clr: clr, sz: sz, btn: btn, visibleScaleX: p.scaleX, visibleScaleY: p.scaleY, hitScaleX: p.hitScaleX, hitScaleY: p.hitScaleY, holds: layoutSnapshot.tapToHold.contains(id))
            .position(x: p.x * areaW, y: p.y * areaH)
            .opacity(p.opacity)
    }

    @ViewBuilder
    private func placedStick(
        id: String,
        isLeft: Bool,
        landscape: Bool,
        areaW: CGFloat,
        areaH: CGFloat
    ) -> some View {
        let p = pos(id, landscape: landscape)
        if (p.floating.map { !$0 } ?? dynamicSettings.legacyThumbsticks) && !(!isLeft && dynamicSettings.swipeCamera) {
            let center = CGPoint(x: p.x * areaW, y: p.y * areaH)
            StickView(
                isLeft: isLeft,
                sizeScale: analogStickScale,
                layoutScale: p.scale,
                captureLimit: deckCaptureLimit(center, landscape: landscape),
                badgeScale: fitScale ?? 1
            )
            .position(center)
            .opacity(p.opacity)
            .id(inputSessionGeneration)
        }
    }

    /// A stick's stored mode wins; an unset stick follows the global Dynamic Thumbsticks setting.
    private func stickFloats(_ isLeft: Bool, landscape: Bool) -> Bool {
        pos(isLeft ? "lstick" : "rstick", landscape: landscape).floating ?? dynamicSettings.dynamicThumbsticks
    }

    private func floatingZone(_ isLeft: Bool, landscape: Bool, w: CGFloat, h: CGFloat) -> CGRect {
        let share = pos(isLeft ? "lstick" : "rstick", landscape: landscape).zone ?? PadLayoutMetrics.defaultZone(isLeft: isLeft)
        return CGRect(x: share.minX * w, y: share.minY * h, width: share.width * w, height: share.height * h)
    }

    // V2 skins keep the global flags and the halves.
    @ViewBuilder
    private func dynamicInputZones(w: CGFloat, h: CGFloat, usesLayoutZones: Bool) -> some View {
        let conversionSettings = dynamicSettings.effectiveSwipeConversionSettings
        let visualRadius = CGFloat(dynamicSettings.thumbstickRadius)
        let rightAreaScale = CGFloat(
            min(max(dynamicSettings.rightThumbstickAreaScale, 1), 5)
        )
        let floats = { (isLeft: Bool) in
            usesLayoutZones ? stickFloats(isLeft, landscape: isLandscape) : dynamicSettings.dynamicThumbsticks
        }
        let zone = { (isLeft: Bool) in
            usesLayoutZones
                ? floatingZone(isLeft, landscape: isLandscape, w: w, h: h)
                : CGRect(x: isLeft ? 0 : w / 2, y: 0, width: w / 2, height: h)
        }
        let leftZone = zone(true), rightZone = zone(false)
        Group {
            if floats(true) && isVisible("lstick") {
                floatingStick(isLeft: true, zone: leftZone, w: w, h: h, usesLayout: usesLayoutZones)
            }

            if dynamicSettings.swipeCamera && isVisible("rstick") {
                VirtualPadCameraSwipeView(
                    maximumTapDuration: dynamicSettings.tapMaximumDuration,
                    tapTravelTolerance: CGFloat(dynamicSettings.tapTravelTolerance),
                    convertsToDynamicJoystick: dynamicSettings.convertSwipeToDynamicJoystick,
                    thumbstickRadius: visualRadius,
                    maximumThumbstickRadius: visualRadius * rightAreaScale,
                    thumbstickDeadZone: CGFloat(dynamicSettings.deadZone),
                    convertIntoDynamicThumbstickThreshold: CGFloat(
                        conversionSettings.dynamicThumbstick
                    ),
                    pullingBackDistance: CGFloat(conversionSettings.pullingBack),
                    thumbstickOpacity: dynamicSettings.thumbstickOpacity,
                    baseOpacity: dynamicSettings.baseOpacity,
                    trailOpacity: dynamicSettings.trailOpacity,
                    hapticsEnabled: dynamicSettings.activationHaptics,
                    onDelta: {
                        swipeInput.add(delta: $0, isAiming: activeTouchActionSession.right.isAiming)
                    },
                    onDynamicJoystick: {
                        swipeInput.setDynamicJoystick($0)
                    },
                    onBegan: {
                        if dynamicSettings.dynamicCrosshairEnabled &&
                            dynamicSettings.showCrosshairWhileHoldingSwipe {
                            activeTouchActionSession.right.crosshairState
                                .swipeInteractionBegan()
                        }
                        if dynamicSettings.rightThumbstickActionsEnabled {
                            activeTouchActionSession.right.interactionBegan()
                        }
                    },
                    onActivity: {
                        if dynamicSettings.rightThumbstickActionsEnabled {
                            activeTouchActionSession.right.interactionActivity()
                        }
                    },
                    onTap: {
                        NotificationCenter.default.post(name: gameplaySurfaceTapNotification, object: nil)
                        if dynamicSettings.rightThumbstickActionsEnabled {
                            activeTouchActionSession.right.interactionTapped()
                        }
                    },
                    onReleased: {
                        if let button = dynamicSettings.swipeReleaseActionButton {
                            pulseVirtualPadActionButton(
                                button,
                                source: "cameraSwipe.release"
                            )
                        }
                    },
                    onEnded: {
                        activeTouchActionSession.right.crosshairState
                            .swipeInteractionEnded(
                                hideDelay: dynamicSettings.swipeCrosshairHideDelay
                            )
                        if dynamicSettings.rightThumbstickActionsEnabled {
                            activeTouchActionSession.right.interactionEnded()
                        }
                    }
                )
                .frame(width: rightZone.width, height: rightZone.height)
                .position(x: rightZone.midX, y: rightZone.midY)
                .opacity(usesLayoutZones ? pos("rstick", landscape: isLandscape).opacity : 1)
            } else if floats(false) && isVisible("rstick") {
                floatingStick(isLeft: false, zone: rightZone, w: w, h: h, usesLayout: usesLayoutZones)
            }
        }
        .id(inputSessionGeneration)
    }

    private func floatingStick(isLeft: Bool, zone: CGRect, w: CGFloat, h: CGFloat, usesLayout: Bool) -> some View {
        let p = pos(isLeft ? "lstick" : "rstick", landscape: isLandscape)
        return dynamicThumbstickZone(isLeft: isLeft, home: usesLayout ? CGPoint(x: p.x * w - zone.minX, y: p.y * h - zone.minY) : nil)
            .frame(width: zone.width, height: zone.height)
            .position(x: zone.midX, y: zone.midY)
            .opacity(usesLayout ? p.opacity : 1)
    }

    private func dynamicThumbstickZone(isLeft: Bool, home: CGPoint?) -> some View {
        let usesActions = isLeft
            ? dynamicSettings.leftThumbstickActionsEnabled
            : dynamicSettings.rightThumbstickActionsEnabled
        let actionController = isLeft
            ? activeTouchActionSession.left
            : activeTouchActionSession.right
        let visualRadius = CGFloat(dynamicSettings.thumbstickRadius)
        let areaScale = CGFloat(
            min(
                max(
                    isLeft
                        ? dynamicSettings.leftThumbstickAreaScale
                        : dynamicSettings.rightThumbstickAreaScale,
                    1
                ),
                5
            )
        )
        return DynamicThumbstickView(
            isLeft: isLeft,
            radius: visualRadius,
            maximumRadius: visualRadius * areaScale,
            deadZoneProgressRadius: isLeft ? visualRadius : nil,
            deadZone: CGFloat(dynamicSettings.deadZone),
            hapticsEnabled: dynamicSettings.activationHaptics,
            thumbstickOpacity: dynamicSettings.thumbstickOpacity,
            baseOpacity: dynamicSettings.baseOpacity,
            trailOpacity: dynamicSettings.trailOpacity,
            tapActionsEnabled: usesActions,
            maximumTapDuration: dynamicSettings.tapMaximumDuration,
            tapTravelTolerance: CGFloat(dynamicSettings.tapTravelTolerance),
            home: home,
            onVector: { vector in
                if isLeft {
                    EmulatorBridge.shared.setLeftStick(x: Float(vector.x), y: Float(vector.y))
                } else {
                    activeTouchActionSession.left.updateCameraMotion(vector, source: .thumbstick)
                    activeTouchActionSession.right.updateCameraMotion(vector, source: .thumbstick)
                    EmulatorBridge.shared.setRightStick(x: Float(vector.x), y: Float(vector.y))
                }
            },
            onInteractionBegan: { actionController.interactionBegan() },
            onInteractionActivity: { actionController.interactionActivity() },
            onInteractionTap: { actionController.interactionTapped() },
            onInteractionEnded: { actionController.interactionEnded() },
            onAnyTap: { NotificationCenter.default.post(name: gameplaySurfaceTapNotification, object: nil) }
        )
    }

    private func configureAuxiliaryInputs() {
        swipeInput.onCameraMotion = { motion in
            activeTouchActionSession.left.updateCameraMotion(motion, source: .swipe)
            activeTouchActionSession.right.updateCameraMotion(motion, source: .swipe)
        }
        gyroscopeInput.onCameraMotion = { motion in
            activeTouchActionSession.left.updateCameraMotion(motion, source: .gyroscope)
            activeTouchActionSession.right.updateCameraMotion(motion, source: .gyroscope)
        }
        if dynamicSettings.swipeCamera {
            swipeInput.start()
        } else {
            swipeInput.stop()
        }
        gyroscopeInput.setEnabled(dynamicSettings.gyroscopeCamera)
    }

    private func stopAuxiliaryInputs() {
        swipeInput.stop()
        gyroscopeInput.stop()
        swipeInput.onCameraMotion = nil
        gyroscopeInput.onCameraMotion = nil
        activeTouchActionSession.reset()
        EmulatorBridge.shared.resetVirtualPadInput()
    }

    private func resetDynamicInputs() {
        activeTouchActionSession.reset()
        EmulatorBridge.shared.resetVirtualPadInput()
        inputSessionGeneration &+= 1
    }

    private func cancelActiveInputSession() {
        stopAuxiliaryInputs()
        inputSessionGeneration &+= 1
    }

    // MARK: - Landscape: overlay on game screen
    @ViewBuilder
    func landscapeLayout(w: CGFloat, h: CGFloat) -> some View {
        ZStack {
            if let fullSkin = ControllerAsset.gameplayFullSkinImage(descriptor: effectiveSkinDescriptor, isLandscape: true) {
                Image(uiImage: fullSkin)
                    .resizable()
                    .interpolation(.high)
                    .antialiased(true)
                    .scaledToFill()
                    .frame(width: w, height: h)
                    .clipped()
                    .allowsHitTesting(false)
            }

            dynamicInputZones(w: w, h: h, usesLayoutZones: true)

            placedDPad(landscape: true, areaW: w, areaH: h)

            // The combo surface needs all four face buttons visible; otherwise each button stands alone.
            if settings.controller.faceComboZonesEnabled,
               sharesTouches("action") {
                placedCompositeFaceButtons(landscape: true, areaW: w, areaH: h)
            } else {
                let actionSz = VirtualPadButtonOffset.actionButtonSize
                if isVisible("triangle") {
                    placedPSButton(id: "triangle", sym: "△", clr: .green, sz: actionSz, btn: .triangle, landscape: true, areaW: w, areaH: h)
                }
                if isVisible("cross") {
                    placedPSButton(id: "cross", sym: "✕", clr: .blue, sz: actionSz, btn: .cross, landscape: true, areaW: w, areaH: h)
                }
                if isVisible("square") {
                    placedPSButton(id: "square", sym: "□", clr: .pink, sz: actionSz, btn: .square, landscape: true, areaW: w, areaH: h)
                }
                if isVisible("circle") {
                    placedPSButton(id: "circle", sym: "○", clr: .red, sz: actionSz, btn: .circle, landscape: true, areaW: w, areaH: h)
                }
            }

            if isVisible("l2") {
                placedPadButton(id: "l2", label: "L2", w: 130, h: 44, btn: .L2, landscape: true, areaW: w, areaH: h)
            }
            if isVisible("l1") {
                placedPadButton(id: "l1", label: "L1", w: 120, h: 32, btn: .L1, landscape: true, areaW: w, areaH: h)
            }
            if isVisible("r2") {
                placedPadButton(id: "r2", label: "R2", w: 130, h: 44, btn: .R2, landscape: true, areaW: w, areaH: h)
            }
            if isVisible("r1") {
                placedPadButton(id: "r1", label: "R1", w: 120, h: 32, btn: .R1, landscape: true, areaW: w, areaH: h)
            }
            if isVisible("select") {
                placedPadButton(id: "select", label: "SEL", w: 40, h: 22, btn: .select, landscape: true, areaW: w, areaH: h)
            }
            if isVisible("start") {
                placedPadButton(id: "start", label: "START", w: 48, h: 22, btn: .start, landscape: true, areaW: w, areaH: h)
            }
            if isVisible("lstick") {
                placedStick(id: "lstick", isLeft: true, landscape: true, areaW: w, areaH: h)
            }
            if isVisible("rstick") {
                placedStick(id: "rstick", isLeft: false, landscape: true, areaW: w, areaH: h)
            }
            if isVisible("l3") {
                placedPadButton(id: "l3", label: "L3", w: 36, h: 36, btn: .L3, landscape: true, areaW: w, areaH: h)
            }
            if isVisible("r3") {
                placedPadButton(id: "r3", label: "R3", w: 36, h: 36, btn: .R3, landscape: true, areaW: w, areaH: h)
            }
            if isVisible("pressure") {
                placedPadButton(id: "pressure", label: "P½", w: 36, h: 36, btn: .pressure, landscape: true, areaW: w, areaH: h)
            }
        }
    }

    // MARK: - Portrait: controller fills its given area
    @ViewBuilder
    func portraitLayout(w: CGFloat, h: CGFloat) -> some View {
        ZStack {
            if let fullSkin = ControllerAsset.gameplayFullSkinImage(descriptor: effectiveSkinDescriptor, isLandscape: false) {
                Image(uiImage: fullSkin)
                    .resizable()
                    .interpolation(.high)
                    .antialiased(true)
                    .scaledToFill()
                    .frame(width: w, height: h)
                    .clipped()
                    .allowsHitTesting(false)
            }

            dynamicInputZones(w: w, h: h, usesLayoutZones: true)

            GeometryReader { cGeo in
                let cW = cGeo.size.width
                let cH = cGeo.size.height

                if isVisible("l2") {
                    placedPadButton(id: "l2", label: "L2", w: 110, h: 40, btn: .L2, landscape: false, areaW: cW, areaH: cH)
                }
                if isVisible("l1") {
                    placedPadButton(id: "l1", label: "L1", w: 100, h: 30, btn: .L1, landscape: false, areaW: cW, areaH: cH)
                }
                if isVisible("r2") {
                    placedPadButton(id: "r2", label: "R2", w: 110, h: 40, btn: .R2, landscape: false, areaW: cW, areaH: cH)
                }
                if isVisible("r1") {
                    placedPadButton(id: "r1", label: "R1", w: 100, h: 30, btn: .R1, landscape: false, areaW: cW, areaH: cH)
                        // Above the face buttons' combo surface, which can reach into it.
                        .zIndex(layoutSnapshot.r1StandsClear(size: cGeo.size, analogStickScale: CGFloat(settings.controller.analogStickScale)) ? 1 : 0)
                }
                if isVisible("select") {
                    placedPadButton(id: "select", label: "SEL", w: 42, h: 22, btn: .select, landscape: false, areaW: cW, areaH: cH)
                }
                if isVisible("start") {
                    placedPadButton(id: "start", label: "START", w: 48, h: 22, btn: .start, landscape: false, areaW: cW, areaH: cH)
                }

                placedDPad(landscape: false, areaW: cW, areaH: cH)

                // The combo surface needs all four face buttons visible; otherwise each button stands alone.
                if settings.controller.faceComboZonesEnabled,
                   sharesTouches("action") {
                    placedCompositeFaceButtons(landscape: false, areaW: cW, areaH: cH)
                } else {
                    let actionSz = VirtualPadButtonOffset.actionButtonSize
                    if isVisible("triangle") {
                        placedPSButton(id: "triangle", sym: "△", clr: .green, sz: actionSz, btn: .triangle, landscape: false, areaW: cW, areaH: cH)
                    }
                    if isVisible("cross") {
                        placedPSButton(id: "cross", sym: "✕", clr: .blue, sz: actionSz, btn: .cross, landscape: false, areaW: cW, areaH: cH)
                    }
                    if isVisible("square") {
                        placedPSButton(id: "square", sym: "□", clr: .pink, sz: actionSz, btn: .square, landscape: false, areaW: cW, areaH: cH)
                    }
                    if isVisible("circle") {
                        placedPSButton(id: "circle", sym: "○", clr: .red, sz: actionSz, btn: .circle, landscape: false, areaW: cW, areaH: cH)
                    }
                }

                if isVisible("lstick") {
                    placedStick(id: "lstick", isLeft: true, landscape: false, areaW: cW, areaH: cH)
                }
                if isVisible("rstick") {
                    placedStick(id: "rstick", isLeft: false, landscape: false, areaW: cW, areaH: cH)
                }
                if isVisible("l3") {
                    placedPadButton(id: "l3", label: "L3", w: 36, h: 36, btn: .L3, landscape: false, areaW: cW, areaH: cH)
                }
                if isVisible("r3") {
                    placedPadButton(id: "r3", label: "R3", w: 36, h: 36, btn: .R3, landscape: false, areaW: cW, areaH: cH)
                }
                if isVisible("pressure") {
                    placedPadButton(id: "pressure", label: "P½", w: 36, h: 36, btn: .pressure, landscape: false, areaW: cW, areaH: cH)
                }
            }
        }
    }
}
