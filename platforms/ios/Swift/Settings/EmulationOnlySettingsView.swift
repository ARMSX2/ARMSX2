// EmulationOnlySettingsView.swift — what Emulation-Only Mode unloads
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct EmulationOnlySettingsView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Emulation-Only Mode"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
