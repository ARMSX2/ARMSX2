// AppearanceSettingsView.swift — theme and background up front, the rest one page down
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceSettingsView: View {
    enum PresentedControllerColour: String, Identifiable {
        case accent
        case focusBox
        case text
        case focusedText
        case textShadow
        case focusedTextShadow
        case secondary = "secondary-text-colour"
        case critical = "critical-text-colour"
        case tabTitle = "tab-titles-colour"
        case tabSubtitle = "tab-subtitles-colour"
        case bottomTab = "bottom-tab-bar-colour"
        case bottomTabUnselected = "bottom-tab-bar-unselected-colour"
        case cardTitle = "card-titles-colour"
        case contextMenu = "context-menu-colour"
        case importActions = "import-actions-colour"
        case toolbar = "toolbar-icons-colour"
        case orbs = "focus-orb-colours"

        var id: String { rawValue }
    }

    @State private var settings = SettingsStore.shared
    @State private var frameRates = UIFrameRateSettings.shared
    @State private var themeGallery = ThemeGalleryStore.shared
    @State private var dynamicPreferences = SettingsStore.shared.appearance.dynamicAppearancePreferences
    @State private var showsGallery = false
    @State private var presentedControllerColour: PresentedControllerColour?
    @Environment(\.controllerAccessibilityNavigationActive)
    private var controllerNavigationActive
    @Environment(\.menuControllerInputRouter)
    private var controllerInput

    var body: some View {
        SettingsForm(order: Self.mainOrder) {
            SettingsGroup("Theme") {
                themePresetRow
                SettingsButton("Theme Gallery", id: "settings.appearance.theme-gallery",
                               icon: "square.grid.2x2", line: "Try themes with a live preview",
                               info: "Browse the built-in themes with a live preview before you apply one.") {
                    showsGallery = true
                }
                AppearanceColourSections(part: .accent, presentedControllerColour: $presentedControllerColour)
                SettingsToggle("Dark Settings", id: "settings.appearance.dark-settings-rows",
                               isOn: Bindable(settings.appearance).darkSettingsRows,
                               line: "Dark rows instead of clear glass.",
                               info: "Settings rows get a dark background instead of clear glass, which is easier to read over a bright background.",
                               default: false)
            }

            SettingsGroup("Background") {
                AppearanceOwnPictureRow()
                DynamicBackgroundAppearanceSections(preferences: $dynamicPreferences)
            }

            SettingsGroup("More") {
                SettingsLink(.appearanceBackground, id: "settings.appearance.background-options",
                             line: "Pictures, fit, quality, particles")
                SettingsLink(.appearanceThemes, id: "settings.appearance.my-themes",
                             line: "Save, share, import")
                SettingsLink(.appearanceColours, id: "settings.appearance.colours")
                SettingsLink(.appearanceGlass, id: "settings.appearance.glass")
                SettingsLink(.appearanceNavigation, id: "settings.appearance.navigation",
                             line: "Focus box, orbs, animation")
                SettingsPicker("Refresh Rate", id: "settings.appearance.refresh-rate",
                               selection: $frameRates.refreshChoice,
                               options: UIRefreshChoice.allCases.map { (id: $0, title: $0.title) },
                               line: "How smooth menus and backgrounds move.",
                               info: "Battery saves power. Smooth uses your screen's top rate. Low Power Mode and heat can lower it.",
                               default: .balanced)
            }

            SettingsGroup(note: "Keeps your saved themes.") {
                ConfirmedSettingsResetButton(
                    settings.localized("Reset Appearance to Defaults"),
                    confirmationTitle: settings.localized("Reset Appearance?"),
                    confirmationMessage: settings.localized("This restores the stock background, theme, colours, focus effects, and interface presentation. Saved themes are kept."),
                    completionMessage: settings.localized("Defaults Restored")
                ) {
                    resetAppearance()
                }
                .uiCriticalForegroundStyle()
                .settingsRow("settings.appearance.reset")
            }
        }
        .background {
            ControllerRightStickScrollTarget(
                controllerInput: controllerInput,
                axes: .vertical,
                priority: 250,
                isEnabled: controllerNavigationActive,
                searchesNearbyScrollViews: true
            )
            .id("settings.appearance-scroll")
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .allowsHitTesting(false)
            .accessibilityHidden(true)
        }
        .navigationTitle(settings.localized("Appearance"))
        .navigationBarTitleDisplayMode(.inline)
        .sheet(isPresented: $showsGallery) {
            ThemeGalleryView(controllerInput: controllerInput)
                .presentationDetents([.large])
        }
        .appearanceCustomColourSheet($presentedControllerColour)
        .onAppear {
            dynamicPreferences = settings.appearance.dynamicAppearancePreferences
        }
        .onChange(of: settings.appearance.dynamicAppearancePreferences) { _, preferences in
            dynamicPreferences = preferences
        }
        .onDisappear {
            ThemeGalleryStore.shared.preserveCustomTheme(settings.appearance)
        }
    }

    private var themePresetRow: some View {
        HStack(spacing: 8) {
            Picker(selection: themeSelectionBinding) {
                ForEach(themeSelections) { selection in
                    Text(settings.localized(themeGallery.title(for: selection)))
                        .tag(selection)
                }
            } label: {
                Text(settings.localized("Theme Presets"))
            }
            .pickerStyle(.menu)
            .settingsMenuTint()
            .buttonStyle(.plain)
            .frame(maxWidth: .infinity, alignment: .leading)

            SettingsValueStepButtons(
                previousAccessibilityLabel: settings.localized("Previous Theme"),
                nextAccessibilityLabel: settings.localized("Next Theme"),
                canSelectPrevious: canSelectPreviousTheme,
                canSelectNext: canSelectNextTheme,
                selectPrevious: { moveTheme(by: -1) },
                selectNext: { moveTheme(by: 1) }
            )
        }
        .controllerAccessibilityOptionsPickerTarget(
            id: nil,
            label: settings.localized("Theme Presets"),
            selection: themeSelectionBinding,
            options: themeSelections.map {
                (id: $0, title: settings.localized(themeGallery.title(for: $0)))
            }
        )
        .settingsRow("settings.appearance.ui-theme-preset")
    }

    private var themeSelections: [AppearanceThemeSelection] {
        themeGallery.orderedSelections
    }

    private var themeSelectionBinding: Binding<AppearanceThemeSelection> {
        Binding(
            get: { themeGallery.currentSelection(for: settings.appearance) },
            set: { selection in
                var transaction = Transaction()
                transaction.animation = nil
                withTransaction(transaction) {
                    // Publish a preset's colours and renderer settings in one nonanimated transaction.
                    themeGallery.apply(selection, to: settings.appearance)
                    dynamicPreferences = settings.appearance.dynamicAppearancePreferences
                }
            }
        )
    }

    private var selectedThemeIndex: Int? {
        themeSelections.firstIndex(of: themeSelectionBinding.wrappedValue)
    }

    private var canSelectPreviousTheme: Bool {
        guard let selectedThemeIndex else { return false }
        return selectedThemeIndex > themeSelections.startIndex
    }

    private var canSelectNextTheme: Bool {
        guard let selectedThemeIndex else { return false }
        return selectedThemeIndex
            < themeSelections.index(
                before: themeSelections.endIndex
            )
    }

    private func moveTheme(by offset: Int) {
        guard let selectedThemeIndex else { return }
        let themes = themeSelections
        let nextIndex = min(
            max(selectedThemeIndex + offset, themes.startIndex),
            themes.index(before: themes.endIndex)
        )
        guard nextIndex != selectedThemeIndex else { return }
        themeSelectionBinding.wrappedValue = themes[nextIndex]
        UISelectionFeedbackGenerator().selectionChanged()
    }

    private func resetAppearance() {
        settings.resetAppearanceDefaults()
        settings.appearance.markAppearanceUserModified()
        dynamicPreferences = settings.appearance.dynamicAppearancePreferences
    }
}

