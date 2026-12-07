// UpscalingHacksSettingsView.swift — fixes for glitches above 1x internal resolution
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct UpscalingHacksSettingsView: View {
    @State private var settings = SettingsStore.shared

    private var skipDrawStartBinding: Binding<Int> {
        Binding(
            get: { settings.skipDrawStart },
            set: { newValue in
                settings.skipDrawStart = min(max(newValue, SettingsStore.skipDrawRange.lowerBound), SettingsStore.skipDrawRange.upperBound)
                settings.skipDrawEnd = SettingsStore.normalizedSkipDrawEnd(start: settings.skipDrawStart, end: settings.skipDrawEnd)
            }
        )
    }

    private var skipDrawEndBinding: Binding<Int> {
        Binding(
            get: { settings.skipDrawEnd },
            set: { newValue in
                settings.skipDrawEnd = SettingsStore.normalizedSkipDrawEnd(start: settings.skipDrawStart, end: newValue)
            }
        )
    }

    var body: some View {
        SettingsForm(order: order) {
            SettingsGroup {
                SettingsLink(.gameFixes, id: "settings.graphics.gamedb-graphics-fixes",
                             title: "GameDB Graphics Fixes", line: "Safest for most games.",
                             value: settings.enableGameDBHardwareFixes ? "On" : "Off",
                             row: "settings.emulator.gamedb-graphics-fixes")
                SettingsPicker("Trilinear Filtering", id: "settings.graphics.trilinear",
                               selection: $settings.trilinearFiltering,
                               options: SettingsOptions.trilinearFiltering, default: -1)
                if settings.trilinearFiltering != -1 {
                    SettingsNote("Non-automatic trilinear filtering may break textures in some games.", warning: true)
                }
            }

            SettingsGroup("Sprites and Offsets") {
                // MaskUpscalingHacks() zeroes these unless the multiplier is above 1, so the
                // toggles read on and do nothing.
                if settings.upscaleMultiplier <= 1.0 {
                    SettingsNote("These only work above 1x Internal Resolution.", warning: true)
                }
                // These stay usable with the automatic fixes on. Changing one claims it,
                // so the game database keeps every other fix for the game and loses only
                // the one that was argued with.
                SettingsPicker("Half-pixel Offset", id: GraphicsHackNote.rowID("UserHacks_HalfPixelOffset"),
                               selection: claiming("UserHacks_HalfPixelOffset", $settings.halfPixelOffset),
                               options: SettingsOptions.halfPixelOffset, default: 0)
                GraphicsHackNote("UserHacks_HalfPixelOffset", shown: settings.halfPixelOffset)
                SettingsPicker("Round Sprite", id: GraphicsHackNote.rowID("UserHacks_round_sprite_offset"),
                               selection: claiming("UserHacks_round_sprite_offset", $settings.roundSprite),
                               options: SettingsOptions.roundSprite, default: 0)
                GraphicsHackNote("UserHacks_round_sprite_offset", shown: settings.roundSprite)
                SettingsToggle("Align Sprite", id: GraphicsHackNote.rowID("UserHacks_align_sprite_X"),
                               isOn: claiming("UserHacks_align_sprite_X", $settings.alignSprite), default: false)
                GraphicsHackNote("UserHacks_align_sprite_X", shown: settings.alignSprite ? 1 : 0)
                SettingsToggle("Merge Sprite", id: GraphicsHackNote.rowID("UserHacks_merge_pp_sprite"),
                               isOn: claiming("UserHacks_merge_pp_sprite", $settings.mergeSprite), default: false)
                GraphicsHackNote("UserHacks_merge_pp_sprite", shown: settings.mergeSprite ? 1 : 0)
                SettingsToggle("Wild Arms Offset", id: GraphicsHackNote.rowID("UserHacks_ForceEvenSpritePosition"),
                               isOn: claiming("UserHacks_ForceEvenSpritePosition", $settings.wildArmsOffset),
                               default: false)
                GraphicsHackNote("UserHacks_ForceEvenSpritePosition", shown: settings.wildArmsOffset ? 1 : 0)
                NumberRow(.textureOffsetX, value: claiming("UserHacks_TCOffsetX", $settings.textureOffsetX),
                          settings: settings)
                    .settingsRow("settings.graphics.texture-offset-x")
                NumberRow(.textureOffsetY, value: claiming("UserHacks_TCOffsetY", $settings.textureOffsetY),
                          settings: settings)
                    .settingsRow("settings.graphics.texture-offset-y")
            }

            SettingsGroup("Skipdraw") {
                if settings.enableGameDBHardwareFixes {
                    SettingsNote("Turn off GameDB Graphics Fixes to use Skipdraw.", warning: true)
                }
                NumberRow(.skipDrawStart, value: skipDrawStartBinding, settings: settings)
                    .disabled(settings.enableGameDBHardwareFixes)
                    .settingsRow("settings.graphics.skipdraw-start", line: "For Skipdraw 1, use Start 1 and End 1.")
                NumberRow(.skipDrawEnd, value: skipDrawEndBinding, settings: settings)
                    .disabled(settings.enableGameDBHardwareFixes)
                    .settingsRow("settings.graphics.skipdraw-end")
            }
        }
        .navigationTitle(settings.localized("Upscaling Hacks"))
        .navigationBarTitleDisplayMode(.inline)
        .refreshesGraphicsHackStatus()
    }

    private var order: [String] {
        ["settings.graphics.gamedb-graphics-fixes", "settings.graphics.trilinear"]
            + [
                "UserHacks_HalfPixelOffset",
                "UserHacks_round_sprite_offset",
                "UserHacks_align_sprite_X",
                "UserHacks_merge_pp_sprite",
                "UserHacks_ForceEvenSpritePosition",
            ].flatMap { GraphicsHackNote.order($0) }
            + [
                "settings.graphics.texture-offset-x",
                "settings.graphics.texture-offset-y",
            ]
            + (settings.enableGameDBHardwareFixes
                ? [] : ["settings.graphics.skipdraw-start", "settings.graphics.skipdraw-end"])
    }
}
