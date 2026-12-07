// TexturesTab.swift — one game's texture packs and replacement settings
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct TexturesTab: View {
    @Bindable var draft: PerGameSettingsDraft
    @Binding var controllerTargets: [String]
    @State private var settings = SettingsStore.shared

    var body: some View {
        TexturePacksView(
            serial: draft.game.metadata[.serial]?.trimmingCharacters(in: .whitespacesAndNewlines) ?? "",
            controllerTargets: $controllerTargets
        ) {
            PerGamePageStatus(page: .textures, draft: draft)
            PerGameGroup("Texture Replacement", note: draft.restartNote) {
                PerGamePicker("Load Replacement Textures", id: "per-game.textures.load-replacement-textures",
                              selection: $draft.perGameLoadTextureReplacements, isOn: settings.loadTextureReplacements)
                PerGamePicker("Async Loading", id: "per-game.textures.async-loading",
                              selection: $draft.perGameLoadTextureReplacementsAsync,
                              isOn: settings.loadTextureReplacementsAsync)
                PerGamePicker("Precache Textures", id: "per-game.textures.precache-textures",
                              selection: $draft.perGamePrecacheTextureReplacements,
                              isOn: settings.precacheTextureReplacements)
            }
            .disabled(!draft.hasGameSettingsIdentity)
        }
        .perGameRightStickScroll()
        .scrollContentBackground(.hidden)
        .toolbarBackground(.hidden, for: .navigationBar)
    }
}
