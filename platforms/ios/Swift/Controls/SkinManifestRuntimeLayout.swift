// SkinManifestRuntimeLayout.swift — Runtime layout for advanced (manifest v2) skins
// SPDX-License-Identifier: GPL-3.0+

// Converts a stored manifest-v2.json for a skin into a runtime layout
// that VirtualControllerView can render: a background asset plus absolutely
// positioned controls (single buttons, a composite D-pad, thumbsticks).

// When a layout cannot be produced the caller falls back to the legacy
// controller rendering, so skins without a v2 manifest are unaffected.

// Function action `pauseResume` maps to `.action(.pauseResume)`; other
// function actions remain `.inert`. Sound, animation, haptic, and
// asset.selected remain parsed/reserved.

import Foundation
import CoreGraphics
import UIKit

/// A resolved, render-ready layout derived from a manifest v2 representation.
struct SkinManifestRuntimeLayout {
    /// Best background asset path (relative to the skin directory), or nil.
    let backgroundAssetPath: String?
    /// The skin's own art for the bar around the camera in portrait, or nil.
    let topAssetPath: String?
    /// The colours along the background's top edge, which fill that bar without art.
    let topEdge: UIImage?
    /// Manifest debug flag; when true the controller draws light hit-frame outlines.
    let debug: Bool
    /// Controls in draw order (lower zIndex first).
    let controls: [Control]
    /// Resolved representation mapping size (design canvas). The runtime renderer
    /// shares this with control frames so the background and controls stay aligned.
    let mappingWidth: CGFloat
    let mappingHeight: CGFloat
    /// The cutout for the game, if the skin has one.
    let screenFrame: NormalizedFrame?
    /// The controls follow the Opacity setting.
    let translucent: Bool

    /// Uniform transform from the manifest mapping size to the controller canvas.
    struct V2CanvasTransform: Equatable {
        let originX: CGFloat
        let originY: CGFloat
        let scaleX: CGFloat
        let scaleY: CGFloat

        static let zero = V2CanvasTransform(originX: 0, originY: 0, scaleX: 0, scaleY: 0)

        func rect(_ frame: NormalizedFrame) -> CGRect {
            CGRect(
                x: originX + frame.x * scaleX,
                y: originY + frame.y * scaleY,
                width: frame.width * scaleX,
                height: frame.height * scaleY
            )
        }
    }

    /// True when the skin's own pause button is on screen.
    func showsPauseButton(in canvasSize: CGSize, fitsDeck: Bool) -> Bool {
        let t = transform(canvasSize: canvasSize, fitsDeck: fitsDeck)
        return controls.contains {
            guard case .action(.pauseResume) = $0.placement else { return false }
            let frame = t.rect($0.visualFrame)
            return CGRect(origin: .zero, size: canvasSize).contains(CGPoint(x: frame.midX, y: frame.midY))
        }
    }

    struct Control: Identifiable {
        let id: String
        let placement: Placement
        /// Visual frame as fractions (0...1) of the controller canvas.
        let visualFrame: NormalizedFrame
        /// Per-direction hit inflation as fractions of the controller canvas.
        let hitInsets: NormalizedInsets
        let normalAssetPath: String?
        let pressedAssetPath: String?
        /// Optional per-direction normal/pressed art paths for D-pad controls.
        let directional: DirectionalAssetPaths?
        /// Moving-knob art for thumbstick controls.
        let knobAssetPath: String?
        /// Knob size as fractions of the mapping size when the manifest declares
        /// thumbstick width/height; nil falls back to the default knob size.
        let knobWidth: CGFloat?
        let knobHeight: CGFloat?
        let zIndex: Double
    }

    enum Placement {
        /// A single PS2 button placed at its absolute frame.
        case button(ARMSX2PadButton)
        /// A four-cardinal D-pad placed as one composite group at its frame.
        case dpad
        /// A thumbstick (left/right analog) placed at its frame.
        case thumbstick(side: Side, click: ARMSX2PadButton?)
        /// A supported function-button action (e.g. pauseMenu).
        case action(SkinAction)
        /// Function/unknown/unmappable control: parsed, never rendered or executed.
        case inert
    }

    enum Side {
        case left
        case right
    }

    /// Resolved per-direction art paths for one D-pad direction.
    struct DirectionalAssetPath: Equatable {
        let normalPath: String?
        let pressedPath: String?
    }