/// Each page's controller order, top to bottom.
extension AppearanceSettingsView {
    static let mainOrder = [
        "settings.appearance.ui-theme-preset",
        "settings.appearance.theme-gallery",
        "settings.appearance.accent-colour",
        "settings.appearance.accent-colour.custom",
        "settings.appearance.dark-settings-rows",
        "settings.appearance.primary-background",
        "settings.appearance.dynamic-background",
        "settings.appearance.background-style",
        "settings.appearance.background-dim",
        "settings.appearance.background-options",
        "settings.appearance.my-themes",
        "settings.appearance.colours",
        "settings.appearance.glass",
        "settings.appearance.navigation",
        "settings.appearance.refresh-rate",
        "settings.appearance.reset",
    ]

    static let backgroundOrder = [
        "settings.appearance.landscape-background",
        "settings.appearance.portrait-fit-mode",
        "settings.appearance.landscape-fit-mode",
        "settings.appearance.mute-video",
        "settings.appearance.show-in-bios",
        "settings.appearance.show-in-settings",
        "settings.appearance.original-full-quality-live-wallpapers",
        "settings.appearance.lightweight-quality-hot-temperature",
        "settings.appearance.dynamic-wallpaper-resolution",
        "settings.appearance.dynamic-face-button-resolution",
        "settings.appearance.dynamic-face-button-amount",
        "settings.appearance.dynamic-particle-amount",
        "settings.appearance.colours-effects",
    ]

