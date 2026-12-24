// AppearanceCustomColourSheet.swift — the picker behind a colour row's plus button
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

extension View {
    func appearanceCustomColourSheet(
        _ target: Binding<AppearanceSettingsView.PresentedControllerColour?>
    ) -> some View {
        modifier(AppearanceCustomColourSheet(target: target))
    }
}

private struct AppearanceCustomColourSheet: ViewModifier, AppearanceSettingsEditing {
    typealias PresentedControllerColour = AppearanceSettingsView.PresentedControllerColour
    @State private var settings = SettingsStore.shared
    @Binding var target: PresentedControllerColour?

    func body(content: Content) -> some View {
        content.sheet(item: $target) { target in
            ControllerCustomColourEditor(
                title: settings.localized(customColourTitle(for: target)),
                initialColor: controllerCustomColour(for: target),
                canRemove: controllerCustomColourExists(for: target),
                onSave: { colour in
                    saveControllerCustomColour(colour, for: target)
                },
                onRemove: {
                    removeControllerCustomColour(for: target)
                }
            )
            .presentationDetents([.medium])
            .contextMenuPanelTextAppearance(text: .white)
        }
    }

    private func controllerCustomColour(
        for target: PresentedControllerColour
    ) -> Color {
        switch target {
        case .accent:
            return settings.appearance.controllerNavigationCustomAccentColor?.color
                ?? settings.appearance.controllerNavigationAccentPalette.semanticAccentColor
        case .focusBox:
            return settings.appearance.controllerFocusBoxCustomColor?.color
                ?? settings.appearance.controllerFocusBoxPalette.semanticAccentColor
        case .text:
            return settings.appearance.controllerTextAppearance.normalColor
                ?? .primary
        case .focusedText:
            return settings.appearance.controllerTextAppearance.focusedColor
        case .textShadow:
            return settings.appearance.controllerTextShadowCustomColor?.color
                ?? settings.appearance.controllerTextShadowPalette
                    .semanticInterfaceShadowColor
        case .focusedTextShadow:
            return settings.appearance.controllerFocusedTextShadowCustomColor?.color
                ?? settings.appearance.controllerFocusedTextShadowPalette.semanticInterfaceShadowColor
        default:
            return settings.appearance.customRoleColor(target.rawValue) ?? rolePreviewColor(for: target.rawValue)
        }
    }

    private func controllerCustomColourExists(
        for target: PresentedControllerColour
    ) -> Bool {
        switch target {
        case .accent:
            return settings.appearance.controllerNavigationCustomAccentColor != nil
        case .focusBox:
            return settings.appearance.controllerFocusBoxCustomColor != nil
        case .text:
            return settings.appearance.controllerTextCustomColor != nil
        case .focusedText:
            return settings.appearance.controllerFocusedTextCustomColor != nil
        case .textShadow:
            return settings.appearance.controllerTextShadowCustomColor != nil
        case .focusedTextShadow:
            return settings.appearance.controllerFocusedTextShadowCustomColor != nil
        default:
            return settings.appearance.controllerRoleCustomColors[target.rawValue] != nil
        }
    }

    private func saveControllerCustomColour(
        _ colour: Color,
        for target: PresentedControllerColour
    ) {
        guard let savedColour = SavedPaletteColor(color: colour) else {
            return
        }
        settings.appearance.beginCustomThemeEditing()
        switch target {
        case .accent:
            settings.appearance.controllerNavigationCustomAccentColor = savedColour
        case .focusBox:
            settings.appearance.controllerFocusBoxCustomColor = savedColour
        case .text:
            settings.appearance.controllerTextCustomColor = savedColour
        case .focusedText:
            settings.appearance.controllerFocusedTextCustomColor = savedColour
        case .textShadow:
            settings.appearance.controllerTextShadowCustomColor = savedColour
        case .focusedTextShadow:
            settings.appearance.controllerFocusedTextShadowCustomColor = savedColour
        default:
            settings.appearance.controllerRoleCustomColors[target.rawValue] = savedColour
        }
    }

    private func removeControllerCustomColour(
        for target: PresentedControllerColour
    ) {
        settings.appearance.beginCustomThemeEditing()
        switch target {
        case .accent:
            settings.appearance.controllerNavigationCustomAccentColor = nil
        case .focusBox:
            settings.appearance.controllerFocusBoxCustomColor = nil
        case .text:
            settings.appearance.controllerTextCustomColor = nil
        case .focusedText:
            settings.appearance.controllerFocusedTextCustomColor = nil
        case .textShadow:
            settings.appearance.controllerTextShadowCustomColor = nil
        case .focusedTextShadow:
            settings.appearance.controllerFocusedTextShadowCustomColor = nil
        default:
            settings.appearance.controllerRoleCustomColors[target.rawValue] = nil
        }
    }

    private func customColourTitle(
        for target: PresentedControllerColour
    ) -> String {
        switch target {
        case .accent: return "Custom Accent Colour"
        case .focusBox: return "Custom UI Focus Box Colour"
        case .text: return "Custom Text Colour"
        case .focusedText: return "Custom Text Focus Colour"
        case .textShadow: return "Custom Text Shadow Colour"
        case .focusedTextShadow:
            return "Custom Focused Text Shadow Colour"
        default:
            return "Custom Colour"
        }
    }
}

private struct ControllerCustomColourEditor: View {
    let title: String
    let canRemove: Bool
    let onSave: (Color) -> Void
    let onRemove: () -> Void

    @State private var colour: Color
    @Environment(\.dismiss) private var dismiss

    init(
        title: String,
        initialColor: Color,
        canRemove: Bool,
        onSave: @escaping (Color) -> Void,
        onRemove: @escaping () -> Void
    ) {
        self.title = title
        self.canRemove = canRemove
        self.onSave = onSave
        self.onRemove = onRemove
        _colour = State(initialValue: initialColor)
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    ColorPicker(
                        SettingsStore.shared.localized("Colour"),
                        selection: $colour,
                        supportsOpacity: false
                    )

                    RoundedRectangle(cornerRadius: 14, style: .continuous)
                        .fill(colour)
                        .frame(height: 74)
                        .overlay {
                            RoundedRectangle(
                                cornerRadius: 14,
                                style: .continuous
                            )
                            .stroke(.white.opacity(0.55), lineWidth: 1)
                        }
                        .accessibilityHidden(true)
                } footer: {
                    Text(SettingsStore.shared.localized("The custom colour replaces the selected palette until another palette or theme preset is chosen."))
                }

                if canRemove {
                    Section {
                        Button(role: .destructive) {
                            onRemove()
                            dismiss()
                        } label: {
                            Label(SettingsStore.shared.localized("Remove Custom Colour"), systemImage: "trash")
                        }
                    }
                }
            }
            .navigationTitle(title)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button(SettingsStore.shared.localized("Cancel")) { dismiss() }
                }
                ToolbarItem(placement: .confirmationAction) {
                    Button(SettingsStore.shared.localized("Save")) {
                        onSave(colour)
                        dismiss()
                    }
                    .fontWeight(.semibold)
                }
            }
        }
    }
}
