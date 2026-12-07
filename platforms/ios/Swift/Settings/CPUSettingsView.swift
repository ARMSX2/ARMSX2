// CPUSettingsView.swift — recompilers, rounding and memory
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct CPUSettingsView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("CPU"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
