// AudioTab.swift — one game's volume
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AudioTab: View {
    @Bindable var draft: PerGameSettingsDraft
    @State private var settings = SettingsStore.shared

    var body: some View {
        PerGameTab(page: .audio, draft: draft) {
            PerGameGroup(note: "Buffer Size and Output Latency are on the Frame Pacing tab.") {
                NumberOverrideRow(.emulatorVolume, id: "per-game.audio.emulator-volume",
                                  value: $draft.volumePercent, global: settings.emulatorVolumePercent)
                NumberOverrideRow(.fastForwardVolume, id: "per-game.audio.fast-forward-volume",
                                  value: $draft.perGameFastForwardVolume, global: settings.audioFastForwardVolume)
            }
            .disabled(!draft.hasGameSettingsIdentity)
        }
    }
}
