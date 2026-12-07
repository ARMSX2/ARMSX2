// AppearanceGlassView.swift — glass, library effects and status bar
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceGlassView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Glass and Status Bar"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
