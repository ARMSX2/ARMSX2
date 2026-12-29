// PerGameSettingsDraft+Save.swift — writes the per-game draft back to the INI
// SPDX-License-Identifier: GPL-3.0+

import Foundation

extension PerGameSettingsDraft {
    var postSaveMessage: String {
        settings.localized(savesToRunningGame
            ? "Saved. Renderer, AA1, CPU, Sync to Host Refresh and texture packs need a game restart."
            : "Saved. Changes work the next time you start this game.")
    }

    var postResetMessage: String {
        settings.localized("This game uses your settings for all games again.")
    }

    func overrideValues() -> [String: AnyHashable] {
        Dictionary(uniqueKeysWithValues: PerGameOverride.all.map { ($0.id, $0.value(self)) })
    }

    /// Writes only what the player changed, so every other key in the game's file stays as it is.
    /// During a live preview the native transaction puts the committed INI back once the VM has
    /// consumed this snapshot, so this method does not itself mark anything saved.
    func writeCurrentSettings(
        normalizesEditableValues: Bool
    ) -> Bool {
        guard hasGameSettingsIdentity else {
            statusMessage = settings.localized("Start this game once before saving its settings.")
            return false
        }
        if normalizesEditableValues, skipDrawStart != -1, skipDrawEnd != -1 {
            skipDrawEnd = SettingsStore.normalizedSkipDrawEnd(start: skipDrawStart, end: skipDrawEnd)
        }

        let values = overrideValues()
        touchedOverrides.formUnion(values.filter { lastWrittenValues[$0.key] != $0.value }.keys)
        guard !touchedOverrides.isEmpty else { return true }

        var changes: [String: Any] = [:]
        for entry in PerGameOverride.all where touchedOverrides.contains(entry.id) {
            changes.merge(entry.changes(self)) { $1 }
        }
        // First, so the save below sees the shader keys too.
        if touchedOverrides.contains(PerGameOverride.shaders.id) {
            if perGameShaderChain == -1 {
                PerGameShaderSelection.clear(useCurrent: savesToRunningGame, iso: game.bootName)
            } else {
                PerGameShaderSelection.write(chain: perGameShaderChain, presetRef: perGameShaderPresetRef, useCurrent: savesToRunningGame, iso: game.bootName)
            }
        }
        guard ARMSX2Bridge.applyPerGameChanges(changes, forISO: targetISO) else {
            statusMessage = settings.localized("Not saved")
            return false
        }
        lastWrittenValues = values
        return true
    }

    /// Puts the game back to the settings for all games, in the file and in the panel.
    func resetAll() -> Bool {
        guard ARMSX2Bridge.resetGameSettings(forISO: targetISO) else {
            statusMessage = settings.localized("Not saved")
            return false
        }
        for entry in PerGameOverride.all { entry.reset(self) }
        stickInversion = [:]
        pressureModifierPercent = -1
        if savesToRunningGame {
            settings.controller.reloadStickInversionOverrides()
        }
        touchedOverrides = []
        lastWrittenValues = overrideValues()
        return true
    }

    // MARK: - What a row shows

    func changedCount(on page: PerGameSettingsCategory) -> Int {
        if page == .pad {
            let layouts = PadLayoutPresetStore.shared
            return stickInversion.values.filter { $0 != -1 }.count
                + (pressureModifierPercent == -1 ? 0 : 1)
                + (padLayoutIdentity.flatMap { layouts.presetID(for: $0) } == nil ? 0 : 1)
                + (padLayoutIdentity.flatMap { layouts.skinID(for: $0) } == nil ? 0 : 1)
        }
        // A named preset sets the six rows below it, which is still one choice.
        if page == .framePacing, namedFramePacingPreset != nil { return 1 }
        return PerGameOverride.all.filter {
            $0.page == page && !$0.isSame(self)
        }.count
    }

    var coreFixesOn: Bool {
        enableGameFixes == -1 ? settings.enableGameFixes : enableGameFixes == 1
    }

    var graphicsFixesOn: Bool {
        enableGameDBHardwareFixes == -1 ? settings.enableGameDBHardwareFixes : enableGameDBHardwareFixes == 1
    }

    var restartNote: String? { savesToRunningGame ? (writesAtOnce ? "Restart the game to apply." : "Save, then restart the game.") : nil }

    // MARK: - Frame pacing

    var frameLimiterOn: Bool {
        perGameFrameLimiter == -1 ? settings.frameLimiterEnabled : perGameFrameLimiter == 1
    }

    private var namedFramePacingPreset: SettingsStore.FramePacingPresetValues? {
        FramePacingPreset(rawValue: perGameFramePacingPreset).flatMap { SettingsStore.framePacingPresetTable[$0] }
    }

    /// Custom keeps the six rows, a named preset fills them and Same clears them.
    func selectFramePacingPreset(_ preset: Int) {
        perGameFramePacingPreset = preset
        if let values = namedFramePacingPreset {
            perGameFrameLimiter = values.frameLimiterEnabled ? 1 : 0
            perGameTargetFPS = Float(values.targetFPS)
            perGameVsyncQueue = values.vsyncQueueSize
            perGameSyncToHostRefresh = values.syncToHostRefresh ? 1 : 0
            perGameBufferMS = values.audioBufferMs
            perGameOutputLatencyMS = values.audioOutputLatencyMs
        } else if preset == -1 {
            perGameFrameLimiter = -1
            perGameTargetFPS = -1
            perGameVsyncQueue = -1
            perGameSyncToHostRefresh = -1
            perGameBufferMS = -1
            perGameOutputLatencyMS = -1
        }
    }

    func changeFramePacing<Value>(_ path: ReferenceWritableKeyPath<PerGameSettingsDraft, Value>, to value: Value) {
        self[keyPath: path] = value
        if namedFramePacingPreset != nil {
            perGameFramePacingPreset = FramePacingPreset.custom.rawValue
        }
    }
}
