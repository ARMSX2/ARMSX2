// AppearanceBackgroundOptionsView.swift — background pictures, fit and quality
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceBackgroundOptionsView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Background Options"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
