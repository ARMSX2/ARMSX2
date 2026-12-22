// SettingsPresetCatalog.swift — Built-in settings and Dynamic Control presets
// SPDX-License-Identifier: GPL-3.0+

import Foundation

/// Texture settings that cost speed when raised, at the most a fast preset allows.
struct PresetDetail: Equatable {
    var anisotropy = 0
    var textureUpscale = 0

    static var all: [WritableKeyPath<PresetDetail, Int>] { [\.anisotropy, \.textureUpscale] }
}

/// The only settings a preset changes, apart from Default.
struct PresetPicture: Equatable {
    var resolution: Float = 1
    var fxaa = false
    var casMode = 0
    var upscaler = 0
    var shaders = false
    var tvShader = 0
    var detail = PresetDetail()
    /// What a fast preset lowered, for the next quality preset to put back.
    var kept = PresetDetail()

    /// One "Internal Resolution: 3x → 1x" line per difference.
    @MainActor
    func changes(to new: PresetPicture) -> [String] {
        func title<ID: Equatable>(_ id: ID, in options: [(id: ID, title: String)]) -> String {
            options.first { $0.id == id }?.title ?? "\(id)"
        }
        var lines: [String] = []
        if new.resolution != resolution {
            lines.append(presetChange("Internal Resolution", title(resolution, in: UpscaleOptions.all),
                                      title(new.resolution, in: UpscaleOptions.all)))
        }
        if new.fxaa != fxaa {
            lines.append(presetChange("FXAA", onOff(fxaa), onOff(new.fxaa)))
        }
        if new.casMode != casMode {
            lines.append(presetChange("CAS Sharpening", onOff(casMode > 0), onOff(new.casMode > 0)))
        }
        if new.upscaler != upscaler {
            lines.append(presetChange("Spatial Upscaler", title(upscaler, in: SettingsOptions.upscaler),
                                      title(new.upscaler, in: SettingsOptions.upscaler)))
        }
        if new.shaders != shaders {
            lines.append(presetChange("Shaders", onOff(shaders), onOff(new.shaders)))
        }
        if new.tvShader != tvShader {
            lines.append(presetChange("TV/CRT Shader", title(tvShader, in: SettingsOptions.tvShader),
                                      title(new.tvShader, in: SettingsOptions.tvShader)))
        }
        if new.detail.anisotropy != detail.anisotropy {
            lines.append(presetChange("Max Anisotropy",
                                      title(detail.anisotropy, in: SettingsOptions.maxAnisotropy),
                                      title(new.detail.anisotropy, in: SettingsOptions.maxAnisotropy)))
        }
        if new.detail.textureUpscale != detail.textureUpscale {
            lines.append(presetChange("Texture Upscaling",
                                      title(detail.textureUpscale, in: SettingsOptions.textureUpscale),
                                      title(new.detail.textureUpscale, in: SettingsOptions.textureUpscale)))
        }
        return lines
    }
}

@MainActor
func presetChange(_ title: String, _ old: String, _ new: String) -> String {
    let settings = SettingsStore.shared
    return String(format: settings.localized("%1$@: %2$@ → %3$@"),
                  settings.localized(title), settings.localized(old), settings.localized(new))
}

func onOff(_ value: Bool) -> String { value ? "On" : "Off" }

