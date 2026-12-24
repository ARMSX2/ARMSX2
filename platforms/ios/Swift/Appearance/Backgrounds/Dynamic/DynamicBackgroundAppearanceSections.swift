// DynamicBackgroundAppearanceSections.swift — moving background, its quality and effects
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit

struct DynamicBackgroundAppearanceSections: View {
    @State private var settings = SettingsStore.shared
    @Binding var preferences: DynamicAppearancePreferences
    @State private var paletteTarget: ThemePaletteTarget = .shared
    @State private var showsPaletteEditor = false
    @State private var isShowingBackgroundOnly = false

    var body: some View {
        Group {
            // Like the other appearance controls, this marks the choice as the player's,
            // so the automatic no-JIT theme leaves it alone.
            SettingsToggle("Use Dynamic Background", id: "settings.appearance.dynamic-background", isOn: Binding(
                get: { settings.appearance.dynamicBackgroundsEnabled },
                set: { enabled in
                    settings.appearance.beginCustomThemeEditing()
                    settings.appearance.dynamicBackgroundsEnabled = enabled
                    settings.appearance.matchDimToPictures()
                }
            ), line: "Moving background.",
                           info: "An animated background drawn live. Uses a little more battery than a picture. When off, your theme stays as a still picture.",
                           default: true)

            HStack(spacing: 8) {
                Picker(
                    settings.localized("Background Style"),
                    selection: styleBinding
                ) {
                    ForEach(DynamicBackgroundStyle.allCases) { style in
                        Label(
                            settings.localized(style.title),
                            systemImage: style.systemImage
                        )
                        .tag(style)
                    }
                }
                .pickerStyle(.menu)
                .settingsMenuTint()
                .buttonStyle(.plain)
                .frame(maxWidth: .infinity, alignment: .leading)

                SettingsValueStepButtons(
                    previousAccessibilityLabel: settings.localized(
                        "Previous Background Style"
                    ),
                    nextAccessibilityLabel: settings.localized(
                        "Next Background Style"
                    ),
                    canSelectPrevious: canSelectPreviousStyle,
                    canSelectNext: canSelectNextStyle,
                    selectPrevious: { moveStyle(by: -1) },
                    selectNext: { moveStyle(by: 1) }
                )
            }
            .padding(.vertical, 6)
            .controllerAccessibilityOptionsPickerTarget(
                id: nil,
                label: settings.localized("Background Style"),
                selection: styleBinding,
                options: DynamicBackgroundStyle.allCases.map {
                    (id: $0, title: settings.localized($0.title))
                }
            )
            .settingsRow("settings.appearance.background-style")

            SettingsButton("Colours & Effects", id: "settings.appearance.colours-effects",
                           icon: "paintpalette.fill", line: paletteSummary,
                           info: "Colours, ribbons, particles, motion and each background's own controls.") {
                showsPaletteEditor = true
            }
            .sheet(isPresented: $showsPaletteEditor, onDismiss: paletteEditorDidDismiss) {
                ThemePaletteEditor(
                    target: $paletteTarget, preferences: $preferences,
                    isShowingBackgroundOnly: $isShowingBackgroundOnly,
                    dynamicBackground: preferences.dynamicBackground,
                    onSaveAppearance: saveDynamicAppearance
                )
                .presentationDetents([.large])
            }

            SettingsLink(.appearanceBackground, id: "settings.appearance.background-options",
                         line: "Pictures, fit, quality, particles")

            NumberRow(
                .backgroundDim,
                value: Binding(
                    get: { settings.appearance.backgroundDim },
                    set: { value in
                        settings.appearance.beginCustomThemeEditing()
                        settings.appearance.backgroundDim = value
                    }
                ),
                settings: settings
            )
            .settingsRow("settings.appearance.background-dim", line: "Darkens the background.",
                         info: "Darkens the background so text on top is easier to read.")
        }
    }

    private var paletteSummary: String {
        "\(settings.localized(preferences.sharedPalette.title)) · \(settings.localized(preferences.ribbonPalette.title))"
    }

    private func saveDynamicAppearance() {
        settings.appearance.beginCustomThemeEditing()
        settings.appearance.dynamicAppearancePreferences = preferences
    }

    private func paletteEditorDidDismiss() {
        isShowingBackgroundOnly = false
        preferences = settings.appearance.dynamicAppearancePreferences
    }

    private var styleBinding: Binding<DynamicBackgroundStyle> {
        Binding(
            get: { preferences.dynamicBackground },
            set: { style in
                selectStyle(style)
            }
        )
    }

