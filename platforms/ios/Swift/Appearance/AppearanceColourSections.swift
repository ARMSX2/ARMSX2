// AppearanceColourSections.swift — accent, text, focus box and orb colours
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceColourSections: View, AppearanceSettingsEditing {
    typealias PresentedControllerColour = AppearanceSettingsView.PresentedControllerColour
    enum Part { case accent, text, focus }

    @State private var settings = SettingsStore.shared
    let part: Part
    @Binding var presentedControllerColour: PresentedControllerColour?

    var body: some View {
        switch part {
        case .accent: accentRow
        case .text: textRows
        case .focus: focusRows
        }
    }

    private var accentRow: some View {
        colourPicker(
            "Accent Colour", id: "accent-colour",
            selection: accentPaletteBinding, options: paletteOptions,
            custom: .accent, preview: settings.appearance.controllerNavigationAccentColor
        )
    }

    private var textRows: some View {
        SettingsGroup(note: "Readable colours for labels, titles, icons and menus.") {
            colourPicker(
                "Text Colour", id: "text-colour",
                selection: textPaletteBinding, options: optionalPaletteOptions,
                custom: .text, preview: settings.appearance.controllerTextAppearance.normalColor ?? .primary
            )

            colourPicker(
                "Secondary Text Colour", id: "secondary-text-colour",
                selection: secondaryTextPaletteBinding, options: optionalPaletteOptions,
                custom: .secondary, preview: settings.appearance.controllerTextAppearance.secondaryColor ?? .secondary
            )

            colourPicker(
                "Critical Text Colour", id: "critical-text-colour",
                selection: manualBinding(for: \.appearance.controllerCriticalTextPalette), options: paletteOptions,
                custom: .critical, preview: settings.appearance.controllerCriticalTextColor
            )

            optionalRolePalettePicker(
                "Tab Titles Colours",
                id: "tab-titles-colour",
                selection: manualBinding(
                    for: \.appearance.controllerTabTitlePalette
                )
            )

            optionalRolePalettePicker(
                "Tab Sub Titles Colour",
                id: "tab-subtitles-colour",
                selection: manualBinding(
                    for: \.appearance.controllerTabSubtitlePalette
                )
            )

            optionalRolePalettePicker(
                "Bottom Tab Bar Colour",
                id: "bottom-tab-bar-colour",
                selection: manualBinding(
                    for: \.appearance.controllerBottomTabBarPalette
                )
            )

            optionalRolePalettePicker(
                "Bottom Tab Bar Unselected Colour",
                id: "bottom-tab-bar-unselected-colour",
                selection: manualBinding(
                    for: \.appearance.controllerBottomTabBarUnselectedPalette
                )
            )

            optionalRolePalettePicker(
                "Game & BIOS Card Titles Colour",
                id: "card-titles-colour",
                selection: manualBinding(
                    for: \.appearance.controllerCardTitlePalette
                )
            )

            optionalRolePalettePicker(
                "Context Menu Colour",
                id: "context-menu-colour",
                selection: manualBinding(
                    for: \.appearance.controllerContextMenuPalette
                )
            )

            optionalRolePalettePicker(
                "Import Actions Colour",
                id: "import-actions-colour",
                selection: manualBinding(
                    for: \.appearance.controllerImportActionPalette
                )
            )

            optionalRolePalettePicker(
                "Toolbar Icons Colour",
                id: "toolbar-icons-colour",
                selection: manualBinding(
                    for: \.appearance.controllerToolbarPalette
                )
            )

            NumberRow(
                settings.localized("Text Shadow Strength"),
                value: manualBinding(
                    for: \.appearance.controllerTextShadowStrength
                ),
                in: 0...1,
                format: .unitPercent,
                step: 0.05,
                icon: "textformat",
                default: 0,
                settings: settings
            )
            .settingsRow(
                "settings.appearance.text-shadow-strength",
                info: "How dark the shadow behind menu text is. Helps text stay readable on a bright background."
            )

            colourPicker(
                "Text Shadow Colour", id: "text-shadow-colour",
                selection: textShadowPaletteBinding, options: paletteOptions,
                custom: .textShadow, preview: settings.appearance.controllerTextAppearance.normalShadowColor
            )
        }
    }

    @ViewBuilder
    private var focusRows: some View {
        SettingsGroup("UI Focus Box") {
            colourPicker(
                "Text Focus Colour", id: "focused-text-colour",
                selection: focusedTextPaletteBinding, options: paletteOptions,
                custom: .focusedText, preview: settings.appearance.controllerTextAppearance.focusedColor
            )

            NumberRow(
                settings.localized("Focused Text Shadow Strength"),
                value: manualBinding(
                    for: \.appearance.controllerFocusedTextShadowStrength
                ),
                in: 0...1,
                format: .unitPercent,
                step: 0.05,
                icon: "textformat.alt",
                default: 0.1,
                settings: settings
            )
            .settingsRow(
                "settings.appearance.focused-text-shadow-strength",
                info: "How dark the shadow behind the text of the selected item is."
            )

            colourPicker(
                "Focused Text Shadow Colour", id: "focused-text-shadow-colour",
                selection: focusedTextShadowPaletteBinding, options: paletteOptions,
                custom: .focusedTextShadow, preview: settings.appearance.controllerTextAppearance.focusedShadowColor
            )

            SettingsToggle("Controller Navigation Depth Effect",
                           id: "settings.appearance.controller-navigation-depth-effect",
                           isOn: manualBinding(for: \.appearance.controllerNavigationDepthEffectEnabled),
                           info: "The selected item stands out with a slight 3D lift while you use a controller.",
                           default: true)
            SettingsPicker("UI Focus Box", id: "settings.appearance.focus-box-style",
                           selection: manualBinding(for: \.appearance.controllerFocusBoxStyle),
                           options: ControllerFocusBoxStyle.allCases.map { (id: $0, title: $0.title) },
                           info: "The frame around the item a controller has selected.")
            SettingsPicker("Navigation Focus Animation", id: "settings.appearance.navigation-focus-animation",
                           selection: manualBinding(for: \.appearance.controllerNavigationFocusAnimation),
                           options: ControllerNavigationFocusTravelStyle.allCases.map { (id: $0, title: $0.title) },
                           info: "How the focus frame moves from one item to the next.",
                           default: .easeInOut)

            NavigationFocusAnimationPreview(
                animation: settings.appearance.controllerNavigationFocusAnimation
            )
            .settingsRow(
                "settings.appearance.navigation-focus-animation-preview"
            )

            colourPicker(
                "UI Focus Box Colours", id: "focus-box-colours",
                selection: focusBoxPaletteBinding, options: paletteOptions,
                custom: .focusBox, preview: settings.appearance.controllerFocusBoxCustomColor?.color ?? settings.appearance.controllerFocusBoxPalette.semanticAccentColor
            )
            NumberRow(
                settings.localized("Animation Speed"),
                value: manualBinding(
                    for: \.appearance.controllerFocusBoxAnimationSpeed
                ),
                in: 0.25...2,
                format: .multiplier,
                step: 0.05,
                icon: "speedometer",
                default: 1,
                settings: settings
            )
            .settingsRow(
                "settings.appearance.focus-box-animation-speed",
                line: settings.appearance.controllerFocusBoxStyle.isAnimated ? nil : "This focus box doesn't move.",
                info: "How fast the focus frame's animation runs."
            )
            .disabled(!settings.appearance.controllerFocusBoxStyle.isAnimated)

            NumberRow(
                settings.localized("Glow Intensity"),
                value: manualBinding(for: \.appearance.controllerFocusBoxGlowIntensity),
                in: 0...2,
                format: .unitPercent,
                step: 0.05,
                icon: "sun.max",
                default: 1,
                settings: settings
            )
            .settingsRow(
                "settings.appearance.focus-box-glow",
                info: "How bright the focus frame glows."
            )

            HStack {
                Spacer(minLength: 24)
                Text(settings.localized("Focus Preview"))
                    .font(.headline)
                    .padding(.horizontal, 28)
                    .padding(.vertical, 14)
                    .controllerFocusBoxPresentation(
                        isVisible: true,
                        cornerRadius: 12
                    )
                Spacer(minLength: 24)
            }
            .padding(.vertical, 8)
            .accessibilityHidden(true)
        }

        SettingsGroup("Orbs") {
            SettingsToggle("Focus Orbs", id: "settings.appearance.focus-orbs",
                           isOn: manualBinding(for: \.appearance.focusOrbsEnabled),
                           info: "Glowing orbs drift around the item you select with a controller.",
                           default: false)

            colourPicker(
                "Orbs Colours", id: "focus-orb-colours",
                selection: manualBinding(for: \.appearance.controllerOrbPalette), options: paletteOptions,
                custom: .orbs, preview: settings.appearance.controllerOrbColors.first ?? .blue
            )
            .disabled(!settings.appearance.focusOrbsEnabled)
        }
    }

    private var accentPaletteBinding: Binding<ThemePalette> {
        Binding(
            get: { settings.appearance.controllerNavigationAccentPalette },
            set: { palette in
                settings.appearance.beginCustomThemeEditing()
                settings.appearance.controllerNavigationCustomAccentColor = nil
                settings.appearance.controllerNavigationAccentPalette = palette
            }
        )
    }

    private var focusBoxPaletteBinding: Binding<ThemePalette> {
        Binding(
            get: { settings.appearance.controllerFocusBoxPalette },
            set: { palette in
                settings.appearance.beginCustomThemeEditing()
                settings.appearance.controllerFocusBoxCustomColor = nil
                settings.appearance.controllerFocusBoxPalette = palette
            }
        )
    }

    private var textPaletteBinding: Binding<ThemePalette?> {
        Binding(
            get: { settings.appearance.controllerTextPalette },
            set: { palette in
                settings.appearance.beginCustomThemeEditing()
                settings.appearance.controllerTextCustomColor = nil
                settings.appearance.controllerTextPalette = palette
            }
        )
    }

    private var focusedTextPaletteBinding: Binding<ThemePalette> {
        paletteBinding(
            palette: \.appearance.controllerFocusedTextPalette,
            custom: \.appearance.controllerFocusedTextCustomColor
        )
    }

    private var secondaryTextPaletteBinding: Binding<ThemePalette?> {
        Binding(
            get: { settings.appearance.controllerSecondaryTextPalette },
            set: { palette in
                settings.appearance.beginCustomThemeEditing()
                settings.appearance.controllerRoleCustomColors["secondary-text-colour"] = nil
                settings.appearance.controllerSecondaryTextPalette = palette
            }
        )
    }

    private var textShadowPaletteBinding: Binding<ThemePalette> {
        paletteBinding(
            palette: \.appearance.controllerTextShadowPalette,
            custom: \.appearance.controllerTextShadowCustomColor
        )
    }

    private var focusedTextShadowPaletteBinding: Binding<ThemePalette> {
        paletteBinding(
            palette: \.appearance.controllerFocusedTextShadowPalette,
            custom: \.appearance.controllerFocusedTextShadowCustomColor
        )
    }

    private var paletteOptions: [(id: ThemePalette, title: String)] {
        AppearancePaletteOptions.palettes(settings.appLanguage)
    }

    private var optionalRolePaletteOptions: [(
        id: ThemePalette?,
        title: String
    )] {
        AppearancePaletteOptions.optionalPalettes(settings.appLanguage, emptyTitle: "Default")
    }

    private var optionalPaletteOptions: [(
        id: ThemePalette?,
        title: String
    )] {
        AppearancePaletteOptions.optionalPalettes(settings.appLanguage, emptyTitle: "Disabled")
    }

    @ViewBuilder
    private func optionalRolePalettePicker(
        _ title: String,
        id: String,
        selection: Binding<ThemePalette?>
    ) -> some View {
        colourPicker(
            title, id: id, selection: selection,
            options: optionalRolePaletteOptions,
            custom: PresentedControllerColour(rawValue: id),
            preview: rolePreviewColor(for: id)
        )
    }

    private func colourPicker<Value: Hashable>(
        _ title: String, id: String, selection: Binding<Value>,
        options: [(id: Value, title: String)],
        custom: PresentedControllerColour?, preview: Color
    ) -> some View {
        let binding = Binding<Value>(
            get: { selection.wrappedValue },
            set: { value in
                settings.appearance.beginCustomThemeEditing()
                settings.appearance.controllerRoleCustomColors[id] = nil
                selection.wrappedValue = value
            }
        )
        return AppearanceStepPickerRow(
            title: settings.localized(title), id: "settings.appearance.\(id)",
            selection: binding, options: options.map { (id: $0.id, title: settings.localized($0.title)) }, preview: preview,
            addCustom: custom.map { target in
                { presentedControllerColour = target }
            }
        )
    }

    private func paletteBinding(
        palette: ReferenceWritableKeyPath<SettingsStore, ThemePalette>,
        custom: ReferenceWritableKeyPath<
            SettingsStore,
            SavedPaletteColor?
        >
    ) -> Binding<ThemePalette> {
        Binding(
            get: { settings[keyPath: palette] },
            set: { value in
                settings.appearance.beginCustomThemeEditing()
                settings[keyPath: custom] = nil
                settings[keyPath: palette] = value
            }
        )
    }
}