extension SettingsStore {
    var presetPicture: PresetPicture {
        get {
            PresetPicture(resolution: upscaleMultiplier, fxaa: fxaa, casMode: casMode, upscaler: upscaler,
                          shaders: shaderChainEnabled, tvShader: tvShader,
                          detail: PresetDetail(anisotropy: maxAnisotropy, textureUpscale: textureUpscale),
                          kept: PresetDetail(anisotropy: presetKeptAnisotropy,
                                             textureUpscale: presetKeptTextureUpscale))
        }
        set {
            // Only what differs: each of these writes can make the renderer reload.
            let old = presetPicture
            if newValue.kept != old.kept {
                presetKeptAnisotropy = newValue.kept.anisotropy
                presetKeptTextureUpscale = newValue.kept.textureUpscale
            }
            if newValue.resolution != old.resolution { upscaleMultiplier = newValue.resolution }
            if newValue.fxaa != old.fxaa { fxaa = newValue.fxaa }
            if newValue.casMode != old.casMode { casMode = newValue.casMode }
            if newValue.upscaler != old.upscaler { upscaler = newValue.upscaler }
            if newValue.shaders != old.shaders { shaderChainEnabled = newValue.shaders }
            if newValue.tvShader != old.tvShader { tvShader = newValue.tvShader }
            if newValue.detail.anisotropy != old.detail.anisotropy { maxAnisotropy = newValue.detail.anisotropy }
            if newValue.detail.textureUpscale != old.detail.textureUpscale {
                textureUpscale = newValue.detail.textureUpscale
            }
        }
    }
}

enum BuiltInSettingsPreset: String, CaseIterable, Identifiable {
    case defaultPreset = "Default"
    case ultraQuality = "Ultra Quality"
    case highQuality = "High Quality"
    case highQuality30FPS = "High Quality 30 FPS"
    case performance = "Performance"
    case ultraPerformance = "Ultra Performance"

    static let resetMessage = "This resets every setting: emulator, graphics, audio, controls, pad layout, appearance, network and language. Games, BIOS files, memory cards, skins, saved themes and accounts stay."

    var id: String { rawValue }

    var summary: String {
        switch self {
        case .defaultPreset: "Resets all settings."
        case .ultraQuality: "2x resolution, smooth edges, sharpening."
        case .highQuality: "1x resolution, smooth edges, sharpening."
        case .highQuality30FPS: "1.5x resolution, for games that run at 30 FPS."
        case .performance: "At most 1x resolution, effects and extra detail off."
        case .ultraPerformance: "At most 0.75x resolution, effects and extra detail off."
        }
    }

    func picture(from current: PresetPicture) -> PresetPicture {
        switch self {
        case .defaultPreset: PresetPicture()
        case .ultraQuality: Self.quality(current, resolution: 2)
        case .highQuality: Self.quality(current, resolution: 1)
        case .highQuality30FPS: Self.quality(current, resolution: 1.5)
        case .performance: Self.fast(current, resolution: 1)
        case .ultraPerformance: Self.fast(current, resolution: 0.75)
        }
    }

    /// Never up: somebody below the limit would get a slower game.
    private static func fast(_ current: PresetPicture, resolution: Float) -> PresetPicture {
        var picture = PresetPicture(resolution: min(current.resolution, resolution),
                                    detail: current.detail, kept: current.kept)
        let limit = PresetDetail()
        for key in PresetDetail.all where current.detail[keyPath: key] > limit[keyPath: key] {
            picture.kept[keyPath: key] = current.detail[keyPath: key]
            picture.detail[keyPath: key] = limit[keyPath: key]
        }
        return picture
    }

    private static func quality(_ current: PresetPicture, resolution: Float) -> PresetPicture {
        var picture = current
        picture.resolution = resolution
        picture.fxaa = true
        if picture.casMode == 0 { picture.casMode = 1 }
        let limit = PresetDetail()
        // A value changed since the fast preset is the player's own, so it stays.
        for key in PresetDetail.all where current.detail[keyPath: key] == limit[keyPath: key] {
            picture.detail[keyPath: key] = current.kept[keyPath: key]
        }
        picture.kept = limit
        return picture
    }

    /// Default resets far more than the picture, so it never counts as a match.
    @MainActor
    func matches(settings: SettingsStore = .shared) -> Bool {
        let current = settings.presetPicture
        var applied = picture(from: current)
        applied.kept = current.kept
        return self != .defaultPreset && applied == current
    }

