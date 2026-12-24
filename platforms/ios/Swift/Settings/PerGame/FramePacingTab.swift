// FramePacingTab.swift — one game's frame pacing
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct FramePacingTab: View {
    let draft: PerGameSettingsDraft
    @Binding var showResetConfirmation: Bool
    @State private var settings = SettingsStore.shared

    var body: some View {
        PerGameTab(page: .framePacing, draft: draft) {
            Group {
                PerGameGroup("Preset") {
                    if draft.perGameFramePacingPreset == FramePacingPreset.custom.rawValue {
                        PerGameNote("You've changed individual settings. Pick a preset to return to its values.")
                    }
                    PerGamePicker("Preset", id: "per-game.frame-pacing.preset",
                                  selection: Binding(get: { draft.perGameFramePacingPreset },
                                                     set: { draft.selectFramePacingPreset($0) }),
                                  global: settings.framePacingPreset.rawValue,
                                  options: FramePacingPreset.allCases.map { (id: $0.rawValue, title: $0.label) },
                                  info: "A ready-made mix of the frame pacing settings for this game. Changing one of them below makes it Custom.")
                }
                individualSettings
                PerGameGroup {
                    PerGameButton("Reset Frame Pacing", id: "per-game.frame-pacing.reset", icon: "arrow.counterclockwise", role: .destructive) {
                        showResetConfirmation = true
                    }
                }
            }
            .disabled(!draft.hasGameSettingsIdentity)
        }
    }

    private var individualSettings: some View {
        PerGameGroup("Individual Settings", note: draft.restartNote.map { _ in
            "Sync to Host Refresh needs a game restart."
        }) {
            PerGamePicker("Frame Limiter", id: "per-game.frame-pacing.frame-limiter",
                          selection: binding(\.perGameFrameLimiter), isOn: settings.frameLimiterEnabled)
            if draft.frameLimiterOn {
                NumberOverrideRow(.targetFPS, id: "per-game.frame-pacing.target-fps",
                                  value: binding(\.perGameTargetFPS), global: settings.targetFPS)
            } else {
                PerGameNote("Limiter is OFF. Games can run above normal speed and may draw more power.", warning: true)
            }
            NumberOverrideRow(.vsyncQueueSize, id: "per-game.frame-pacing.vsync-queue",
                              value: binding(\.perGameVsyncQueue), global: settings.vsyncQueueSize)
            PerGamePicker("Sync to Host Refresh", id: "per-game.frame-pacing.sync-host-refresh",
                          selection: binding(\.perGameSyncToHostRefresh), isOn: settings.syncToHostRefresh)
            NumberOverrideRow(.audioBufferMs, id: "per-game.frame-pacing.audio-buffer",
                              value: binding(\.perGameBufferMS), global: settings.audioBufferMs)
            NumberOverrideRow(.audioOutputLatencyMs, id: "per-game.frame-pacing.output-latency",
                              value: binding(\.perGameOutputLatencyMS), global: settings.audioOutputLatencyMs)
        }
    }

    private func binding<Value>(_ path: ReferenceWritableKeyPath<PerGameSettingsDraft, Value>) -> Binding<Value> {
        Binding(get: { draft[keyPath: path] }, set: { draft.changeFramePacing(path, to: $0) })
    }
}
