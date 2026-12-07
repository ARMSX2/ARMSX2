// VirtualPadSkinsPage.swift — touch button skins and layouts
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct VirtualPadSkinsPage: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Skins and Layouts"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
