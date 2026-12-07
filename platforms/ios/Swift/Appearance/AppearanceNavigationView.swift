// AppearanceNavigationView.swift — focus box, orbs and input switching
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceNavigationView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Controller Navigation"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
