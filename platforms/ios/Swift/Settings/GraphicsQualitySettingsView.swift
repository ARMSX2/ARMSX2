// GraphicsQualitySettingsView.swift — renderer and picture quality
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GraphicsQualitySettingsView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Renderer and Quality"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
