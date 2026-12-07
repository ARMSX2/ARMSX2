// UpscalingHacksSettingsView.swift — fixes for higher resolutions
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct UpscalingHacksSettingsView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Upscaling Hacks"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
