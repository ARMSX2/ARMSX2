// AppearanceBackgroundOptionsView.swift — background pictures, fit and quality
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceBackgroundOptionsView: View {
    @State private var settings = SettingsStore.shared
    @State private var dynamicPreferences = SettingsStore.shared.appearance.dynamicAppearancePreferences
    @State private var paletteTarget: ThemePaletteTarget = .shared
    @State private var showsPaletteEditor = false
    @State private var isShowingBackgroundOnly = false

    var body: some View {
        SettingsForm(order: AppearanceSettingsView.backgroundOrder) {
            AppearanceBackgroundSections()
            DynamicBackgroundQualitySections(
                preferences: dynamicPreferences,
                showPaletteEditor: { showsPaletteEditor = true }
            )
        }
        .navigationTitle(settings.localized("Background Options"))
        .navigationBarTitleDisplayMode(.inline)
        .sheet(isPresented: $showsPaletteEditor, onDismiss: paletteEditorDidDismiss) {
            ThemePaletteEditor(
                target: $paletteTarget, preferences: $dynamicPreferences,
                isShowingBackgroundOnly: $isShowingBackgroundOnly,
                dynamicBackground: dynamicPreferences.dynamicBackground,
                onSaveAppearance: saveDynamicAppearance
            )
            .presentationDetents([.large])
        }
        .onAppear {
            dynamicPreferences = settings.appearance.dynamicAppearancePreferences
        }
        .onDisappear {
            ThemeGalleryStore.shared.preserveCustomTheme(settings.appearance)
        }
    }

    private func saveDynamicAppearance() {
        settings.appearance.beginCustomThemeEditing()
        settings.appearance.dynamicAppearancePreferences = dynamicPreferences
    }

    private func paletteEditorDidDismiss() {
        isShowingBackgroundOnly = false
        dynamicPreferences = settings.appearance.dynamicAppearancePreferences
    }
}
