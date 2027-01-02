// SkinManifestControllerOverlay.swift — manifest v2 skin rendering for the virtual controller
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit

struct SkinManifestControllerOverlay<InputZones: View>: View {
    let layout: SkinManifestRuntimeLayout
    let assetsDirectory: URL
    let descriptor: VPadSkinDescriptor
    let w: CGFloat
    let h: CGFloat
    /// The bar around the camera above the canvas, which the background covers too.
    let topInset: CGFloat
    let fitScale: CGFloat?
    let isLandscape: Bool
    let legacyThumbsticks: Bool
    let swipeCamera: Bool
    let inputSessionGeneration: Int
    var onPauseMenu: (() -> Void)? = nil
    let inputZones: InputZones

    @Environment(\.padOpacity) private var padOpacity

    var body: some View {
        let transform = layout.transform(canvasSize: CGSize(width: w, height: h), fitsDeck: fitScale != nil && !isLandscape)
        let effectivePadOpacity = layout.translucent ? padOpacity : 1.0
        ZStack {
            inputZones

            ForEach(layout.controls) { control in
                v2ControlView(control, transform: transform, assetsDirectory: assetsDirectory, descriptor: descriptor)
            }

            if layout.debug {
                ForEach(layout.controls) { control in
                    let hit = layout.hitRect(control, transform: transform)
                    Rectangle()
                        .stroke(.yellow.opacity(0.5), lineWidth: 1)
                        .frame(width: hit.width, height: hit.height)
                        .position(x: hit.midX, y: hit.midY)
                        .allowsHitTesting(false)
                }
            }
        }
        .environment(\.padOpacity, effectivePadOpacity)
        .frame(width: w, height: h)
        .clipped()
        .background(alignment: .bottom) { background(transform) }
    }

    @ViewBuilder
    private func background(_ transform: SkinManifestRuntimeLayout.V2CanvasTransform) -> some View {
        if let image = SkinManifestRuntimeLayout.image(forRelativePath: layout.backgroundAssetPath, in: assetsDirectory) {
            Color.clear
                .frame(width: w, height: h + topInset)
                .overlay(alignment: .bottom) {
                    // The bar goes a point under the background, so no gap shows between them.
                    VStack(spacing: -1) {
                        if topInset > 0 || layout.topAssetPath != nil, topInset + transform.originY > 0 {
                            topBar(width: transform.scaleX, height: topInset + transform.originY + 1)
                        }
                        Image(uiImage: image)
                            .resizable()
                            .interpolation(.high)
                            .antialiased(true)
                            .scaledToFill()
                            .frame(width: transform.scaleX, height: transform.scaleY)
                            .clipped()
                    }
                    .padding(.bottom, transform.originY)
                }
                .clipped()
                .allowsHitTesting(false)
        }
    }

    @ViewBuilder
    private func topBar(width: CGFloat, height: CGFloat) -> some View {
        if let art = SkinManifestRuntimeLayout.image(forRelativePath: layout.topAssetPath, in: assetsDirectory) {
            Image(uiImage: art)
                .resizable()
                .interpolation(.high)
                .scaledToFill()
                .frame(width: width, height: height, alignment: .bottom)
                .clipped()
        } else if let edge = layout.topEdge {
            Image(uiImage: edge)
                .resizable()
                .interpolation(.high)
                .frame(width: width, height: height)
        }
    }

    private func v2VisualRect(_ control: SkinManifestRuntimeLayout.Control, transform: SkinManifestRuntimeLayout.V2CanvasTransform) -> CGRect {
        transform.rect(control.visualFrame)
    }

