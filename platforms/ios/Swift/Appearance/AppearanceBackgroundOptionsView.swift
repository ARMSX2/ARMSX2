// AppearanceBackgroundOptionsView.swift — background pictures, fit and quality
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceBackgroundOptionsView: View {
    @State private var settings = SettingsStore.shared

    var body: some View {
        SettingsForm(order: AppearanceSettingsView.backgroundOrder) {
            AppearanceBackgroundSections()
            DynamicBackgroundQualitySections()
        }
        .navigationTitle(settings.localized("Background Options"))
        .navigationBarTitleDisplayMode(.inline)
        .onDisappear {
            ThemeGalleryStore.shared.preserveCustomTheme(settings.appearance)
        }
    }
}
