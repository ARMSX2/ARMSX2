// GraphicsScreenSettingsView.swift — deinterlacing and screen output
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GraphicsScreenSettingsView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Screen"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