    /// Below 0.75x both Performance presets match; the later, stricter one is the one shown.
    @MainActor
    static func active(settings: SettingsStore = .shared) -> BuiltInSettingsPreset? {
        allCases.last { $0.matches(settings: settings) }
    }

    @MainActor
    func apply(
        settings: SettingsStore = .shared,
        skinLibrary: VPadSkinLibraryStore = .shared
    ) {
        if self == .defaultPreset {
            settings.resetAllDefaults()
            skinLibrary.selectSkin(id: VirtualPadSkin.armsx2Refresh.descriptorID)
            settings.controller.virtualPadSkin = .armsx2Refresh
            ARMSX2Bridge.flushINISettings()
            return
        }
        settings.presetPicture = picture(from: settings.presetPicture)
    }
}

/// Built-in presets named by imported files, waiting for the player's yes.
struct FoundPresets {
    let settings: [BuiltInSettingsPreset]
    let dynamicControls: [BuiltInDynamicControlPreset]

    init(named names: Set<String> = []) {
        let names = Set(names.map { $0.trimmingCharacters(in: .whitespacesAndNewlines).lowercased() })
        settings = BuiltInSettingsPreset.allCases.filter { names.contains($0.rawValue.lowercased()) }
        dynamicControls = BuiltInDynamicControlPreset.allCases.filter { names.contains($0.rawValue.lowercased()) }
    }

    var isEmpty: Bool { settings.isEmpty && dynamicControls.isEmpty }
    var resetsEverything: Bool { settings.contains(.defaultPreset) }

    /// What the player is asked about, with `old` as the picture before and `start` as the one
    /// these presets begin from.
    @MainActor
    func changes(from old: PresetPicture, startingAt start: PresetPicture) -> [String] {
        let store = SettingsStore.shared
        let end = settings.reduce(start) { $1.picture(from: $0) }
        var lines: [String] = []
        if resetsEverything { lines.append(store.localized(BuiltInSettingsPreset.resetMessage)) }
        lines += old.changes(to: end)
        // Default puts the Dynamic Controls back as well, so a match now says nothing then.
        lines += dynamicControls.filter { resetsEverything || !$0.isActive() }.map {
            String(format: store.localized("Dynamic Controls preset: %@"), store.localized($0.rawValue))
        }
        return lines
    }

    @MainActor
    func apply() {
        settings.forEach { $0.apply() }
        dynamicControls.forEach { $0.apply() }
    }
}

enum BuiltInDynamicControlPreset: String, CaseIterable, Identifiable {
    case defaultPreset = "Default"
    case mgs3 = "MGS 3"
    case classicFirstPersonShooter = "Classic First Person Shooter"

    var id: String { rawValue }

    var summary: String {
        switch self {
        case .defaultPreset:
            return "Restores the Dynamic Control switches managed by presets while preserving sensitivities and button assignments."
        case .mgs3:
            return "Enables Dynamic Thumbsticks, Swipe Camera, right-thumbstick actions, the aiming crosshair, and Double Tap to Hold Aim."
        case .classicFirstPersonShooter:
            return "Configures responsive swipe aiming, adaptive swipe-to-stick conversion, right-thumbstick actions, automatic fire, and the reactive aiming crosshair for classic first-person shooters."
        }
    }