/// An on-demand preview, with no repeating timer while Appearance is idle.
/// Uses the same curve renderer as the real focus box.
private struct NavigationFocusAnimationPreview: View {
    let animation: ControllerNavigationFocusTravelStyle
    @State private var isAtDestination = false
    @State private var settings = SettingsStore.shared

    var body: some View {
        Button {
            isAtDestination.toggle()
        } label: {
            VStack(alignment: .leading, spacing: 12) {
                Label(settings.localized("Preview Animation"), systemImage: "play.circle")
                Text(settings.localized(animation.summary))
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                GeometryReader { geometry in
                    let width = min(84, geometry.size.width * 0.25)
                    let inset: CGFloat = 12
                    let frame = CGRect(
                        x: isAtDestination ? geometry.size.width - width - inset : inset,
                        y: 12, width: width, height: 36
                    )
                    HStack {
                        Text("A").frame(width: width, height: 36)
                        Spacer()
                        Text("B").frame(width: width, height: 36)
                    }
                    .font(.headline)
                    .padding(inset)
                    ControllerNavigationAnimatedOrbField(
                        targetID: isAtDestination ? "preview.b" : "preview.a",
                        targetFrame: frame,
                        primaryColor: settings.appearance.controllerNavigationAccentColor,
                        style: .plain,
                        controllerInput: nil,
                        showsOrbs: false,
                        showsNeonOutline: true,
                        focusTravelStyle: animation,
                        neonCornerRadius: 18,
                        animatesNeonArtwork: false
                    )
                }
                .frame(height: 60)
                .accessibilityHidden(true)
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .controllerAccessibilityActionTarget(
            id: nil, label: settings.localized("Preview Animation")
        ) {
            isAtDestination.toggle()
        }
    }
}
