// GraphicsQualitySettingsView.swift — renderer choice and rendering accuracy
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GraphicsQualitySettingsView: View {
    @State private var settings = SettingsStore.shared
    @State private var session = GameSession.shared

    private static let order = [
        "settings.graphics.renderer",
        "settings.graphics.gs-multi-threading",
        "settings.graphics.sw-threads",
        "settings.graphics.sw-thread-height",
        "settings.graphics.sw-auto-flush",
        "settings.graphics.blending",
        "settings.graphics.dithering",
        "settings.graphics.mipmapping",
        "settings.graphics.anisotropy",
        "settings.graphics.texture-upscaling",
    ]

    // Returning to the menu only pauses the VM, so a game can still be loaded
    // while this screen is open. Switching renderer then sends the next settings
    // apply through a full GS teardown under that game.
    private var gameIsLoaded: Bool {
        session.runningGameName != nil
    }

    private var rendererLine: String {
#if targetEnvironment(macCatalyst)
        "The Mac version needs Metal."
#else
        "Metal is fast. Software is slow, for testing."
#endif
    }

    var body: some View {
        SettingsForm(order: Self.order) {
            SettingsGroup("Renderer", note: "Restart the game to apply.") {
                SettingsPicker("Renderer", id: "settings.graphics.renderer", selection: $settings.renderer,
                               options: SettingsOptions.renderer, line: rendererLine, default: 17)
                    .disabled(gameIsLoaded)
                if gameIsLoaded {
                    SettingsNote("Close the running game to change the renderer.", warning: true)
                }
                SettingsPicker("GS Multi-threading", id: "settings.graphics.gs-multi-threading",
                               selection: $settings.gsSplitChoice, options: SettingsOptions.threadChoice,
                               line: "Only works with the Software renderer.",
                               info: "Lets the Software renderer draw on several CPU threads, which makes it much faster. Does nothing with Metal.",
                               default: 0)
                NumberRow(.swExtraThreads, value: $settings.swExtraThreads, settings: settings)
                    .settingsRow("settings.graphics.sw-threads", line: "Only works with the Software renderer.")
                NumberRow(.swExtraThreadsHeight, value: $settings.swExtraThreadsHeight, settings: settings)
                    .settingsRow("settings.graphics.sw-thread-height", line: "Only works with the Software renderer.")
                SettingsToggle("Software Auto Flush", id: "settings.graphics.sw-auto-flush",
                               isOn: $settings.swAutoFlush, line: "Only works with the Software renderer.",
                               default: true)
            }

            SettingsGroup("Quality") {
                SettingsPicker("Blending Accuracy", id: "settings.graphics.blending",
                               selection: $settings.blendingAccuracy, options: SettingsOptions.blendingAccuracy,
                               line: "Higher fixes see-through effects, but is slower.", default: 1)
                SettingsPicker("Dithering", id: "settings.graphics.dithering", selection: $settings.dithering,
                               options: SettingsOptions.dithering, default: 2)
                SettingsToggle("Hardware Mipmapping", id: "settings.graphics.mipmapping",
                               isOn: $settings.hardwareMipmapping,
                               line: "Leave on unless textures shimmer or show stripes.", default: true)
                SettingsPicker("Max Anisotropy", id: "settings.graphics.anisotropy",
                               selection: $settings.maxAnisotropy, options: SettingsOptions.maxAnisotropy,
                               line: "Sharper ground in the distance.", default: 0)
                SettingsPicker("Texture Upscaling", id: "settings.graphics.texture-upscaling",
                               selection: $settings.textureUpscale, options: SettingsOptions.textureUpscale,
                               line: "Sharper textures, made on the CPU.", default: 0)
                if settings.textureUpscale > 0 {
                    SettingsNote("Uses more memory and CPU time. Not for older iPhones.", warning: true)
                }
            }
        }
        .navigationTitle(settings.localized("Renderer and Quality"))
        .navigationBarTitleDisplayMode(.inline)
    }
}
