// SpeedhacksSettingsView.swift — speedhacks
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct SpeedhacksSettingsView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Speedhacks"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
