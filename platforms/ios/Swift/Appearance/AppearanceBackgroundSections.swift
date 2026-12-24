// AppearanceBackgroundSections.swift — own pictures, fit mode and where the background shows
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceOwnPictureRow: View {
    @State private var settings = SettingsStore.shared
    @State private var showPrimaryPicker = false

    var body: some View {
        HStack(spacing: 10) {
            BackgroundAssetRow(
                title: settings.localized("Own Picture"),
                asset: settings.appearance.backgroundPrimaryAsset,
                glyph: "rectangle.portrait",
                caption: settings.localized("Your picture or video.")
            ) { showPrimaryPicker = true }
            SettingsInfoButton(
                title: "Own Picture",
                text: "Used in portrait, and in landscape if no landscape picture is set. Picking one turns the moving background off."
            )
        }
        .modifier(BackgroundSourcePicker(isPresented: $showPrimaryPicker, role: .primary, existingAsset: { settings.appearance.backgroundPrimaryAsset }) { updatePrimary($0) })
        .settingsRow("settings.appearance.primary-background")
    }

    private func updatePrimary(_ asset: BackgroundAsset?) {
        settings.appearance.beginCustomThemeEditing()
        if asset == nil { BackgroundStorage.remove(settings.appearance.backgroundPrimaryAsset) }
        if asset != nil { settings.appearance.dynamicBackgroundsEnabled = false }
        settings.appearance.backgroundPrimaryAsset = asset
        settings.appearance.matchDimToPictures()
    }
}

struct AppearanceBackgroundSections: View, AppearanceSettingsEditing {
    @State private var settings = SettingsStore.shared
    @State private var showLandscapePicker = false
    private var primary: BackgroundAsset? { settings.appearance.backgroundPrimaryAsset }
    private var landscape: BackgroundAsset? { settings.appearance.backgroundLandscapeAsset }

    var body: some View {
        SettingsGroup("Pictures") {
            BackgroundAssetRow(
                title: settings.localized("Landscape Background"),
                asset: settings.appearance.backgroundLandscapeAsset,
                glyph: "rectangle",
                caption: settings.localized("Only used in landscape.")
            ) { showLandscapePicker = true }
            .modifier(BackgroundSourcePicker(isPresented: $showLandscapePicker, role: .landscape, existingAsset: { settings.appearance.backgroundLandscapeAsset }) { updateLandscape($0) })
            .settingsRow("settings.appearance.landscape-background")

            if primary != nil {
                SettingsPicker("Portrait Fit Mode", id: "settings.appearance.portrait-fit-mode",
                               selection: manualBinding(for: \.appearance.backgroundFitMode), options: fitOptions,
                               info: "Fill covers the screen and may crop. Fit shows everything, with bars. Stretch fills and distorts.",
                               default: .fill)
            }
            if primary != nil || landscape != nil {
                SettingsPicker("Landscape Fit Mode", id: "settings.appearance.landscape-fit-mode",
                               selection: manualBinding(for: \.appearance.backgroundLandscapeFitMode), options: fitOptions,
                               info: "Fill covers the screen and may crop. Fit shows everything, with bars. Stretch fills and distorts.",
                               default: .fill)
            }
            if primary?.kind == .video || landscape?.kind == .video {
                SettingsToggle("Mute Video", id: "settings.appearance.mute-video",
                               isOn: manualBinding(for: \.appearance.backgroundVideoMuted),
                               info: "Silences a video background. Menu sounds still play.",
                               default: true)
            }
        }

        SettingsGroup {
            SettingsToggle("Tilt With the Device", id: "settings.appearance.background-tilt",
                           isOn: Bindable(settings.appearance).backgroundTilts,
                           info: "Moves the background a little as you tilt the device, which gives it depth. Reduce Motion and Low Power Mode turn it off.",
                           default: false)
            if settings.appearance.backgroundTilts {
                NumberRow(.backgroundTiltStrength, value: Bindable(settings.appearance).backgroundTiltStrength, settings: settings)
                    .settingsRow("settings.appearance.background-tilt-strength", info: "How far the background moves.")
            }
        }

        SettingsGroup("Show Background In") {
            SettingsToggle("BIOS", id: "settings.appearance.show-in-bios",
                           isOn: manualBinding(for: \.appearance.backgroundEnabledInBIOS),
                           info: "The background always shows behind Games.", default: true)
            SettingsToggle("Settings", id: "settings.appearance.show-in-settings",
                           isOn: manualBinding(for: \.appearance.backgroundEnabledInSettings),
                           info: "Shows the background behind the Settings pages too.",
                           default: true)
        }
    }

    private var fitOptions: [(id: BackgroundFitMode, title: String)] {
        BackgroundFitMode.allCases.map { mode in
            switch mode {
            case .fill: return (id: mode, title: "Fill")
            case .fit: return (id: mode, title: "Fit")
            case .stretch: return (id: mode, title: "Stretch")
            }
        }
    }

    private func updateLandscape(_ asset: BackgroundAsset?) {
        settings.appearance.beginCustomThemeEditing()
        if asset == nil { BackgroundStorage.remove(settings.appearance.backgroundLandscapeAsset) }
        if asset != nil { settings.appearance.dynamicBackgroundsEnabled = false }
        settings.appearance.backgroundLandscapeAsset = asset
        settings.appearance.matchDimToPictures()
    }
}
