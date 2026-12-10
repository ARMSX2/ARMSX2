// RetroAchievementsTab.swift — one game's RetroAchievements
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct RetroAchievementsTab: View {
    @Bindable var draft: PerGameSettingsDraft

    var body: some View {
        PerGameTab(page: .retroAchievements, draft: draft) {
            PerGameGroup {
                PerGamePicker("Enable RetroAchievements", id: "per-game.retro.enabled",
                              selection: $draft.raEnabledOverride, isOn: draft.globalRAEnabled,
                              info: "Turns achievements on or off for this game only. You need to be logged in under RetroAchievements.")
                PerGamePicker("Hardcore Mode", id: "per-game.retro.hardcore",
                              selection: $draft.raHardcoreOverride, isOn: draft.globalRAHardcore)
                PerGameNote("No loading save states, no cheats, no slow motion.")
                PerGameNote("On turns achievements on for this game, even if they are off for all games.")
            }
            .disabled(!draft.hasGameSettingsIdentity)
        }
    }
}
