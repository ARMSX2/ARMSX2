// HardwareFixesSettingsView.swift — compatibility fixes of the hardware renderer
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct HardwareFixesSettingsView: View {
    @State private var settings = SettingsStore.shared

    var body: some View {
        SettingsForm(order: order) {
            SettingsGroup {
                SettingsNote("Most games should use Automatic or Default.", warning: true)
                SettingsToggle("Accurate Alpha Test", id: "settings.graphics.accurate-alpha-test",
                               isOn: $settings.hwAccurateAlphaTest,
                               line: "Better shadows and decals in some games.", default: false)
                SettingsToggle("AA1", id: "settings.graphics.aa1", isOn: $settings.hwAA1,
                               line: "Restart the game to apply.",
                               info: "The PS2's own edge smoothing. A few games need it to look right, but it can make games much slower.",
                               default: false)
                hackPicker("Texture Inside RT", key: "UserHacks_TextureInsideRt",
                           selection: claiming("UserHacks_TextureInsideRt", $settings.textureInsideRt),
                           options: SettingsOptions.textureInsideRT)
                hackPicker("Limit 24-Bit Depth", key: "UserHacks_Limit24BitDepth",
                           selection: claiming("UserHacks_Limit24BitDepth", $settings.limit24BitDepth),
                           options: SettingsOptions.limit24BitDepth)
                hackPicker("Native Scaling", key: "UserHacks_native_scaling",
                           selection: claiming("UserHacks_native_scaling", $settings.nativeScaling),
                           options: SettingsOptions.nativeScaling)
                hackPicker("CPU CLUT Render", key: "UserHacks_CPUCLUTRender",
                           selection: claiming("UserHacks_CPUCLUTRender", $settings.cpuClutRender),
                           options: SettingsOptions.cpuClutRender)
                hackPicker("GPU Target CLUT", key: "UserHacks_GPUTargetCLUTMode",
                           selection: claiming("UserHacks_GPUTargetCLUTMode", $settings.gpuTargetClut),
                           options: SettingsOptions.gpuTargetClut)
                hackPicker("Bilinear Upscale", key: "UserHacks_BilinearHack",
                           selection: claiming("UserHacks_BilinearHack", $settings.bilinearUpscaleHack),
                           options: SettingsOptions.bilinearUpscale)
                NumberRow(.cpuSpriteRenderBw,
                          value: claiming("UserHacks_CPUSpriteRenderBW", $settings.cpuSpriteRenderBw),
                          settings: settings)
                    .settingsRow(GraphicsHackNote.rowID("UserHacks_CPUSpriteRenderBW"))
                GraphicsHackNote("UserHacks_CPUSpriteRenderBW", shown: settings.cpuSpriteRenderBw)
                hackPicker("CPU Sprite Render Level", key: "UserHacks_CPUSpriteRenderLevel",
                           selection: claiming("UserHacks_CPUSpriteRenderLevel", $settings.cpuSpriteRenderLevel),
                           options: SettingsOptions.cpuSpriteRenderLevel)
                SettingsPicker("Hardware Download Mode", id: "settings.graphics.hardware-download-mode",
                               selection: $settings.hardwareDownloadMode,
                               options: SettingsOptions.hardwareDownloadMode, default: 0)
                ForEach(SettingsStore.gsBoolHackOptions) { option in
                    SettingsToggle(option.label, id: GraphicsHackNote.rowID(option.key), isOn: Binding(
                        get: { settings.gsBoolHackEnabled(option.key) },
                        set: { settings.setGSBoolHack(option.key, $0) }
                    ), default: false)
                    GraphicsHackNote(option.key, shown: settings.gsBoolHackEnabled(option.key) ? 1 : 0)
                }
            }
        }
        .navigationTitle(settings.localized("Hardware Fixes"))
        .navigationBarTitleDisplayMode(.inline)
        .refreshesGraphicsHackStatus()
    }

    @ViewBuilder
    private func hackPicker(
        _ title: String,
        key: String,
        selection: Binding<Int>,
        options: [(id: Int, title: String)]
    ) -> some View {
        SettingsPicker(title, id: GraphicsHackNote.rowID(key), selection: selection, options: options, default: 0)
        GraphicsHackNote(key, shown: selection.wrappedValue)
    }

    private var order: [String] {
        ["settings.graphics.accurate-alpha-test", "settings.graphics.aa1"]
            + [
                "UserHacks_TextureInsideRt",
                "UserHacks_Limit24BitDepth",
                "UserHacks_native_scaling",
                "UserHacks_CPUCLUTRender",
                "UserHacks_GPUTargetCLUTMode",
                "UserHacks_BilinearHack",
                "UserHacks_CPUSpriteRenderBW",
                "UserHacks_CPUSpriteRenderLevel",
            ].flatMap { GraphicsHackNote.order($0) }
            + ["settings.graphics.hardware-download-mode"]
            + SettingsStore.gsBoolHackOptions.flatMap { GraphicsHackNote.order($0.key) }
    }
}
