// AudioSettingsView.swift — game volume and audio output
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct AudioSettingsView: View {
    @State private var settings = SettingsStore.shared
    @State private var audioPack = MenuAudioPackManager.shared

    private static let order = [
        "settings.audio.emulator-volume",
        "settings.audio.fast-forward-volume",
        "settings.audio.time-stretch",
        "settings.audio.swap",
        "settings.audio.frame-pacing",
        "settings.audio.menu-sounds",
        "settings.audio.reset",
    ]

    var body: some View {
        SettingsForm(order: Self.order) {
            SettingsGroup("Volume") {
                NumberRow(.emulatorVolume, value: $settings.emulatorVolumePercent, settings: settings)
                    .settingsRow("settings.audio.emulator-volume", line: "Game sound only.",
                                 info: "Controls emulator and game audio only. iOS system volume and other apps stay separate.")
                NumberRow(.fastForwardVolume, value: $settings.audioFastForwardVolume, settings: settings)
                    .settingsRow("settings.audio.fast-forward-volume")
            }

            SettingsGroup("Audio Output") {
                SettingsToggle("Time Stretch", id: "settings.audio.time-stretch", isOn: $settings.audioTimeStretch,
                               line: "Turn off if you hear pops or odd pitch.",
                               info: "Keeps audio in sync by stretching it during speed changes. Audio output changes apply without restarting the game.",
                               default: true)
                SettingsToggle("Left/Right Channel Swap", id: "settings.audio.swap", isOn: $settings.audioSwapChannels,
                               line: "Use if left and right are reversed.",
                               info: "Swaps the left and right channels. Fixes reversed stereo on flipped-speaker or reverse-landscape devices.",
                               default: false)
                SettingsLink(.framePacing, id: "settings.audio.frame-pacing", title: "Buffer Size and Output Latency",
                             row: "settings.frame-pacing.audio-buffer")
            }

            SettingsGroup {
                SettingsLink(.menuSounds, id: "settings.audio.menu-sounds")
            }

            SettingsGroup {
                ConfirmedSettingsResetButton(
                    settings.localized("Reset Audio to Defaults"),
                    confirmationTitle: settings.localized("Reset Audio Settings?"),
                    confirmationMessage: settings.localized(
                        "This restores all audio settings, including buffer, latency and menu sounds. Your sound files are kept."
                    ),
                    completionMessage: settings.localized("Defaults Restored"),
                    controllerTargetID: "settings.audio.reset"
                ) {
                    settings.resetAudioDefaults()
                    audioPack.resetAudioSettingsToDefaults()
                }
                .uiCriticalForegroundStyle()
            }
        }
        .navigationTitle(settings.localized("Audio"))
        .navigationBarTitleDisplayMode(.inline)
    }
}
