// EmulationOnlySettingsView.swift — what gets unloaded while a game runs
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct EmulationOnlySettingsView: View {
    @State private var settings = SettingsStore.shared

    var body: some View {
        SettingsForm(order: order) {
            SettingsGroup {
                SettingsToggle("Emulation-Only Mode", id: "settings.emulator.emulation-only-mode",
                               isOn: $settings.emulationOnlyModeEnabled,
                               line: "Unloads menus, controls and extras while you play. For older devices.",
                               info: "The timer starts once the game, its patches and its textures are loaded. Discord Presence always goes off. Disable Frame Pacing only stops the frame-time monitor: the limiter and sound timing stay.",
                               default: false)
                if settings.emulationOnlyModeEnabled {
                    NumberRow(.emulationOnlyModeTimer, value: $settings.emulationOnlyModeDelaySeconds,
                              settings: settings)
                        .settingsRow("settings.emulator.emulation-only-delay")
                    if settings.emulationOnlyDisableQuickMenu {
                        SettingsNote("The pause menu goes away after the timer. Turn off Disable Quick Menu to keep it.",
                                     warning: true)
                    }
                }
            }

            if settings.emulationOnlyModeEnabled {
                SettingsGroup("Unload", note: "Without a controller, the touch buttons stay.") {
                    SettingsToggle("Disable Quick Menu", id: "settings.emulator.emulation-only-disable-quick-menu",
                                   isOn: $settings.emulationOnlyDisableQuickMenu, default: true)
                    SettingsToggle("Disable Virtual Control Layout",
                                   id: "settings.emulator.emulation-only-disable-virtual-controls",
                                   isOn: $settings.emulationOnlyDisableVirtualControls, default: true)
                    SettingsToggle("Disable Cheats, Widescreen and Dynamic Patches",
                                   id: "settings.emulator.emulation-only-disable-patches",
                                   isOn: $settings.emulationOnlyDisablePatches, default: true)
                    SettingsToggle("Disable RetroAchievements",
                                   id: "settings.emulator.emulation-only-disable-retro-achievements",
                                   isOn: $settings.emulationOnlyDisableRetroAchievements, default: true)
                    SettingsToggle("Disable OSD and Performance Overlays",
                                   id: "settings.emulator.emulation-only-disable-osd",
                                   isOn: $settings.emulationOnlyDisableOSD, default: true)
                    SettingsToggle("Disable Frame Pacing",
                                   id: "settings.emulator.emulation-only-disable-frame-pacing",
                                   isOn: $settings.emulationOnlyDisableFramePacing, default: true)
                    SettingsToggle("Disable PINE Server", id: "settings.emulator.emulation-only-disable-pine",
                                   isOn: $settings.emulationOnlyDisablePINE, default: true)
                    SettingsToggle("Disable PCSX2 Input Recording",
                                   id: "settings.emulator.emulation-only-disable-input-recording",
                                   isOn: $settings.emulationOnlyDisableInputRecording, default: true)
                    SettingsToggle("Clear Network Cache",
                                   id: "settings.emulator.emulation-only-clear-network-cache",
                                   isOn: $settings.emulationOnlyClearNetworkCache, default: true)
                }
            }
        }
        .navigationTitle(settings.localized("Emulation-Only Mode"))
        .navigationBarTitleDisplayMode(.inline)
    }

    private var order: [String] {
        guard settings.emulationOnlyModeEnabled else { return ["settings.emulator.emulation-only-mode"] }
        return [
            "settings.emulator.emulation-only-mode",
            "settings.emulator.emulation-only-delay",
            "settings.emulator.emulation-only-disable-quick-menu",
            "settings.emulator.emulation-only-disable-virtual-controls",
            "settings.emulator.emulation-only-disable-patches",
            "settings.emulator.emulation-only-disable-retro-achievements",
            "settings.emulator.emulation-only-disable-osd",
            "settings.emulator.emulation-only-disable-frame-pacing",
            "settings.emulator.emulation-only-disable-pine",
            "settings.emulator.emulation-only-disable-input-recording",
            "settings.emulator.emulation-only-clear-network-cache",
        ]
    }
}
