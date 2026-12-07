// AppearanceMyThemesView.swift — save, share and import themes
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AppearanceMyThemesView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("My Themes"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
