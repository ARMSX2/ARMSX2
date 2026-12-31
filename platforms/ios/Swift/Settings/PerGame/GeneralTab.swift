// GeneralTab.swift — the game's name, Reset All and the live preview
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GeneralTab: View {
    let draft: PerGameSettingsDraft
    @Binding var showResetAllConfirmation: Bool
    @State private var settings = SettingsStore.shared
    @Environment(\.uiAccentColour) private var accentColour
    @Environment(\.panelSmallPrintStyle) private var smallPrintStyle

    var body: some View {
        PerGameTab(page: .general, draft: draft) {
            PerGameGroup {
                identity
                PerGameNote(!draft.savesToRunningGame
                    ? "Changes work the next time you start this game."
                    : draft.writesAtOnce ? "Some changes apply after you restart the game."
                    : "Most changes work when you save. Renderer, AA1, CPU, Sync to Host Refresh and texture packs need a game restart.")
                PerGameButton("Reset All", id: "per-game.general.reset-all", icon: "arrow.counterclockwise", role: .destructive) {
                    showResetAllConfirmation = true
                }
                .disabled(!draft.hasGameSettingsIdentity)
            }
            if !draft.writesAtOnce {
                PerGameLivePreviewSection(savesToRunningGame: draft.savesToRunningGame, settings: settings)
            }
        }
    }

    private var identity: some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(draft.displayName)
                .font(.headline)
                .lineLimit(2)
#if ARMSX2_PS2_MODE
                .ps2Line(draft.displayName, style: .heading)
#endif
            if let serial = draft.game.metadata[.serial], !serial.isEmpty {
                Text("\(serial)  ·  CRC \(PadLayoutGameIdentity.normalizedCRC(draft.game.metadata[.crc] ?? ""))")
                    .font(.caption)
                    .panelSmallPrint()
                    .textSelection(.enabled)
#if ARMSX2_PS2_MODE
                    .ps2Line("\(serial)  CRC \(PadLayoutGameIdentity.normalizedCRC(draft.game.metadata[.crc] ?? ""))", style: .dim)
#endif
            }
            Text(settings.localized(draft.hasPendingChanges ? "Not saved yet." : "No pending changes."))
                .font(.caption)
                .foregroundStyle(draft.hasPendingChanges ? AnyShapeStyle(accentColour) : smallPrintStyle)
        }
        .padding(.vertical, 4)
    }
}

struct PerGameLivePreviewSection: View {
    let savesToRunningGame: Bool
    let settings: SettingsStore

    var body: some View {
        PerGameGroup("Live Preview") {
            PerGameToggle("Preview Changes In-Game", id: "per-game.general.live-preview",
                           isOn: Bindable(settings.appearance).temporalSaveStateToLivePreviewChanges)

            if settings.appearance.temporalSaveStateToLivePreviewChanges {
                PerGameToggle("Press Circle to Stop Live Preview", id: "per-game.general.live-preview-circle-exit",
                               isOn: Bindable(settings.appearance).perGameLivePreviewStopsWithCircle)
                durationRow
            }

            PerGameNote(savesToRunningGame
                ? "When a setting changes, the panel hides and keeps the changed result visible. When Circle-only exit is enabled, Left and Right continue changing the focused value and Circle returns to the panel. Original View Duration can show the unchanged scene first; set it to 0s for an immediate preview. ARMSX2 then restores the same gameplay moment using a private temporary state that never occupies a save slot."
                : "Live previews are available when Per-Game Settings is opened while a game is running.")
        }
    }

    private var durationRow: some View {
        let title = settings.localized("Original View Duration")
        let range = SettingsStore.Appearance.perGameBeforeChangesPreviewDurationRange
        let value = Bindable(settings.appearance).perGameBeforeChangesPreviewDuration
        return VStack(alignment: .leading, spacing: 8) {
            HStack {
                Text(title)
                Spacer()
                Text("\(Int(value.wrappedValue))s")
                    .monospacedDigit()
            }
            Slider(value: value, in: range, step: 1)
                .accessibilityLabel(title)
        }
        .controllerAccessibilityAdjustableTarget(
            id: "per-game.general.before-changes-preview-duration",
            label: title,
            value: "\(Int(value.wrappedValue))s",
            onActivate: {},
            onIncrement: { value.wrappedValue = min(range.upperBound, value.wrappedValue + 1) },
            onDecrement: { value.wrappedValue = max(range.lowerBound, value.wrappedValue - 1) }
        )
    }
}
