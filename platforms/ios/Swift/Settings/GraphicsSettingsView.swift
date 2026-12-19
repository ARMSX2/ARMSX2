// GraphicsSettingsView.swift — picture, effects and the links to the expert pages
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GraphicsSettingsView: View {
    @State private var settings = SettingsStore.shared
    @State private var customResolutionPicked = false

    var body: some View {
        SettingsForm(order: order) {
            SettingsGroup("Picture") {
                SettingsPicker("Internal Resolution", id: "settings.graphics.resolution",
                               selection: resolutionChoice,
                               options: UpscaleOptions.all + [(id: UpscaleOptions.custom, title: "Custom")],
                               line: "Higher is sharper but slower.",
                               default: 1)
                if showsCustomResolution {
                    NumberRow(.customResolution, value: customResolutionPercent, settings: settings)
                        .settingsRow("settings.graphics.custom-resolution")
                }
                if settings.upscaleMultiplier >= 4 {
                    SettingsNote("4x and higher can cause poor performance, heat, stutter, or instability on iPhone and iPad.",
                                 warning: true)
                }
                if settings.isMetalFXAvailable {
                    SettingsPicker("Spatial Upscaler", id: "settings.graphics.upscaler",
                                   selection: $settings.upscaler, options: SettingsOptions.upscaler,
                                   line: "Sharper than plain scaling.",
                                   default: 0)
                }
                if settings.usesMetalFX {
                    SettingsPicker("MetalFX Quality", id: "settings.graphics.metalfx-quality",
                                   selection: $settings.metalFXQuality, options: SettingsOptions.metalFXQuality,
                                   line: "Lower is cooler but softer.",
                                   default: 1)
                    if !SettingsOptions.metalFXHasEffect(resolution: settings.upscaleMultiplier,
                                                         quality: settings.metalFXQuality) {
                        SettingsNote(SettingsOptions.metalFXNoEffect)
                    }
                    sharpening
                }
                SettingsPicker("Aspect Ratio", id: "settings.graphics.aspect-ratio",
                               selection: $settings.aspectRatio, options: SettingsOptions.aspectRatio, default: 1)
                SettingsPicker("FMV Aspect Ratio", id: "settings.graphics.fmv-aspect-ratio",
                               selection: $settings.fmvAspectRatio, options: SettingsOptions.fmvAspectRatio,
                               line: "Used only while a movie plays.", default: "Off")
                if usesCustomAspectRatio {
                    NumberRow(.customAspectRatio, value: $settings.customAspectRatio, settings: settings)
                        .settingsRow("settings.graphics.custom-aspect-ratio")
                }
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
                               default: 0)
                SettingsLink(.shaders, id: "settings.graphics.shaders")
                if settings.shaderChainEnabled {
                    SettingsPicker("Shader Resolution", id: "settings.graphics.shader-resolution",
                                   selection: $settings.shaderChainScale, options: SettingsOptions.shaderChainScale,
                                   line: "Lower runs the shaders faster.", default: 100)
                }
            }

            SettingsGroup("For Experts") {
                SettingsLink(.graphicsScreen, id: "settings.graphics.screen", value: "15")
                SettingsLink(.graphicsQuality, id: "settings.graphics.quality", value: "10")
                SettingsLink(.upscalingHacks, id: "settings.graphics.upscaling-hacks", value: "11")
                SettingsLink(.hardwareFixes, id: "settings.graphics.hardware-fixes", value: "27")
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

    private var showsCustomResolution: Bool {
        customResolutionPicked || !UpscaleOptions.all.contains { $0.id == settings.upscaleMultiplier }
    }

    private var resolutionChoice: Binding<Float> {
        Binding(
            get: { showsCustomResolution ? UpscaleOptions.custom : settings.upscaleMultiplier },
            set: { choice in
                customResolutionPicked = choice == UpscaleOptions.custom
                if choice != UpscaleOptions.custom { settings.upscaleMultiplier = choice }
            }
        )
    }

    private var customResolutionPercent: Binding<Int> {
        Binding(
            get: { Int((settings.upscaleMultiplier * 100).rounded()) },
            set: {
                customResolutionPicked = true
                settings.upscaleMultiplier = Float($0) / 100
            }
        )
    }

    private var usesCustomAspectRatio: Bool {
        settings.aspectRatio == 8 || settings.fmvAspectRatio == "Custom"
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
        if showsCustomResolution { order.append("settings.graphics.custom-resolution") }
        if settings.isMetalFXAvailable { order.append("settings.graphics.upscaler") }
        if settings.usesMetalFX { order += ["settings.graphics.metalfx-quality"] + sharpeningOrder }
        order += ["settings.graphics.aspect-ratio", "settings.graphics.fmv-aspect-ratio"]
        if usesCustomAspectRatio { order.append("settings.graphics.custom-aspect-ratio") }
        order += ["settings.graphics.texture-filtering", "settings.graphics.fxaa"]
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
        order += ["settings.graphics.tv-shader", "settings.graphics.shaders"]
        if settings.shaderChainEnabled { order.append("settings.graphics.shader-resolution") }
        return order + [
            "settings.graphics.screen",
            "settings.graphics.quality",
            "settings.graphics.upscaling-hacks",
            "settings.graphics.hardware-fixes",
            "settings.graphics.reset-defaults",
        ]
    }
}