    @ViewBuilder
    private func v2ControlView(_ control: SkinManifestRuntimeLayout.Control, transform: SkinManifestRuntimeLayout.V2CanvasTransform, assetsDirectory: URL, descriptor: VPadSkinDescriptor) -> some View {
        let visual = v2VisualRect(control, transform: transform)
        let hit = layout.hitRect(control, transform: transform)
        let knobSize: CGSize? = {
            if let kw = control.knobWidth, let kh = control.knobHeight {
                CGSize(width: kw * transform.scaleX, height: kh * transform.scaleY)
            } else {
                nil
            }
        }()
        switch control.placement {
        case .inert:
            EmptyView()
        case .button(let button):
            SkinManifestButtonView(
                button: button,
                visualRect: visual,
                hitRect: hit,
                normalPath: control.normalAssetPath,
                pressedPath: control.pressedAssetPath,
                assetsDirectory: assetsDirectory,
                descriptor: descriptor
            )
        case .dpad:
            v2DPadView(visualRect: visual, hitRect: hit, normalPath: control.normalAssetPath, pressedPath: control.pressedAssetPath, directional: control.directional, assetsDirectory: assetsDirectory)
        case .thumbstick(let side, _):
            if legacyThumbsticks && !(side == .right && swipeCamera) {
                v2StickView(visualRect: visual, captureDiameter: min(hit.width, hit.height), normalPath: control.normalAssetPath, knobPath: control.knobAssetPath, knobSize: knobSize, assetsDirectory: assetsDirectory, side: side)
                    .id(inputSessionGeneration)
            }
        case .action(let action):
            if action == .pauseResume {
                SkinManifestActionButtonView(
                    visualRect: visual,
                    hitRect: hit,
                    normalPath: control.normalAssetPath,
                    pressedPath: control.pressedAssetPath,
                    assetsDirectory: assetsDirectory,
                    onTap: onPauseMenu
                )
            }
        }
    }

    @ViewBuilder
    private func v2DPadView(visualRect: CGRect, hitRect: CGRect, normalPath: String?, pressedPath: String?, directional: SkinManifestRuntimeLayout.DirectionalAssetPaths?, assetsDirectory: URL) -> some View {
        let minDimension = min(visualRect.width, visualRect.height)
        let halfStep = minDimension * 0.29
        let arrowSize = minDimension * 0.42
        let centroid = CGPoint(x: visualRect.midX, y: visualRect.midY)
        let faces: [CompositeDPadFaceInfo] = [
            .init(button: .up, label: "\u{25b2}", center: CGPoint(x: centroid.x, y: centroid.y - halfStep), baseSize: arrowSize, visibleScaleX: 1, visibleScaleY: 1, hitScaleX: 1, hitScaleY: 1),
            .init(button: .down, label: "\u{25bc}", center: CGPoint(x: centroid.x, y: centroid.y + halfStep), baseSize: arrowSize, visibleScaleX: 1, visibleScaleY: 1, hitScaleX: 1, hitScaleY: 1),
            .init(button: .left, label: "\u{25c0}", center: CGPoint(x: centroid.x - halfStep, y: centroid.y), baseSize: arrowSize, visibleScaleX: 1, visibleScaleY: 1, hitScaleX: 1, hitScaleY: 1),
            .init(button: .right, label: "\u{25b6}", center: CGPoint(x: centroid.x + halfStep, y: centroid.y), baseSize: arrowSize, visibleScaleX: 1, visibleScaleY: 1, hitScaleX: 1, hitScaleY: 1)
        ]
        let captureDiameter = max(min(hitRect.width, hitRect.height), minDimension)
        let deadzone = minDimension * 0.12
        let normalImage = normalPath.flatMap { SkinManifestRuntimeLayout.image(forRelativePath: $0, in: assetsDirectory) }
        let pressedImage = pressedPath.flatMap { SkinManifestRuntimeLayout.image(forRelativePath: $0, in: assetsDirectory) }
        let directionalArt: [ARMSX2PadButton: DirectionalFaceArt]? = directional.map { dirs in
            func resolve(_ d: SkinManifestRuntimeLayout.DirectionalAssetPath) -> DirectionalFaceArt {
                DirectionalFaceArt(
                    normal: d.normalPath.flatMap { SkinManifestRuntimeLayout.image(forRelativePath: $0, in: assetsDirectory) },
                    pressed: d.pressedPath.flatMap { SkinManifestRuntimeLayout.image(forRelativePath: $0, in: assetsDirectory) }
                )
            }
            return [
                .up: resolve(dirs.up),
                .down: resolve(dirs.down),
                .left: resolve(dirs.left),
                .right: resolve(dirs.right)
            ]
        }
        CompositeDPadView(
            faces: faces,
            centroid: centroid,
            captureDiameter: captureDiameter,
            deadzone: deadzone,
            backgroundNormal: normalImage,
            backgroundPressed: pressedImage,
            backgroundFrame: visualRect,
            directional: directionalArt
        )
        .environment(\.padUsesFullSkin, true)
    }

