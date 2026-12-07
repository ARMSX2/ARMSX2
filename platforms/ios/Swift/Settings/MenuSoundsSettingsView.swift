// MenuSoundsSettingsView.swift — menu sounds and audio packs
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct MenuSoundsSettingsView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Menu Sounds"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
