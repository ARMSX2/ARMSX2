// EmulatorSettingsView.swift — boot, save states, patches and the links to the expert pages
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct EmulatorSettingsView: View {
    @State private var settings = SettingsStore.shared
    // Cached rather than asked per redraw: the lookup takes the achievements lock, and
    // this sits in a Form that rebuilds on every other row.
    @State private var hardcoreBlocksCheats = false

    /// Hardcore only clears EnableCheats in the running config, so the INI this row reads
    /// still says on and the row lies. The write is dropped further down as well, without
    /// a word, so turning it on looks like it worked until something reloads.
    private var cheatsBinding: Binding<Bool> {
        Binding(
            get: { hardcoreBlocksCheats ? false : settings.enableCheats },
            set: { newValue in
                guard !hardcoreBlocksCheats else { return }
                settings.enableCheats = newValue
            }
        )
    }

#if ARMSX2_APP_STORE
    private static let resetMessage = "This resets boot, save states, cheats and patches, speedhacks, game fixes, CPU and Emulation-Only Mode. It also resets volume, time stretch, channel swap, fast-forward, the frame limiter, FPS target and live preview."
#else
    private static let resetMessage = "This resets boot, save states, cheats and patches, speedhacks, game fixes, CPU and Emulation-Only Mode. It also resets volume, time stretch, channel swap, fast-forward, the frame limiter, FPS target, live preview and JIT script."
#endif

    var body: some View {
        SettingsForm(order: order) {
            SettingsGroup("Boot") {
                SettingsToggle("Fast Boot", id: "settings.emulator.fast-boot", isOn: $settings.fastBoot,
                               line: "Skips the intro. Some games need it off.", default: false)
                SettingsToggle("Automatic Load Last Saved State",
                               id: "settings.emulator.automatic-load-last-save-state",
                               isOn: $settings.automaticLoadLastSaveState,
                               info: "Loads the newest save state when a game starts. Skipped in RetroAchievements Hardcore Mode.",
                               default: false)
                SettingsToggle("Automatic Load Last Game", id: "settings.emulator.automatic-load-last-game",
                               isOn: $settings.automaticLoadLastGame, default: false)
            }

            SettingsGroup("Save States") {
                SettingsToggle("Auto-save", id: "settings.emulator.auto-save", isOn: $settings.autoSaveEnabled,
                               line: "Has its own slot, never writes over yours.",
                               info: "At 5% battery it saves at once, then every minute until you charge.",
                               default: true)
                if settings.autoSaveEnabled {
                    SettingsPicker("Save every", id: "settings.emulator.auto-save-interval",
                                   selection: $settings.autoSaveIntervalMinutes,
                                   options: SettingsStore.autoSaveIntervals.map {
                                       (id: $0, title: String(format: settings.localized("%d min"), $0))
                                   },
                                   default: 10)
                    SettingsToggle("Save when leaving the game", id: "settings.emulator.auto-save-on-leave",
                                   isOn: $settings.autoSaveOnLeave, default: true)
                    SettingsToggle("Save when battery is low", id: "settings.emulator.auto-save-on-low-battery",
                                   isOn: $settings.autoSaveOnLowBattery, default: true)
                }
                SettingsPicker("Undo lasts", id: "settings.emulator.undo-seconds",
                               selection: $settings.undoSeconds,
                               options: (1...10).map {
                                   (id: $0, title: String(format: settings.localized("%d s"), $0))
                               },
                               default: 5)
            }

            SettingsGroup("Help My Game") {
                SettingsToggle("Automatic Performance Tuning", id: "settings.emulator.auto-tune",
                               isOn: $settings.autoTune, line: "Tries speed settings for you, per game.",
                               info: "When a game keeps missing frames, tries performance settings one at a time and keeps the ones that help, saved per game.",
                               default: false)
            }

            SettingsGroup("Patches & Cheats", note: "Restart the game to apply.") {
                SettingsToggle("Widescreen Patches", id: "settings.emulator.widescreen-patches",
                               isOn: $settings.enableWidescreenPatches,
                               default: false)
                SettingsToggle("No-Interlacing Patches", id: "settings.emulator.no-interlacing-patches",
                               isOn: $settings.enableNoInterlacingPatches,
                               default: false)
                SettingsToggle("Enable PNACH Cheats", id: "settings.emulator.enable-pnach-cheats",
                               isOn: cheatsBinding,
                               info: "Add cheats with Cheats & Patches in the pause menu, or hold a game in the library.",
                               default: false)
                    .disabled(hardcoreBlocksCheats)
                if hardcoreBlocksCheats {
                    SettingsNote("Hardcore Mode is turning cheats off. Switch it off in RetroAchievements to use them again.",
                                 warning: true)
                }
            }

            SettingsGroup("For Experts") {
                SettingsLink(.speedhacks, id: "settings.emulator.speedhacks", value: "10")
                SettingsLink(.gameFixes, id: "settings.emulator.game-fixes", line: "Hacks for single games",
                             value: "20")
#if ARMSX2_APP_STORE
                SettingsLink(.cpu, id: "settings.emulator.cpu", value: "6")
#else
                SettingsLink(.cpu, id: "settings.emulator.cpu", line: "Recompilers, rounding, memory", value: "13")
#endif
                SettingsLink(.emulationOnly, id: "settings.emulator.emulation-only",
                             line: "Unloads menus while you play",
                             value: settings.emulationOnlyModeEnabled ? "On" : "Off")
                SettingsLink(.framePacing, id: "settings.emulator.frame-pacing", line: "Frame limiter, FPS target")
            }

            SettingsGroup {
                ConfirmedSettingsResetButton(
                    settings.localized("Reset Emulator to Defaults"),
                    confirmationTitle: settings.localized("Reset Emulator Settings?"),
                    confirmationMessage: settings.localized(Self.resetMessage),
                    completionMessage: settings.localized("Defaults Restored"),
                    controllerTargetID: "settings.emulator.reset-defaults"
                ) {
                    settings.resetEmulatorDefaults()
                }
            }
        }
        .navigationTitle(settings.localized("Emulator"))
        .navigationBarTitleDisplayMode(.inline)
        .onAppear {
            hardcoreBlocksCheats = PatchStore.hardcoreBlocksPnachContent()
        }
        .onReceive(NotificationCenter.default.publisher(for: .ARMSX2RetroAchievementsStateChanged)) { _ in
            hardcoreBlocksCheats = PatchStore.hardcoreBlocksPnachContent()
        }
    }

    private var order: [String] {
        var order = [
            "settings.emulator.fast-boot",
            "settings.emulator.automatic-load-last-save-state",
            "settings.emulator.automatic-load-last-game",
            "settings.emulator.auto-save",
        ]
        if settings.autoSaveEnabled {
            order += [
                "settings.emulator.auto-save-interval",
                "settings.emulator.auto-save-on-leave",
                "settings.emulator.auto-save-on-low-battery",
            ]
        }
        return order + [
            "settings.emulator.undo-seconds",
            "settings.emulator.auto-tune",
            "settings.emulator.widescreen-patches",
            "settings.emulator.no-interlacing-patches",
            "settings.emulator.enable-pnach-cheats",
            "settings.emulator.speedhacks",
            "settings.emulator.game-fixes",
            "settings.emulator.cpu",
            "settings.emulator.emulation-only",
            "settings.emulator.frame-pacing",
            "settings.emulator.reset-defaults",
        ]
    }
}
