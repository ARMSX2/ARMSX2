// GraphicsSettingsView.swift — picture, effects and the links to the expert pages
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GraphicsSettingsView: View {
    @State private var settings = SettingsStore.shared

    var body: some View {
        SettingsForm(order: order) {
            SettingsGroup("Picture") {
                SettingsPicker("Internal Resolution", id: "settings.graphics.resolution",
                               selection: $settings.upscaleMultiplier, options: UpscaleOptions.all,
                               line: "Higher is sharper but slower.",
                               info: "Lower values can help heavy games. Higher values look better but cost a lot of speed. Applies at once; the picture may stutter for a moment.",
                               default: 1)
                if settings.upscaleMultiplier >= 4 {
                    SettingsNote("4x and higher can cause poor performance, heat, stutter, or instability on iPhone and iPad.",
                                 warning: true)
                }
                if settings.isMetalFXAvailable {
                    SettingsPicker("Spatial Upscaler", id: "settings.graphics.upscaler",
                                   selection: $settings.upscaler, options: SettingsOptions.upscaler,
                                   line: "Sharper than plain scaling.",
                                   info: "MetalFX enlarges the picture for your screen. That is extra work and can make your device warmer.",
                                   default: 0)
                }
                if settings.usesMetalFX {
                    SettingsPicker("MetalFX Quality", id: "settings.graphics.metalfx-quality",
                                   selection: $settings.metalFXQuality, options: SettingsOptions.metalFXQuality,
                                   line: "Lower is cooler but softer.",
                                   info: "How large a picture MetalFX makes. Sharpest fills every pixel of your screen. Balanced and Coolest make a smaller picture, which is less work.",
                                   default: 1)
                    if !SettingsOptions.metalFXHasEffect(resolution: settings.upscaleMultiplier,
                                                         quality: settings.metalFXQuality) {
                        SettingsNote(SettingsOptions.metalFXNoEffect)
                    }
                    sharpening
                }
                SettingsPicker("Aspect Ratio", id: "settings.graphics.aspect-ratio",
                               selection: $settings.aspectRatio, options: SettingsOptions.aspectRatio, default: 1)
                SettingsPicker("Texture Filtering", id: "settings.graphics.texture-filtering",
                               selection: $settings.textureFiltering, options: SettingsOptions.textureFiltering,
                               default: 2)
            }

            SettingsGroup("Effects") {
                SettingsToggle("FXAA", id: "settings.graphics.fxaa", isOn: $settings.fxaa,
                               line: "Smooths edges, slightly softer.", default: false)
                if !settings.usesMetalFX { sharpening }
                SettingsToggle("Shade Boost", id: "settings.graphics.shade-boost", isOn: $settings.shadeBoost,
                               line: "Brightness, contrast, colour.", default: false)
                if settings.shadeBoost {
                    NumberRow(.shadeBoostBrightness, value: $settings.shadeBoostBrightness, settings: settings)
                        .settingsRow("settings.graphics.shade-boost-brightness")
                    NumberRow(.shadeBoostContrast, value: $settings.shadeBoostContrast, settings: settings)
                        .settingsRow("settings.graphics.shade-boost-contrast")
                    NumberRow(.shadeBoostSaturation, value: $settings.shadeBoostSaturation, settings: settings)
                        .settingsRow("settings.graphics.shade-boost-saturation")
                    NumberRow(.shadeBoostGamma, value: $settings.shadeBoostGamma, settings: settings)
                        .settingsRow("settings.graphics.shade-boost-gamma")
                }
                SettingsPicker("TV/CRT Shader", id: "settings.graphics.tv-shader", selection: $settings.tvShader,
                               options: SettingsOptions.tvShader,
                               info: "Scanline and CRT effects are subtle on high-resolution displays and are more visible at a lower Internal Resolution.",
                               default: 0)
                SettingsLink(.shaders, id: "settings.graphics.shaders")
            }

            SettingsGroup("For Experts") {
                SettingsLink(.graphicsScreen, id: "settings.graphics.screen", value: "7")
                SettingsLink(.graphicsQuality, id: "settings.graphics.quality", value: "6")
                SettingsLink(.upscalingHacks, id: "settings.graphics.upscaling-hacks", value: "11")
                SettingsLink(.hardwareFixes, id: "settings.graphics.hardware-fixes", value: "19")
            }

            SettingsGroup {
                ConfirmedSettingsResetButton(
                    settings.localized("Reset Graphics to Defaults"),
                    confirmationTitle: settings.localized("Reset Graphics?"),
                    confirmationMessage: settings.localized("This resets everything in Graphics and its pages, and turns shaders off. Texture packs stay."),
                    completionMessage: settings.localized("Defaults Restored"),
                    controllerTargetID: "settings.graphics.reset-defaults"
                ) {
                    settings.resetGraphicsDefaults()
                }
                .uiCriticalForegroundStyle()
            }
        }
        .navigationTitle(settings.localized("Graphics"))
        .navigationBarTitleDisplayMode(.inline)
    }

    // Under MetalFX while that is on, with the other effects otherwise.
    @ViewBuilder private var sharpening: some View {
        SettingsToggle("CAS Sharpening", id: "settings.graphics.cas", isOn: Binding(
            get: { settings.casMode > 0 },
            set: { settings.casMode = $0 ? 1 : 0 }
        ), line: "Sharpens the picture.", default: false)
        if settings.casMode > 0 {
            NumberRow(.casSharpness, value: $settings.casSharpness, settings: settings)
                .settingsRow("settings.graphics.cas-sharpness")
        }
    }

    private var sharpeningOrder: [String] {
        ["settings.graphics.cas"] + (settings.casMode > 0 ? ["settings.graphics.cas-sharpness"] : [])
    }

    private var order: [String] {
        var order = ["settings.graphics.resolution"]
        if settings.isMetalFXAvailable { order.append("settings.graphics.upscaler") }
        if settings.usesMetalFX { order += ["settings.graphics.metalfx-quality"] + sharpeningOrder }
        order += [
            "settings.graphics.aspect-ratio",
            "settings.graphics.texture-filtering",
            "settings.graphics.fxaa",
        ]
        if !settings.usesMetalFX { order += sharpeningOrder }
        order.append("settings.graphics.shade-boost")
        if settings.shadeBoost {
            order += [
                "settings.graphics.shade-boost-brightness",
                "settings.graphics.shade-boost-contrast",
                "settings.graphics.shade-boost-saturation",
                "settings.graphics.shade-boost-gamma",
            ]
        }
        return order + [
            "settings.graphics.tv-shader",
            "settings.graphics.shaders",
            "settings.graphics.screen",
            "settings.graphics.quality",
            "settings.graphics.upscaling-hacks",
            "settings.graphics.hardware-fixes",
            "settings.graphics.reset-defaults",
        ]
    }
}