    /// Resolved per-direction art paths for a D-pad control.
    struct DirectionalAssetPaths: Equatable {
        let up: DirectionalAssetPath
        let down: DirectionalAssetPath
        let left: DirectionalAssetPath
        let right: DirectionalAssetPath
    }

    // MARK: - Making a layout

    private struct CacheKey: Hashable {
        let descriptorID: String
        let manifestModTime: TimeInterval
        let manifestFileSize: UInt64
        let isLandscape: Bool
        let device: SkinDevice
        let screenClass: SkinScreenClass
    }

    @MainActor private static var layoutCache: [CacheKey: SkinManifestRuntimeLayout] = [:]

    /// The manifest's date and size are part of the key: a skin can be replaced in place.
    @MainActor static func cached(
        for descriptor: VPadSkinDescriptor,
        isLandscape: Bool,
        device: SkinDevice,
        screenClass: SkinScreenClass,
        skinLibrary: VPadSkinLibraryStore = .shared
    ) -> SkinManifestRuntimeLayout? {
        guard descriptor.manifestVersion == 2,
              let directory = skinLibrary.assetsDirectory(for: descriptor) else {
            return nil
        }

        let manifestURL = directory.appendingPathComponent(SkinManifestImporter.storedManifestFileName)
        guard let attrs = try? FileManager.default.attributesOfItem(atPath: manifestURL.path) else {
            return nil
        }
        let modTime = (attrs[.modificationDate] as? Date)?.timeIntervalSince1970 ?? -1
        let fileSize = (attrs[.size] as? NSNumber)?.uint64Value ?? 0
        let key = CacheKey(
            descriptorID: descriptor.id,
            manifestModTime: modTime,
            manifestFileSize: fileSize,
            isLandscape: isLandscape,
            device: device,
            screenClass: screenClass
        )
        if let hit = layoutCache[key] {
            return hit
        }

        guard let built = make(
            for: descriptor,
            isLandscape: isLandscape,
            device: device,
            screenClass: screenClass,
            skinLibrary: skinLibrary
        ) else {
            return nil
        }
        // A few skins at most are in use, so a full cache starts over.
        if layoutCache.count >= 16 {
            layoutCache.removeAll()
        }
        layoutCache[key] = built
        return built
    }