    @ViewBuilder
    private func v2StickView(visualRect: CGRect, captureDiameter: CGFloat, normalPath: String?, knobPath: String?, knobSize: CGSize?, assetsDirectory: URL, side: SkinManifestRuntimeLayout.Side) -> some View {
        let target = min(visualRect.width, visualRect.height)
        let sizeScale = min(max(target / 68.0, 0.8), 1.6)
        let knobImage = knobPath.flatMap({ SkinManifestRuntimeLayout.image(forRelativePath: $0, in: assetsDirectory) })
        let hasCustomArt = normalPath != nil || knobPath != nil
        ZStack {
            if let baseImage = normalPath.flatMap({ SkinManifestRuntimeLayout.image(forRelativePath: $0, in: assetsDirectory) }) {
                Image(uiImage: baseImage)
                    .resizable()
                    .interpolation(.high)
                    .antialiased(true)
                    .scaledToFit()
                    .frame(width: visualRect.width, height: visualRect.height)
                    .opacity(layout.translucent ? padOpacity : 1)
                    .allowsHitTesting(false)
            }
            StickView(isLeft: side == .left, sizeScale: sizeScale, layoutScale: 1.0, captureDiameter: captureDiameter, knobImage: knobImage, knobSize: knobSize)
                .environment(\.padUsesFullSkin, hasCustomArt)
        }
        .position(x: visualRect.midX, y: visualRect.midY)
    }
}

// MARK: - Manifest v2 single button
private struct SkinManifestButtonView: View {
    let button: ARMSX2PadButton
    let visualRect: CGRect
    let hitRect: CGRect
    let normalPath: String?
    let pressedPath: String?
    let assetsDirectory: URL
    let descriptor: VPadSkinDescriptor
    @State private var normalImage: UIImage? = nil
    @State private var pressedImage: UIImage? = nil
    @State private var on = false
    @Environment(\.padOpacity) private var padOpacity

    private var symbol: String {
        switch button {
        case .up: return "\u{25b2}"
        case .down: return "\u{25bc}"
        case .left: return "\u{25c0}"
        case .right: return "\u{25b6}"
        case .cross: return "\u{2715}"
        case .circle: return "\u{25cb}"
        case .square: return "\u{25a1}"
        case .triangle: return "\u{25b3}"
        case .L1: return "L1"
        case .L2: return "L2"
        case .R1: return "R1"
        case .R2: return "R2"
        case .start: return "START"
        case .select: return "SEL"
        case .L3: return "L3"
        case .R3: return "R3"
        case .pressure: return "P½"
        @unknown default: return ""
        }
    }

    private var accessibilityName: String {
        switch button {
        case .up: return SettingsStore.shared.localized("D-Pad Up")
        case .down: return SettingsStore.shared.localized("D-Pad Down")
        case .left: return SettingsStore.shared.localized("D-Pad Left")
        case .right: return SettingsStore.shared.localized("D-Pad Right")
        case .triangle: return SettingsStore.shared.localized("Triangle")
        case .cross: return SettingsStore.shared.localized("Cross")
        case .square: return SettingsStore.shared.localized("Square")
        case .circle: return SettingsStore.shared.localized("Circle")
        case .L1: return "L1"
        case .R1: return "R1"
        case .L2: return "L2"
        case .R2: return "R2"
        case .start: return "Start"
        case .select: return "Select"
        case .L3: return "L3"
        case .R3: return "R3"
        case .pressure: return SettingsStore.shared.localized("Pressure Modifier")
        @unknown default: return symbol
        }
    }

