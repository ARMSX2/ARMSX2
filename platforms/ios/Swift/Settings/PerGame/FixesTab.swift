// FixesTab.swift — one game's game database and manual fixes
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct FixesTab: View {
    @Bindable var draft: PerGameSettingsDraft
    @State private var settings = SettingsStore.shared

    var body: some View {
        PerGameTab(page: .fixes, draft: draft) {
            Group {
                PerGameGroup("Game Database", note: "Turn off if games look worse with it.") {
                    PerGamePicker("GameDB Core Fixes", id: "per-game.fixes.core-fixes",
                                  selection: $draft.enableGameFixes, isOn: settings.enableGameFixes)
                    PerGamePicker("GameDB Graphics Fixes", id: "per-game.fixes.graphics-fixes",
                                  selection: $draft.enableGameDBHardwareFixes, isOn: settings.enableGameDBHardwareFixes)
                }
                PerGameGroup("Manual Fixes", note: draft.restartNote) {
                    PerGameNote("Only for games that need them.", warning: true)
                    if !draft.coreFixesOn {
                        PerGameNote("Turn on GameDB Core Fixes to use these.", warning: true)
                    }
                    ForEach(SettingsStore.gameFixOptions) { option in
                        PerGamePicker(option.label, id: "per-game.fixes.\(option.key)",
                                      selection: Binding(get: { draft.perGameFixes[option.key] ?? -1 },
                                                         set: { draft.perGameFixes[option.key] = $0 }),
                                      isOn: settings.gameFixEnabled(option.key))
                        if option.key == "SkipMPEGHack" {
                            PerGameNote("Last resort for videos. Can break interactive cutscenes.")
                        }
                    }
                    .disabled(!draft.coreFixesOn)
                }
            }
            .disabled(!draft.hasGameSettingsIdentity)
        }
    }
}
