// AppearanceColoursView.swift — text and icon colours
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceColoursView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Text and Icon Colours"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