    private var selectedStyleIndex: Int? {
        DynamicBackgroundStyle.allCases.firstIndex(
            of: preferences.dynamicBackground
        )
    }

    private var canSelectPreviousStyle: Bool {
        guard let selectedStyleIndex else { return false }
        return selectedStyleIndex > DynamicBackgroundStyle.allCases.startIndex
    }

    private var canSelectNextStyle: Bool {
        guard let selectedStyleIndex else { return false }
        return selectedStyleIndex
            < DynamicBackgroundStyle.allCases.index(
                before: DynamicBackgroundStyle.allCases.endIndex
            )
    }

    private func moveStyle(by offset: Int) {
        guard let selectedStyleIndex else { return }
        let styles = DynamicBackgroundStyle.allCases
        let nextIndex = min(
            max(selectedStyleIndex + offset, styles.startIndex),
            styles.index(before: styles.endIndex)
        )
        guard nextIndex != selectedStyleIndex else { return }
        selectStyle(styles[nextIndex])
    }

    private func selectStyle(_ style: DynamicBackgroundStyle) {
        guard style != preferences.dynamicBackground else { return }
        settings.appearance.beginCustomThemeEditing()

        if style == .playStation3XMBByMart,
           !preferences.hasSelectedPlayStation3XMBByMart {
            if !preferences.isPlayStation3XMBPresetExplicit {
                preferences.particleSettings.playStation3XMB.gradientPreset = .theme
            }
            preferences.hasSelectedPlayStation3XMBByMart = true
        }

        preferences.dynamicBackground = style
        settings.appearance.dynamicAppearancePreferences = preferences
        UISelectionFeedbackGenerator().selectionChanged()
    }
}

struct DynamicBackgroundQualitySections: View {
    @State private var settings = SettingsStore.shared
    @State private var frameRates = UIFrameRateSettings.shared

    var body: some View {
        let fullQuality = frameRates.usesOriginalFullQualityLiveWallpapers
        let offLine = fullQuality ? "Off while Full Quality is on." : nil

        SettingsGroup("Quality") {
            SettingsToggle("Use Original Full Quality Live Wallpapers",
                           id: "settings.appearance.original-full-quality-live-wallpapers",
                           isOn: $frameRates.usesOriginalFullQualityLiveWallpapers,
                           line: "Sharpest background, uses more battery.",
                           info: "Full resolution and all effects. The four rows below are off while this is on.",
                           default: true)
            SettingsToggle("Use Lightweight Quality On Hot Temperature",
                           id: "settings.appearance.lightweight-quality-hot-temperature",
                           isOn: $frameRates.usesLightweightQualityOnHotTemperature,
                           info: "Lowers background quality while the device is very hot.",
                           default: true)
                .disabled(!fullQuality)
            SettingsPicker("Live Wallpaper Resolution", id: "settings.appearance.dynamic-wallpaper-resolution",
                           selection: $frameRates.dynamicWallpaperResolution, options: resolutionOptions,
                           line: offLine, info: "Lower values save power.", default: .sixth)
                .disabled(fullQuality)
            SettingsPicker("Face Button Resolution", id: "settings.appearance.dynamic-face-button-resolution",
                           selection: $frameRates.dynamicFaceButtonResolution, options: resolutionOptions,
                           line: offLine,
                           info: "How sharp the floating button shapes are drawn. Lower values save power.",
                           default: .performance)
                .disabled(fullQuality)
            NumberRow(
                settings.localized("Face Button Amount Percentage"),
                value: $frameRates.dynamicFaceButtonAmount,
                in: UIFrameRateSettings.dynamicFaceButtonAmountRange,
                format: .unitPercent, step: 0.05, icon: "gamecontroller.fill",
                default: 0.75, settings: settings
            )
            .disabled(fullQuality)
            .settingsRow("settings.appearance.dynamic-face-button-amount", line: offLine,
                         info: "How many floating button shapes the background shows.")
            NumberRow(
                settings.localized("Particle Amount"),
                value: $frameRates.dynamicParticleAmount,
                in: UIFrameRateSettings.dynamicParticleAmountRange,
                format: .unitPercent, step: 0.05, icon: "sparkles",
                default: 0.5, settings: settings
            )
            .disabled(fullQuality)
            .settingsRow("settings.appearance.dynamic-particle-amount", line: offLine,
                         info: "How many particles the background shows. Fewer save power.")
        }
    }

    private var resolutionOptions: [(id: DynamicWallpaperResolution, title: String)] {
        DynamicWallpaperResolution.allCases.map {
            (id: $0, title: $0.title)
        }
    }
}