    @MainActor
    func isActive(settings: SettingsStore.DynamicThumbsticks = SettingsStore.shared.dynamicThumbsticks) -> Bool {
        func matches(_ lhs: Double, _ rhs: Double) -> Bool {
            abs(lhs - rhs) < 0.0001
        }

        switch self {
        case .defaultPreset:
            return settings.legacyThumbsticks &&
                !settings.dynamicThumbsticks &&
                !settings.swipeCamera &&
                !settings.rightThumbstickActionsEnabled &&
                !settings.dynamicCrosshairEnabled &&
                !settings.doubleTapToHoldAim
        case .mgs3:
            return settings.dynamicThumbsticks &&
                settings.swipeCamera &&
                settings.rightThumbstickActionsEnabled &&
                settings.dynamicCrosshairEnabled &&
                settings.doubleTapToHoldAim
        case .classicFirstPersonShooter:
            return !settings.legacyThumbsticks &&
                settings.dynamicThumbsticks &&
                settings.swipeCamera &&
                !settings.gyroscopeCamera &&
                settings.leftInstantDeadzoneEnabled &&
                matches(settings.leftNegativeDeadzone, -0.08) &&
                settings.rightInstantDeadzoneEnabled &&
                matches(settings.rightNegativeDeadzone, -0.14) &&
                matches(settings.leftThumbstickAreaScale, 1) &&
                matches(settings.rightThumbstickAreaScale, 1.75) &&
                settings.convertSwipeToDynamicJoystick &&
                matches(settings.convertIntoDynamicThumbstickThreshold, 1) &&
                matches(settings.pullingBackDistance, 0.05) &&
                matches(settings.movementSensitivity, 1) &&
                matches(settings.lookSensitivity, 1) &&
                matches(settings.swipeSensitivity, 0.28) &&
                matches(settings.swipeHorizontalSensitivity, 1) &&
                matches(settings.swipeVerticalSensitivity, 1) &&
                !settings.swipeSensitivityWhileAimingEnabled &&
                matches(settings.swipeSensitivityWhileAiming, 0.28) &&
                matches(settings.swipeHorizontalSensitivityWhileAiming, 1) &&
                matches(settings.swipeVerticalSensitivityWhileAiming, 1) &&
                settings.swipeSensitivityWhileNotAimingEnabled &&
                matches(settings.swipeSensitivityWhileNotAiming, 0.75) &&
                matches(settings.swipeHorizontalSensitivityWhileNotAiming, 1) &&
                matches(settings.swipeVerticalSensitivityWhileNotAiming, 1) &&
                !settings.leftThumbstickActionsEnabled &&
                settings.rightThumbstickActionsEnabled &&
                settings.rightAimButton == .leftShoulder &&
                settings.rightFireButton == .rightShoulder &&
                settings.rightHoldFireButton == .rightShoulder &&
                settings.dynamicCrosshairEnabled &&
                settings.showCrosshairWhileHoldingSwipe &&
                matches(settings.swipeCrosshairHideDelay, 0.5) &&
                settings.triggerButtonWhenUnholdingSwipe == -1 &&
                matches(settings.dynamicCrosshairSize, 32) &&
                matches(settings.dynamicCrosshairOpacity, 0.70) &&
                settings.dynamicCrosshairType == .fourBoxes &&
                settings.dynamicCrosshairAnimation == .reactive &&
                matches(settings.thumbstickRadius, 52) &&
                matches(settings.deadZone, 0.08) &&
                matches(settings.thumbstickOpacity, 0.72) &&
                matches(settings.baseOpacity, 0.20) &&
                matches(settings.trailOpacity, 0.10) &&
                settings.activationHaptics &&
                !settings.holdAimWhileSwipe &&
                !settings.doubleTapToHoldAim &&
                settings.singleTapActionOnNonAimMode &&
                settings.actionsOnNonAimMode &&
                matches(settings.aimReleaseDelay, 1.25) &&
                matches(settings.doubleTapWindow, 0.28) &&
                settings.tapToFire &&
                matches(settings.tapMaximumDuration, 0.18) &&
                matches(settings.tapTravelTolerance, 12) &&
                settings.rapidTapFireEnabled &&
                matches(settings.rapidTapWindow, 0.28) &&
                settings.rapidTapActivationCount == 2 &&
                matches(settings.automaticFireInterval, 0.12) &&
                settings.extendFireWhileDragging &&
                settings.releaseFireWhenTouchEnds &&
                matches(settings.fireReleaseDelay, 0)
        }
    }

