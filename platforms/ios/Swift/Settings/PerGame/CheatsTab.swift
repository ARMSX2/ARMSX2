// CheatsTab.swift — one game's cheats and picture patches
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct CheatsTab: View {
    @Bindable var draft: PerGameSettingsDraft
    @Binding var showCheatsManager: Bool
    @State private var settings = SettingsStore.shared

    var body: some View {
        PerGameTab(page: .cheats, draft: draft) {
            PerGameGroup {
                PerGameButton("Cheats & Patches", id: "per-game.cheats.manager",
                               icon: "rectangle.stack.badge.plus") {
                    MenuAudioPackManager.shared.playEvent(.uiToast)
                    showCheatsManager = true
                }
                PerGamePicker("Widescreen Patches", id: "per-game.cheats.widescreen",
                              selection: $draft.perGameWidescreen, isOn: settings.enableWidescreenPatches)
                    .disabled(!draft.hasGameSettingsIdentity)
                PerGamePicker("No-Interlacing Patches", id: "per-game.cheats.no-interlace",
                              selection: $draft.perGameNoInterlace, isOn: settings.enableNoInterlacingPatches)
                    .disabled(!draft.hasGameSettingsIdentity)
            }
        }
    }
}
