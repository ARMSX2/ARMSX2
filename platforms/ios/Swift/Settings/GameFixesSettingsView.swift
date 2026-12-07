// GameFixesSettingsView.swift — game database and manual game fixes
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GameFixesSettingsView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Game Fixes"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