    static let themesOrder = [
        "settings.appearance.save-custom-theme",
        "settings.appearance.share-theme",
        "settings.appearance.import-theme",
    ]

    static let coloursOrder = [
        "text-colour", "secondary-text-colour", "critical-text-colour", "tab-titles-colour",
        "tab-subtitles-colour", "bottom-tab-bar-colour", "bottom-tab-bar-unselected-colour",
        "card-titles-colour", "context-menu-colour", "import-actions-colour", "toolbar-icons-colour",
    ].flatMap { ["settings.appearance.\($0)", "settings.appearance.\($0).custom"] } + [
        "settings.appearance.text-shadow-strength",
        "settings.appearance.text-shadow-colour",
        "settings.appearance.text-shadow-colour.custom",
    ]

    static let glassOrder = [
        "settings.appearance.clear-liquid-glass",
        "settings.appearance.game-card-zoom",
        "settings.appearance.favorite-glowing-effect",
        "settings.appearance.game-menu-cover-colours",
        "settings.appearance.hide-intro-status-bar",
        "settings.appearance.hide-menu-status-bar",
        "settings.appearance.hide-gameplay-status-bar",
    ]

    static let navigationOrder = [
        "settings.appearance.ask-controller-navigation",
        "settings.appearance.ask-touch-navigation",
        "settings.appearance.theme-triggers",
        "settings.appearance.focused-text-colour",
        "settings.appearance.focused-text-colour.custom",
        "settings.appearance.focused-text-shadow-strength",
        "settings.appearance.focused-text-shadow-colour",
        "settings.appearance.focused-text-shadow-colour.custom",
        "settings.appearance.controller-navigation-depth-effect",
        "settings.appearance.focus-box-style",
        "settings.appearance.navigation-focus-animation",
        "settings.appearance.navigation-focus-animation-preview",
        "settings.appearance.focus-box-colours",
        "settings.appearance.focus-box-colours.custom",
        "settings.appearance.focus-box-animation-speed",
        "settings.appearance.focus-box-glow",
        "settings.appearance.focus-orbs",
        "settings.appearance.focus-orb-colours",
        "settings.appearance.focus-orb-colours.custom",
    ]
}
