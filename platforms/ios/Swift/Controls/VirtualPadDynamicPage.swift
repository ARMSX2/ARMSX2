// VirtualPadDynamicPage.swift — floating sticks, swipe camera and gyroscope
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct VirtualPadDynamicPage: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Dynamic Controls"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
