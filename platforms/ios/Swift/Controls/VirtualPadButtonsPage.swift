// VirtualPadButtonsPage.swift — touch buttons, sticks and phone rumble
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct VirtualPadButtonsPage: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("Buttons and Sticks"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
