// AppearanceColoursView.swift — text and icon colours
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceColoursView: View {
    @State private var settings = SettingsStore.shared
    @State private var presentedControllerColour: AppearanceSettingsView.PresentedControllerColour?

    var body: some View {
        SettingsForm(order: AppearanceSettingsView.coloursOrder) {
            AppearanceColourSections(part: .text, presentedControllerColour: $presentedControllerColour)
        }
        .navigationTitle(settings.localized("Text and Icon Colours"))
        .navigationBarTitleDisplayMode(.inline)
        .appearanceCustomColourSheet($presentedControllerColour)
        .onDisappear {
            ThemeGalleryStore.shared.preserveCustomTheme(settings.appearance)
        }
    }
}
