// HardwareFixesSettingsView.swift — hardware renderer fixes
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct HardwareFixesSettingsView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Hardware Fixes"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