    /// Builds a runtime layout for `descriptor` if it is a manifest v2
    /// skin with a valid representation for the supplied device/orientation.
    /// Returns nil for any non-v2 descriptor or parse failure (legacy fallback).
    /// Pure: device/screen-class detection is done by the caller so this stays
    /// free of UIKit singletons.
    @MainActor static func make(
        for descriptor: VPadSkinDescriptor,
        isLandscape: Bool,
        device: SkinDevice,
        screenClass: SkinScreenClass,
        skinLibrary: VPadSkinLibraryStore = .shared
    ) -> SkinManifestRuntimeLayout? {
        guard descriptor.manifestVersion == 2,
              let directory = skinLibrary.assetsDirectory(for: descriptor) else {
            return nil
        }

        let manifestURL = directory.appendingPathComponent(SkinManifestImporter.storedManifestFileName)
        guard let data = try? Data(contentsOf: manifestURL),
              let manifest = try? SkinManifestV2.decode(from: data) else {
            NSLog("[ARMSX2 iOS Skins] v2 manifest could not be read; using legacy controls.")
            return nil
        }

        let query = SkinManifestQuery(
            device: device,
            screenClass: screenClass,
            orientation: isLandscape ? .landscape : .portrait
        )
        guard let resolved = manifest.bestRepresentation(for: query) else {
            NSLog("[ARMSX2 iOS Skins] no matching v2 representation; using legacy controls.")
            return nil
        }
        let representation = resolved.representation

        guard let mappingSize = representation.mappingSize,
              let mappingWidth = mappingSize.width,
              let mappingHeight = mappingSize.height,
              mappingWidth.isFinite, mappingHeight.isFinite,
              mappingWidth > 0, mappingHeight > 0 else {
            NSLog("[ARMSX2 iOS Skins] v2 representation has no valid mapping size; using legacy controls.")
            return nil
        }
        let defaultEdges = representation.extendedEdges
        let screenFrame: NormalizedFrame? = {
            guard let screen = representation.screen,
                  let x = screen.x, let y = screen.y,
                  let width = screen.width, let height = screen.height,
                  x.isFinite, y.isFinite, width.isFinite, height.isFinite,
                  width > 0, height > 0 else {
                return nil
            }
            return screen.normalized(against: mappingSize)
        }()
        let translucent = representation.translucent ?? true

        var controls: [Control] = []
        for (index, raw) in (representation.controls ?? []).enumerated() {
            guard let frame = raw.frame,
                  let normalized = frame.normalized(against: mappingSize),
                  normalized.width > 0.001, normalized.height > 0.001,
                  normalized.x.isFinite, normalized.y.isFinite else {
                continue
            }
            let edges = raw.extendedEdges ?? defaultEdges
            let hitInsets = edges?.normalizedInsets(against: mappingSize) ?? NormalizedInsets(top: 0, bottom: 0, left: 0, right: 0)

            let kind = raw.resolvedKind
            let referencedInputs = (raw.inputs?.referencedInputIDs ?? []).filter { SkinInputID.isKnown($0) }
            let normal = Self.trimmedPath(raw.asset?.normal)
            let pressed = Self.trimmedPath(raw.asset?.pressed)
            let knob = Self.trimmedPath(raw.thumbstick?.name)
            let trimmedID = raw.id?.trimmingCharacters(in: .whitespacesAndNewlines)
            let id = (trimmedID?.isEmpty == false) ? trimmedID! : "control-\(index)"

            let placement: Placement
            switch kind {
            case .function:
                let trimmedAction = (raw.action ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
                if trimmedAction == SkinAction.pauseResume.rawValue {
                    placement = .action(.pauseResume)
                } else {
                    NSLog("[ARMSX2 iOS Skins] skipping unsupported function control '%@' (action '%@').", id, trimmedAction)
                    placement = .inert
                }
            case .unknown:
                NSLog("[ARMSX2 iOS Skins] skipping unsupported control '%@' (kind not rendered).", id)
                placement = .inert
            case .thumbstick:
                if referencedInputs.contains(where: { $0.hasPrefix("leftAnalog") }) {
                    placement = .thumbstick(side: .left, click: raw.clickInput.flatMap(Self.mappedButton))
                } else if referencedInputs.contains(where: { $0.hasPrefix("rightAnalog") }) {
                    placement = .thumbstick(side: .right, click: raw.clickInput.flatMap(Self.mappedButton))
                } else {
                    NSLog("[ARMSX2 iOS Skins] thumbstick control '%@' has no analog inputs; skipping.", id)
                    placement = .inert
                }
            case .dpad:
                placement = .dpad
            case .button:
                if let first = referencedInputs.compactMap(Self.mappedButton).first {
                    placement = .button(first)
                } else {
                    NSLog("[ARMSX2 iOS Skins] button control '%@' has no mappable input; skipping.", id)
                    placement = .inert
                }
            }

            controls.append(Control(
                id: id,
                placement: placement,
                visualFrame: normalized,
                hitInsets: hitInsets,
                normalAssetPath: normal,
                pressedAssetPath: pressed,
                directional: Self.directionalPaths(from: raw.directionAssets),
                knobAssetPath: knob,
                knobWidth: Self.knobFraction(raw.thumbstick?.width, mappingDimension: mappingWidth),
                knobHeight: Self.knobFraction(raw.thumbstick?.height, mappingDimension: mappingHeight),
                zIndex: raw.zIndex ?? 0
            ))
        }
        controls.sort { $0.zIndex < $1.zIndex }

        let background = Self.bestBackgroundPath(in: representation.assets, directory: directory)
        return SkinManifestRuntimeLayout(
            backgroundAssetPath: background,
            topAssetPath: isLandscape || screenFrame == nil ? nil : Self.bestBackgroundPath(in: representation.topAssets, directory: directory),
            topEdge: isLandscape || screenFrame == nil ? nil : image(forRelativePath: background, in: directory).map {
                Self.topEdge(of: $0, mapping: CGSize(width: mappingWidth, height: mappingHeight))
            },
            debug: manifest.debug ?? false,
            controls: controls,
            mappingWidth: CGFloat(mappingWidth),
            mappingHeight: CGFloat(mappingHeight),
            screenFrame: screenFrame,
            translucent: translucent
        )
    }

    // MARK: - Canvas transform

    /// A skin with a screen cutout fills the canvas, unless that cuts off the screen or a control.
    func transform(canvasSize: CGSize, fitsDeck: Bool) -> V2CanvasTransform {
        let canvasW = canvasSize.width
        let canvasH = canvasSize.height
        guard canvasW.isFinite, canvasH.isFinite,
              mappingWidth.isFinite, mappingHeight.isFinite,
              canvasW > 0, canvasH > 0, mappingWidth > 0, mappingHeight > 0 else {
            return .zero
        }

        func makeTransform(scale: CGFloat) -> V2CanvasTransform {
            let sx = mappingWidth * scale
            let sy = mappingHeight * scale
            return V2CanvasTransform(originX: (canvasW - sx) / 2, originY: (canvasH - sy) / 2, scaleX: sx, scaleY: sy)
        }

        let fillScale = max(canvasW / mappingWidth, canvasH / mappingHeight)
        let fitScale = min(canvasW / mappingWidth, canvasH / mappingHeight)

        guard let screenFrame else {
            return makeTransform(scale: fitsDeck ? fitScale : fillScale)
        }

        let fillTransform = makeTransform(scale: fillScale)
        let tolerance: CGFloat = 0.5
        func clips(_ rect: CGRect) -> Bool {
            rect.minX < -tolerance || rect.minY < -tolerance
                || rect.maxX > canvasW + tolerance
                || rect.maxY > canvasH + tolerance
        }

        if clips(fillTransform.rect(screenFrame)) {
            return makeTransform(scale: fitScale)
        }
        for control in controls {
            if case .inert = control.placement { continue }
            if clips(fillTransform.rect(control.visualFrame)) {
                return makeTransform(scale: fitScale)
            }
        }
        return fillTransform
    }

    /// Where `control` takes touches, in canvas points.
    func hitRect(_ control: Control, transform: V2CanvasTransform) -> CGRect {
        let visual = transform.rect(control.visualFrame), insets = control.hitInsets
        return CGRect(
            x: visual.minX - insets.left * transform.scaleX,
            y: visual.minY - insets.top * transform.scaleY,
            width: visual.width + (insets.left + insets.right) * transform.scaleX,
            height: visual.height + (insets.top + insets.bottom) * transform.scaleY
        )
    }

    /// The skin's buttons and screen in the points of the deck, which starts at `deckTop` in the canvas.
    /// In landscape the edge with the camera counts as a button, on both sides, as the phone turns either way.
    @MainActor
    func fixedAreas(canvasSize: CGSize, deckTop: CGFloat, fitsDeck: Bool) -> PadFixedAreas {
        let t = transform(canvasSize: canvasSize, fitsDeck: fitsDeck), insets = Self.windowInsets
        let edge = canvasSize.width > canvasSize.height ? max(insets.top, insets.left, insets.right) : 0
        let edges = edge == 0 ? [] : [0, canvasSize.width - edge].map { CGRect(x: $0, y: -deckTop, width: edge, height: canvasSize.height) }
        return PadFixedAreas(
            controls: controls.compactMap {
                if case .inert = $0.placement { return nil }
                return hitRect($0, transform: t).offsetBy(dx: 0, dy: -deckTop)
            } + edges,
            screen: resolvedScreenRect(in: canvasSize, fitsDeck: fitsDeck)?.offsetBy(dx: 0, dy: -deckTop)
        )
    }

    /// Where the game goes in the canvas, or nil when the skin has no cutout.
    func resolvedScreenRect(in canvasSize: CGSize, fitsDeck: Bool) -> CGRect? {
        guard let screenFrame else { return nil }
        let t = transform(canvasSize: canvasSize, fitsDeck: fitsDeck)
        guard t.scaleX > 0, t.scaleY > 0 else { return nil }
        let bounds = CGRect(origin: .zero, size: canvasSize)
        let clamped = t.rect(screenFrame).intersection(bounds)
        guard !clamped.isNull, !clamped.isEmpty, clamped.width > 0, clamped.height > 0 else {
            return nil
        }
        return clamped
    }

    // MARK: - Device detection (MainActor; UIKit singletons)

    @MainActor
    private static var windowInsets: UIEdgeInsets { UIApplication.shared.appWindowScene?.windows.first?.safeAreaInsets ?? .zero }

    /// Prefers edgeToEdge on modern full-screen devices (non-zero safe area),
    /// otherwise standard. `bestRepresentation` falls back across the chain, so
    /// this only biases the preferred screen class.
    @MainActor
    static func currentScreenClass() -> SkinScreenClass {
        let insets = windowInsets
        let hasSafeArea = insets.top > 0 || insets.bottom > 0 || insets.left > 0 || insets.right > 0
        return hasSafeArea ? .edgeToEdge : .standard
    }

    // MARK: - Asset loading

    /// Loads an image for a manifest asset path relative to `directory`. PNG/JPG/
    /// JPEG/WebP are supported now; PDF is reserved (returns nil) because SwiftUI
    /// image loading cannot rasterize it reliably. Unsafe paths return nil.
    static func image(forRelativePath path: String?, in directory: URL) -> UIImage? {
        guard let path, SkinAssetPath.isSafeRelative(path) else { return nil }
        if path.lowercased().hasSuffix(".pdf") {
            return nil
        }
        let url = directory.appendingPathComponent(path)
        guard FileManager.default.fileExists(atPath: url.path) else { return nil }
        return UIImage(contentsOfFile: url.path)
    }

    /// The top row of the part of `image` that shows, 16 pixels wide so that fine detail blends instead of becoming stripes.
    private static func topEdge(of image: UIImage, mapping: CGSize) -> UIImage {
        let size = CGSize(width: image.size.width * image.scale, height: image.size.height * image.scale)
        let shownWidth = min(size.width, size.height * mapping.width / mapping.height)
        let hiddenTop = ((size.height - shownWidth * mapping.height / mapping.width) / 2).rounded()
        let scale = 16 / shownWidth
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        return UIGraphicsImageRenderer(size: CGSize(width: 16, height: 1), format: format).image { _ in
            image.draw(in: CGRect(x: (shownWidth - size.width) / 2 * scale, y: -hiddenTop, width: size.width * scale, height: size.height))
        }
    }

    // MARK: - Helpers

    private static func trimmedPath(_ value: String?) -> String? {
        guard let trimmed = value?.trimmingCharacters(in: .whitespacesAndNewlines), !trimmed.isEmpty else {
            return nil
        }
        return trimmed
    }

    /// Picks the best existing, raster-supported background asset path.
    private static func bestBackgroundPath(in assets: SkinAssets?, directory: URL) -> String? {
        guard let assets else { return nil }
        for path in assets.referencedPaths {
            guard SkinAssetPath.isSafeRelative(path), !path.lowercased().hasSuffix(".pdf") else { continue }
            if FileManager.default.fileExists(atPath: directory.appendingPathComponent(path).path) {
                return path
            }
        }
        return nil
    }

    /// Maps a manifest input id to a single PS2 button, or nil for analog axes.
    private static func mappedButton(_ input: String) -> ARMSX2PadButton? {
        switch input {
        case "up": return .up
        case "down": return .down
        case "left": return .left
        case "right": return .right
        case "cross": return .cross
        case "circle": return .circle
        case "square": return .square
        case "triangle": return .triangle
        case "l1": return .L1
        case "l2": return .L2
        case "r1": return .R1
        case "r2": return .R2
        case "start": return .start
        case "select": return .select
        case "l3": return .L3
        case "r3": return .R3
        default: return nil
        }
    }

    /// Converts a manifest thumbstick dimension to a fraction of the mapping
    /// size, or nil when the value is absent, non-positive, or non-finite.
    private static func knobFraction(_ value: Double?, mappingDimension: Double) -> CGFloat? {
        guard let value, value > 0, value.isFinite, mappingDimension > 0 else { return nil }
        return CGFloat(value / mappingDimension)
    }

    /// Resolves optional per-direction D-pad art paths. Returns nil when the
    /// manifest omits directionAssets or when no direction supplies any art.
    private static func directionalPaths(from raw: SkinDirectionAssets?) -> DirectionalAssetPaths? {
        guard let raw else { return nil }
        func make(_ d: SkinDirectionalAsset?) -> DirectionalAssetPath {
            DirectionalAssetPath(normalPath: trimmedPath(d?.normal), pressedPath: trimmedPath(d?.pressed))
        }
        let paths = DirectionalAssetPaths(up: make(raw.up), down: make(raw.down), left: make(raw.left), right: make(raw.right))
        let hasAny = [paths.up, paths.down, paths.left, paths.right].contains(where: { $0.normalPath != nil || $0.pressedPath != nil })
        return hasAny ? paths : nil
    }
}