    @MainActor
    func apply(settings: SettingsStore.DynamicThumbsticks = SettingsStore.shared.dynamicThumbsticks) {
        switch self {
        case .defaultPreset:
            settings.setLegacyThumbsticks(true)
            settings.swipeCamera = false
            settings.rightThumbstickActionsEnabled = false
            settings.dynamicCrosshairEnabled = false
            settings.setDoubleTapToHoldAim(false)
        case .mgs3:
            settings.setDynamicThumbsticks(true)
            settings.swipeCamera = true
            settings.rightThumbstickActionsEnabled = true
            settings.dynamicCrosshairEnabled = true
            settings.setDoubleTapToHoldAim(true)
        case .classicFirstPersonShooter:
            settings.setDynamicThumbsticks(true)
            settings.swipeCamera = true
            settings.gyroscopeCamera = false

            settings.leftInstantDeadzoneEnabled = true
            settings.leftNegativeDeadzone = -0.08
            settings.rightInstantDeadzoneEnabled = true
            settings.rightNegativeDeadzone = -0.14
            settings.leftThumbstickAreaScale = 1
            settings.rightThumbstickAreaScale = 1.75
            settings.convertSwipeToDynamicJoystick = true
            settings.setConvertIntoDynamicThumbstickThreshold(1)
            settings.setPullingBackDistance(0.05)

            settings.movementSensitivity = 1
            settings.lookSensitivity = 1
            settings.swipeSensitivity = 0.28
            settings.swipeHorizontalSensitivity = 1
            settings.swipeVerticalSensitivity = 1
            settings.swipeSensitivityWhileAimingEnabled = false
            settings.swipeSensitivityWhileAiming = 0.28
            settings.swipeHorizontalSensitivityWhileAiming = 1
            settings.swipeVerticalSensitivityWhileAiming = 1
            settings.swipeSensitivityWhileNotAimingEnabled = true
            settings.swipeSensitivityWhileNotAiming = 0.75
            settings.swipeHorizontalSensitivityWhileNotAiming = 1
            settings.swipeVerticalSensitivityWhileNotAiming = 1

            settings.leftThumbstickActionsEnabled = false
            settings.rightThumbstickActionsEnabled = true
            settings.rightAimButton = .leftShoulder
            settings.rightFireButton = .rightShoulder
            settings.rightHoldFireButton = .rightShoulder

            settings.dynamicCrosshairEnabled = true
            settings.showCrosshairWhileHoldingSwipe = true
            settings.swipeCrosshairHideDelay = 0.5
            settings.triggerButtonWhenUnholdingSwipe = -1
            settings.dynamicCrosshairSize = 32
            settings.dynamicCrosshairOpacity = 0.70
            settings.dynamicCrosshairType = .fourBoxes
            settings.dynamicCrosshairAnimation = .reactive

            settings.thumbstickRadius = 52
            settings.deadZone = 0.08
            settings.thumbstickOpacity = 0.72
            settings.baseOpacity = 0.20
            settings.trailOpacity = 0.10
            settings.activationHaptics = true

            settings.setHoldAimWhileSwipe(false)
            settings.setDoubleTapToHoldAim(false)
            settings.singleTapActionOnNonAimMode = true
            settings.setActionsOnNonAimMode(true)
            settings.aimReleaseDelay = 1.25
            settings.doubleTapWindow = 0.28
            settings.tapToFire = true
            settings.tapMaximumDuration = 0.18
            settings.tapTravelTolerance = 12
            settings.rapidTapFireEnabled = true
            settings.rapidTapWindow = 0.28
            settings.rapidTapActivationCount = 2
            settings.automaticFireInterval = 0.12
            settings.extendFireWhileDragging = true
            settings.releaseFireWhenTouchEnds = true
            settings.fireReleaseDelay = 0
        }
        PadLayoutPresetStore.shared.followGlobalStickMode()
    }
}