    var body: some View {
        ZStack {
            Color.clear
                .frame(width: hitRect.width, height: hitRect.height)
                .contentShape(Rectangle())
                .modifier(PadDrag(drag: DragGesture(minimumDistance: 0)
                    .onChanged { _ in setPressed(true) }
                    .onEnded { _ in setPressed(false) }) { setPressed(false) })
                .position(x: hitRect.midX, y: hitRect.midY)

            visualFace
                .frame(width: visualRect.width, height: visualRect.height)
                .position(x: visualRect.midX, y: visualRect.midY)
                .allowsHitTesting(false)
                .opacity(padOpacity)
        }
        .onDisappear { setPressed(false) }
        .task(id: normalPath ?? "") {
            normalImage = normalPath.flatMap { SkinManifestRuntimeLayout.image(forRelativePath: $0, in: assetsDirectory) }
        }
        .task(id: pressedPath ?? "") {
            pressedImage = pressedPath.flatMap { SkinManifestRuntimeLayout.image(forRelativePath: $0, in: assetsDirectory) }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(accessibilityName)
        .accessibilityAddTraits(.isButton)
    }

    @ViewBuilder
    private var visualFace: some View {
        if on, let pressed = pressedImage ?? normalImage {
            Image(uiImage: pressed)
                .resizable()
                .interpolation(.high)
                .antialiased(true)
                .scaledToFit()
                .brightness(0.12)
                .scaleEffect(0.94)
        } else if let normal = normalImage {
            Image(uiImage: normal)
                .resizable()
                .interpolation(.high)
                .antialiased(true)
                .scaledToFit()
        } else {
            ControllerAssetImage(
                fileName: ControllerAsset.fileName(for: button),
                fallback: symbol,
                fallbackColor: on ? .white : .white.opacity(0.85),
                fallbackFontSize: min(visualRect.width, visualRect.height) * 0.4,
                skin: .custom,
                descriptor: descriptor
            )
            .brightness(on ? 0.18 : 0)
            .scaleEffect(on ? 0.92 : 1.0)
        }
    }

    private func setPressed(_ pressed: Bool) {
        guard on != pressed else { return }
        on = pressed
        EmulatorBridge.shared.setPadButton(button, pressed: pressed)
        if pressed, SettingsStore.shared.controller.hapticFeedback {
            GameEventHaptics.shared.medium.impactOccurred()
        }
    }
}

// MARK: - Manifest v2 function action button (pauseResume)
private struct SkinManifestActionButtonView: View {
    let visualRect: CGRect
    let hitRect: CGRect
    let normalPath: String?
    let pressedPath: String?
    let assetsDirectory: URL
    let onTap: (() -> Void)?
    @State private var on = false
    @Environment(\.padOpacity) private var padOpacity

    var body: some View {
        let normalImage = normalPath.flatMap { SkinManifestRuntimeLayout.image(forRelativePath: $0, in: assetsDirectory) }
        let pressedImage = pressedPath.flatMap { SkinManifestRuntimeLayout.image(forRelativePath: $0, in: assetsDirectory) }
        let face = visualFace(normalImage: normalImage, pressedImage: pressedImage)
            .frame(width: visualRect.width, height: visualRect.height)
            .position(x: visualRect.midX, y: visualRect.midY)
            .allowsHitTesting(false)
            .opacity(padOpacity)

        if let onTap {
            ZStack {
                Color.clear
                    .frame(width: hitRect.width, height: hitRect.height)
                    .contentShape(Rectangle())
                    .gesture(
                        DragGesture(minimumDistance: 0)
                            .onChanged { value in
                                on = CGRect(origin: .zero, size: hitRect.size).contains(value.location)
                            }
                            .onEnded { value in
                                let shouldFire = on && CGRect(origin: .zero, size: hitRect.size).contains(value.location)
                                on = false
                                if shouldFire { onTap() }
                            }
                    )
                    .position(x: hitRect.midX, y: hitRect.midY)

                face
            }
            .onDisappear { on = false }
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(Text("Pause Menu"))
            .accessibilityAddTraits(.isButton)
            .accessibilityAction { onTap() }
        } else {
            face
                .allowsHitTesting(false)
                .accessibilityHidden(true)
        }
    }

    @ViewBuilder
    private func visualFace(normalImage: UIImage?, pressedImage: UIImage?) -> some View {
        if on, let pressed = pressedImage ?? normalImage {
            Image(uiImage: pressed)
                .resizable()
                .interpolation(.high)
                .antialiased(true)
                .scaledToFit()
                .brightness(0.12)
                .scaleEffect(0.94)
        } else if let normal = normalImage {
            Image(uiImage: normal)
                .resizable()
                .interpolation(.high)
                .antialiased(true)
                .scaledToFit()
        } else {
            Image(systemName: "pause.circle.fill")
                .resizable()
                .scaledToFit()
                .symbolRenderingMode(.hierarchical)
                .foregroundStyle(.white)
                .padding(min(visualRect.width, visualRect.height) * 0.14)
                .background(.black.opacity(0.40), in: Circle())
                .brightness(on ? 0.18 : 0)
                .scaleEffect(on ? 0.92 : 1.0)
        }
    }
}
