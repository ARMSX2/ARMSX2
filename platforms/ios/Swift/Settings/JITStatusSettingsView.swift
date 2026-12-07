// JITStatusSettingsView.swift — JIT status, StikDebug and its script
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct JITStatusSettingsView: View {
    var body: some View {
        SettingsForm {}
            .navigationTitle(SettingsStore.shared.localized("JIT Status"))
            .navigationBarTitleDisplayMode(.inline)
    }
}
