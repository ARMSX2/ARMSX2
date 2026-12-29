// FramePacingSettingsView.swift — frame pacing presets, individual controls and base rates
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct FramePacingSettingsView: View {
    @State private var settings = SettingsStore.shared
    @Environment(\.uiAccentColour) private var accentColour

    var body: some View {
        SettingsForm(order: order) {
            SettingsGroup("Preset") {
                if settings.framePacingPreset == .custom {
                    SettingsNote("You've changed individual settings. Pick a preset to return to its values.")
                }
                ForEach(FramePacingPreset.allCases) { preset in
                    presetRow(preset)
                }
            }

            SettingsGroup("Individual Settings") {
                SettingsToggle("Frame Limiter", id: "settings.frame-pacing.limiter",
                               isOn: $settings.frameLimiterEnabled, default: true)
                if settings.frameLimiterEnabled {
                    NumberRow(.targetFPS, value: $settings.targetFPS, settings: settings)
                        .settingsRow("settings.frame-pacing.target-fps")
                } else {
                    SettingsNote("Limiter is OFF. Games can run above normal speed and may draw more power.",
                                 warning: true)
                }
                SettingsPicker("Frame Skip", id: "settings.frame-pacing.frame-skip",
                               selection: $settings.frameSkip, options: SettingsOptions.frameSkip,
                               line: "Shows fewer frames. The game still runs at full speed.", default: 0)
                NumberRow(.vsyncQueueSize, value: $settings.vsyncQueueSize, settings: settings)
                    .settingsRow("settings.frame-pacing.queue-size", line: "Lower responds faster, higher is smoother.")
                SettingsToggle("Sync to Host Refresh", id: "settings.frame-pacing.sync-to-host-refresh",
                               isOn: $settings.syncToHostRefresh, line: "Restart the game to apply.", default: false)
                NumberRow(.audioBufferMs, value: $settings.audioBufferMs, settings: settings)
                    .settingsRow("settings.frame-pacing.audio-buffer")
                NumberRow(.audioOutputLatencyMs, value: $settings.audioOutputLatencyMs, settings: settings)
                    .settingsRow("settings.frame-pacing.audio-latency")
            }

            SettingsGroup("Base Rates", note: "Frame rates of US/Japan and European games.") {
                baseRate("NTSC Base Rate", settings.ntscFramerate)
                baseRate("PAL Base Rate", settings.palFramerate)
            }

            SettingsGroup {
                ConfirmedSettingsResetButton(
                    settings.localized("Reset Frame Pacing to Defaults"),
                    confirmationTitle: settings.localized("Reset Frame Pacing?"),
                    confirmationMessage: settings.localized("This restores the Optimal preset values. Your individual pacing changes are replaced."),
                    completionMessage: settings.localized("Defaults Restored"),
                    controllerTargetID: "settings.frame-pacing.reset-defaults"
                ) {
                    settings.applyFramePacingPreset(.optimal)
                    settings.framePacingPreset = .optimal
                    settings.frameSkip = 0
                }
            }
        }
        .navigationTitle(settings.localized("Frame Pacing"))
        .navigationBarTitleDisplayMode(.inline)
    }

    private var order: [String] {
        FramePacingPreset.allCases.map(rowID) + ["settings.frame-pacing.limiter"]
            + (settings.frameLimiterEnabled ? ["settings.frame-pacing.target-fps"] : [])
            + [
                "settings.frame-pacing.frame-skip",
                "settings.frame-pacing.queue-size",
                "settings.frame-pacing.sync-to-host-refresh",
                "settings.frame-pacing.audio-buffer",
                "settings.frame-pacing.audio-latency",
                "settings.frame-pacing.reset-defaults",
            ]
    }

    private func rowID(_ preset: FramePacingPreset) -> String { "settings.frame-pacing.preset.\(preset.label)" }

    private func baseRate(_ title: String, _ rate: Float) -> some View {
        LabeledContent(settings.localized(title), value: String(format: "%.2f FPS", rate))
#if ARMSX2_PS2_MODE
            .ps2Line(settings.localized(title), String(format: "%.2f FPS", rate))
#endif
    }

    private func presetRow(_ preset: FramePacingPreset) -> some View {
        let isSelected = settings.framePacingPreset == preset
        return HStack(spacing: 10) {
            Button {
                settings.framePacingPreset = preset
            } label: {
                HStack(spacing: 10) {
                    SettingsLabel(preset.label, line: preset.caption)
                    if isSelected {
                        Image(systemName: "checkmark")
                            .foregroundStyle(accentColour)
                            .accessibilityHidden(true)
                    }
                }
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityAddTraits(isSelected ? .isSelected : [])
            SettingsInfoButton(title: preset.label, text: preset.details)
        }
        .controllerAccessibilityActionTarget(label: settings.localized(preset.label)) {
            settings.framePacingPreset = preset
        }
#if ARMSX2_PS2_MODE
        .ps2Selected(isSelected, preset.caption, preset.details)
#endif
        .settingsRow(rowID(preset))
    }
}

private extension FramePacingPreset {
    var caption: String {
        switch self {
        case .optimal:
            return "Balanced for iOS. Good smoothness with low input lag. Recommended for most games."
        case .smooth:
            return "Largest buffer and most tolerant of jitter. Adds a little input lag."
        case .lowLatency:
            return "Tighter audio and the smallest safe queue. Controls feel snappier; may stutter on heavy games."
        case .batterySaver:
            return "Caps presentation FPS to stretch battery. Game timing stays at 100%, while fast action looks less smooth."
        case .custom:
            return "Your individual pacing settings. Changing any control switches you here."
        }
    }

    var details: String {
        switch self {
        case .optimal:
            return "Tuned for iPhone and iPad. Balances a small vsync queue with safe audio latency so most games feel responsive without stutter. This is the default for fresh installs."
        case .smooth:
            return "Uses a larger vsync queue and audio buffer so the emulator can absorb frame-time spikes without crackle or stutter. Input lag goes up slightly. Good for games that stream or hitch."
        case .lowLatency:
            return "Shrinks the vsync queue and audio latency so button presses land as fast as possible on iOS. Demanding games may stutter; switch back to Optimal if they do."
        case .batterySaver:
            return "Lowers presentation FPS while CPU, audio, and game timing stay at 100%. Eligible skipped frames avoid final composition and post-processing, reducing display-side work, power use, and heat."
        case .custom:
            return "You have changed individual pacing settings. They stay exactly as you set them until you pick a preset again."
        }
    }
}
