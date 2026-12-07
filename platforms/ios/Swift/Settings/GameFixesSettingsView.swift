// GameFixesSettingsView.swift — game database fixes and manual fixes for single games
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GameFixesSettingsView: View {
    @State private var settings = SettingsStore.shared

    private var order: [String] {
        [
            "settings.emulator.gamedb-automatic-fixes",
            "settings.emulator.gamedb-core-fixes",
            "settings.emulator.gamedb-graphics-fixes",
            "settings.emulator.gamedb-pnach-patches",
        ] + (settings.enableGameFixes
            ? SettingsStore.gameFixOptions.map { "settings.emulator.game-fix.\($0.key)" } : [])
    }

    var body: some View {
        SettingsForm(order: order) {
            SettingsGroup("Game Database", note: "Restart the game to apply.") {
                SettingsToggle("GameDB Automatic Fixes", id: "settings.emulator.gamedb-automatic-fixes",
                               isOn: Binding(
                                   get: { settings.enableGameFixes && settings.enableGameDBHardwareFixes },
                                   set: { enabled in
                                       settings.enableGameFixes = enabled
                                       settings.enableGameDBHardwareFixes = enabled
                                   }
                               ),
                               line: "Switches the next two together.", default: true)
                SettingsToggle("GameDB Core Fixes", id: "settings.emulator.gamedb-core-fixes",
                               isOn: $settings.enableGameFixes, line: "Timing and compatibility.", default: true)
                SettingsToggle("GameDB Graphics Fixes", id: "settings.emulator.gamedb-graphics-fixes",
                               isOn: $settings.enableGameDBHardwareFixes,
                               line: "Turn off if games look worse with it.",
                               info: "Turning this off drops all automatic graphics fixes. To change one value, use Upscaling Hacks or Hardware Fixes instead: the rest stays automatic. Only Skipdraw needs this off.",
                               default: true)
                SettingsToggle("GameDB PNACH Patches", id: "settings.emulator.gamedb-pnach-patches",
                               isOn: $settings.enablePatches, default: true)
            }

            SettingsGroup("Manual Fixes", note: "Restart the game to apply.") {
                SettingsNote("Only for games that need them.", warning: true)
                if !settings.enableGameFixes {
                    SettingsNote("Turn on GameDB Core Fixes to use these.", warning: true)
                }
                ForEach(SettingsStore.gameFixOptions) { option in
                    SettingsToggle(option.label, id: "settings.emulator.game-fix.\(option.key)",
                                   isOn: Binding(
                                       get: { settings.gameFixEnabled(option.key) },
                                       set: { settings.setGameFix(option.key, $0) }
                                   ),
                                   line: option.key == "SkipMPEGHack"
                                       ? "Last resort for videos. Can break interactive cutscenes." : nil,
                                   default: false)
                }
                .disabled(!settings.enableGameFixes)
            }
        }
        .navigationTitle(settings.localized("Game Fixes"))
        .navigationBarTitleDisplayMode(.inline)
    }
}
