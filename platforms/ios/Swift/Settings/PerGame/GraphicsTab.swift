// GraphicsTab.swift — one game's graphics, all on one page so a change in game stays one tap away
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI

struct GraphicsTab: View {
    @Bindable var draft: PerGameSettingsDraft
    let onBrowseShaderPreset: () -> Void
    @State private var settings = SettingsStore.shared

    // The game file stores the name, the base settings page works with the number.
    fileprivate static let aspectNames = [1: "Auto 4:3/3:2", 2: "4:3", 3: "16:9", 4: "10:7", 5: "21:9", 6: "20:9", 7: "19.5:9",
                                       8: "Custom", 0: "Stretch"]
    private static let aspectOptions = SettingsOptions.aspectRatio.map {
        (id: aspectNames[$0.id] ?? "", title: $0.title)
    }

    var body: some View {
        PerGameTab(page: .graphics, draft: draft) {
            Group {
                picture
                effects
                PerGameShaderSection(
                    enabled: true,
                    chain: $draft.perGameShaderChain,
                    presetRef: $draft.perGameShaderPresetRef,
                    settings: settings,
                    onBrowse: onBrowseShaderPreset
                )
                screen
                quality
                upscalingHacks
                hardwareFixes
            }
            .disabled(!draft.hasGameSettingsIdentity)
        }
    }

    private var picture: some View {
        PerGameGroup("Picture") {
            PerGamePicker("Internal Resolution", id: "per-game.graphics.internal-resolution",
                          selection: resolutionChoice, same: -1, global: settings.upscaleMultiplier,
                          globalTitle: UpscaleOptions.isListed(settings.upscaleMultiplier) ? nil
                              : "\(settings.localized("Custom")) \(Int((settings.upscaleMultiplier * 100).rounded()))%",
                          options: UpscaleOptions.all + [(id: UpscaleOptions.custom, title: "Custom")])
            if draft.showsCustomResolution {
                NumberRow(.customResolution, value: Binding(
                    get: { Int((draft.upscaleMultiplier * 100).rounded()) },
                    set: {
                        draft.customResolutionPicked = true
                        draft.upscaleMultiplier = Float($0) / 100
                    }), settings: settings)
                    .controllerAccessibilityTargetID("per-game.graphics.custom-resolution")
            }
            if draft.upscaleMultiplier >= 4 {
                PerGameNote("4x and higher can cause poor performance, heat, stutter, or instability on iPhone and iPad.",
                             warning: true)
            }
            if draft.upscaleMultiplier > 1, !ophFlagHackOn {
                PerGameNote("Tip: OPH Flag Hack may help reduce slowdowns at higher resolutions.")
            }
            if settings.isMetalFXAvailable {
                PerGamePicker("Spatial Upscaler", id: "per-game.graphics.spatial-upscaler",
                              selection: $draft.perGameUpscaler, global: settings.upscaler,
                              options: SettingsOptions.upscaler)
            }
            if draft.showsMetalFXQuality {
                PerGamePicker("MetalFX Quality", id: "per-game.graphics.metalfx-quality",
                              selection: $draft.perGameMetalFXQuality, global: settings.metalFXQuality,
                              options: SettingsOptions.metalFXQuality)
            }
            if draft.usesMetalFX {
                if !draft.metalFXHasEffect { PerGameNote(SettingsOptions.metalFXNoEffect) }
                sharpening
            }
            PerGamePicker("Aspect Ratio", id: "per-game.graphics.aspect-ratio",
                          selection: $draft.aspectRatio, same: "",
                          global: Self.aspectNames[settings.aspectRatio] ?? "", options: Self.aspectOptions)
            PerGamePicker("FMV Aspect Ratio", id: "per-game.graphics.fmv-aspect-ratio",
                          selection: $draft.perGameFMVAspectRatio, same: "", global: settings.fmvAspectRatio,
                          options: SettingsOptions.fmvAspectRatio)
            if draft.showsCustomAspectRatio {
                NumberOverrideRow(.customAspectRatio, id: "per-game.graphics.custom-aspect-ratio",
                                  value: $draft.perGameCustomAspectRatio, global: settings.customAspectRatio)
            }
            PerGamePicker("Texture Filtering", id: "per-game.graphics.texture-filtering",
                          selection: $draft.textureFiltering, global: settings.textureFiltering,
                          options: SettingsOptions.textureFiltering)
        }
    }

    private var resolutionChoice: Binding<Float> {
        Binding(
            get: {
                draft.showsCustomResolution ? UpscaleOptions.custom : draft.upscaleMultiplier
            },
            set: { choice in
                draft.customResolutionPicked = choice == UpscaleOptions.custom
                if choice != UpscaleOptions.custom {
                    draft.upscaleMultiplier = choice
                } else if draft.upscaleMultiplier == -1 {
                    draft.upscaleMultiplier = settings.upscaleMultiplier
                }
            }
        )
    }

    // Custom Ratio serves both pickers, so it shows when either of them asks for it.
    @ViewBuilder private var sharpening: some View {
        PerGamePicker("CAS Sharpening", id: "per-game.graphics.cas-sharpening",
                      selection: $draft.perGameCASMode, isOn: settings.casMode > 0)
        if draft.showsCASSharpness {
            NumberOverrideRow(.casSharpness, id: "per-game.graphics.cas-sharpness",
                              value: $draft.perGameCASSharpness, global: settings.casSharpness)
        }
    }

    private var effects: some View {
        PerGameGroup("Effects") {
            PerGamePicker("FXAA", id: "per-game.graphics.fxaa", selection: $draft.perGameFXAA,
                          isOn: settings.fxaa)
            if !draft.usesMetalFX { sharpening }
            PerGamePicker("Shade Boost", id: "per-game.graphics.shade-boost", selection: $draft.perGameShadeBoost,
                          isOn: settings.shadeBoost)
            if draft.showsShadeBoostRows {
                NumberOverrideRow(.shadeBoostBrightness, id: "per-game.graphics.shade-boost-brightness",
                                  value: $draft.perGameShadeBoostBrightness, global: settings.shadeBoostBrightness)
                NumberOverrideRow(.shadeBoostContrast, id: "per-game.graphics.shade-boost-contrast",
                                  value: $draft.perGameShadeBoostContrast, global: settings.shadeBoostContrast)
                NumberOverrideRow(.shadeBoostSaturation, id: "per-game.graphics.shade-boost-saturation",
                                  value: $draft.perGameShadeBoostSaturation, global: settings.shadeBoostSaturation)
                NumberOverrideRow(.shadeBoostGamma, id: "per-game.graphics.shade-boost-gamma",
                                  value: $draft.perGameShadeBoostGamma, global: settings.shadeBoostGamma)
            }
            PerGamePicker("TV/CRT Shader", id: "per-game.graphics.tv-crt-shader", selection: $draft.perGameTVShader,
                          global: settings.tvShader, options: SettingsOptions.tvShader)
        }
    }

    private var screen: some View {
        PerGameGroup("Screen") {
            PerGamePicker("Deinterlace", id: "per-game.graphics.deinterlace", selection: $draft.interlaceMode,
                          global: settings.interlaceMode, options: SettingsOptions.deinterlace)
            PerGamePicker("Screen Offsets", id: "per-game.graphics.screen-offsets",
                          selection: $draft.perGamePCRTCOffsets, isOn: settings.pcrtcOffsets)
            PerGamePicker("Show Overscan", id: "per-game.graphics.show-overscan",
                          selection: $draft.perGamePCRTCOverscan, isOn: settings.pcrtcOverscan)
            PerGamePicker("Anti-Blur", id: "per-game.graphics.anti-blur",
                          selection: $draft.perGamePCRTCAntiBlur, isOn: settings.pcrtcAntiBlur)
            PerGamePicker("Disable Interlace Offset", id: "per-game.graphics.disable-interlace-offset",
                          selection: $draft.perGameDisableInterlaceOffset, isOn: settings.disableInterlaceOffset)
            PerGamePicker("Skip Duplicate Frames", id: "per-game.graphics.skip-duplicate-frames",
                          selection: $draft.perGameSkipDupFrames, isOn: settings.skipDuplicateFrames)
            PerGamePicker("Integer Scaling", id: "per-game.graphics.integer-scaling",
                          selection: $draft.perGameIntegerScaling, isOn: settings.integerScaling)
            PerGamePicker("Display Filtering", id: "per-game.graphics.display-filtering",
                          selection: $draft.perGameDisplayFiltering, global: settings.displayFiltering,
                          options: SettingsOptions.displayFiltering)
            NumberOverrideRow(.stretchY, id: "per-game.graphics.vertical-stretch",
                              value: $draft.perGameStretchY, global: settings.stretchY)
            NumberOverrideRow(.cropLeft, id: "per-game.graphics.crop-left",
                              value: $draft.perGameCropLeft, global: settings.cropLeft)
            NumberOverrideRow(.cropTop, id: "per-game.graphics.crop-top",
                              value: $draft.perGameCropTop, global: settings.cropTop)
            NumberOverrideRow(.cropRight, id: "per-game.graphics.crop-right",
                              value: $draft.perGameCropRight, global: settings.cropRight)
            NumberOverrideRow(.cropBottom, id: "per-game.graphics.crop-bottom",
                              value: $draft.perGameCropBottom, global: settings.cropBottom)
        }
    }

    private var quality: some View {
        PerGameGroup("Renderer and Quality") {
            PerGamePicker("Renderer", id: "per-game.graphics.renderer", selection: $draft.perGameRenderer,
                          global: settings.renderer, options: SettingsOptions.renderer)
            PerGameNote(rendererNote)
            PerGamePicker("GS Multi-threading", id: "per-game.graphics.gs-split", selection: $draft.perGameGSSplit,
                          global: settings.gsSplitChoice, options: SettingsOptions.threadChoice)
            PerGamePicker("Blending Accuracy", id: "per-game.graphics.blending-accuracy",
                          selection: $draft.blendingAccuracy, global: settings.blendingAccuracy,
                          options: SettingsOptions.blendingAccuracy)
            PerGamePicker("Dithering", id: "per-game.graphics.dithering", selection: $draft.perGameDithering,
                          global: settings.dithering, options: SettingsOptions.dithering)
            PerGamePicker("Hardware Mipmapping", id: "per-game.graphics.hardware-mipmapping",
                          selection: $draft.hardwareMipmapping, isOn: settings.hardwareMipmapping)
            PerGamePicker("Max Anisotropy", id: "per-game.graphics.max-anisotropy",
                          selection: $draft.perGameMaxAnisotropy, global: settings.maxAnisotropy,
                          options: SettingsOptions.maxAnisotropy)
            PerGamePicker("Texture Upscaling", id: "per-game.graphics.texture-upscaling",
                          selection: $draft.perGameTextureUpscale, global: settings.textureUpscale,
                          options: SettingsOptions.textureUpscale)
        }
    }

    private var rendererNote: String {
#if targetEnvironment(macCatalyst)
        return "The Mac version needs Metal."
#else
        return draft.restartNote ?? "Metal is fast. Software is slow, for testing."
#endif
    }

    private var upscalingHacks: some View {
        PerGameGroup("Upscaling Hacks") {
            PerGamePicker("Trilinear Filtering", id: "per-game.graphics.trilinear-filtering",
                          selection: $draft.trilinearFiltering, same: PerGameSettingsDraft.signedUseGlobalSentinel,
                          global: settings.trilinearFiltering, options: SettingsOptions.trilinearFiltering)
            if draft.trilinearFiltering >= 0 {
                PerGameNote("Non-automatic trilinear filtering may break textures in some games.", warning: true)
            }
            if (draft.upscaleMultiplier == -1 ? settings.upscaleMultiplier : draft.upscaleMultiplier) <= 1 {
                PerGameNote("These only work above 1x Internal Resolution.", warning: true)
            }
            PerGamePicker("Half-pixel Offset", id: "per-game.graphics.half-pixel-offset",
                          selection: $draft.halfPixelOffset, global: settings.halfPixelOffset,
                          options: SettingsOptions.halfPixelOffset)
            PerGamePicker("Round Sprite", id: "per-game.graphics.round-sprite", selection: $draft.roundSprite,
                          global: settings.roundSprite, options: SettingsOptions.roundSprite)
            PerGamePicker("Align Sprite", id: "per-game.graphics.align-sprite", selection: $draft.alignSprite,
                          isOn: settings.alignSprite)
            PerGamePicker("Merge Sprite", id: "per-game.graphics.merge-sprite", selection: $draft.mergeSprite,
                          isOn: settings.mergeSprite)
            PerGamePicker("Wild Arms Offset", id: "per-game.graphics.wild-arms-offset",
                          selection: $draft.wildArmsOffset, isOn: settings.wildArmsOffset)
            NumberOverrideRow(.textureOffsetX, id: "per-game.graphics.texture-offset-x",
                              value: $draft.textureOffsetX, same: PerGameSettingsDraft.signedUseGlobalSentinel,
                              global: settings.textureOffsetX)
            NumberOverrideRow(.textureOffsetY, id: "per-game.graphics.texture-offset-y",
                              value: $draft.textureOffsetY, same: PerGameSettingsDraft.signedUseGlobalSentinel,
                              global: settings.textureOffsetY)
            if draft.graphicsFixesOn {
                PerGameNote("Turn off GameDB Graphics Fixes to use Skipdraw.", warning: true)
            } else {
                PerGameNote("For Skipdraw 1, use Start 1 and End 1.")
            }
            NumberOverrideRow(.skipDrawStart, id: "per-game.graphics.skipdraw-start", value: $draft.skipDrawStart,
                              global: settings.skipDrawStart)
                .disabled(draft.graphicsFixesOn)
            NumberOverrideRow(.skipDrawEnd, id: "per-game.graphics.skipdraw-end", value: $draft.skipDrawEnd,
                              global: settings.skipDrawEnd)
                .disabled(draft.graphicsFixesOn)
        }
    }

    private var hardwareFixes: some View {
        PerGameGroup("Hardware Fixes") {
            PerGameNote("Change these only when a game looks wrong.", warning: true)
            PerGamePicker("Accurate Alpha Test", id: "per-game.graphics.accurate-alpha-test",
                          selection: $draft.perGameAAT, isOn: settings.hwAccurateAlphaTest)
            PerGamePicker("AA1", id: "per-game.graphics.aa1", selection: $draft.perGameAA1, isOn: settings.hwAA1)
            if let note = draft.restartNote { PerGameNote(note) }
            PerGamePicker("Auto Flush", id: "per-game.graphics.auto-flush",
                          selection: $draft.perGameAutoFlush, global: settings.autoFlushLevel,
                          options: SettingsOptions.autoFlush)
            PerGamePicker("Texture Inside RT", id: "per-game.graphics.texture-inside-rt",
                          selection: $draft.perGameTextureInsideRt, global: settings.textureInsideRt,
                          options: SettingsOptions.textureInsideRT)
            PerGamePicker("CPU CLUT Render", id: "per-game.graphics.cpu-clut-render",
                          selection: $draft.perGameCPUCLUT, global: settings.cpuClutRender,
                          options: SettingsOptions.cpuClutRender)
            PerGamePicker("GPU Target CLUT", id: "per-game.graphics.gpu-target-clut",
                          selection: $draft.perGameGPUTargetCLUT, global: settings.gpuTargetClut,
                          options: SettingsOptions.gpuTargetClut)
            PerGamePicker("Hardware Download Mode", id: "per-game.graphics.hardware-download-mode",
                          selection: $draft.perGameHWDownloadMode, global: settings.hardwareDownloadMode,
                          options: SettingsOptions.hardwareDownloadMode)
            PerGamePicker("Disable Depth Emulation", id: "per-game.graphics.disable-depth-emulation",
                          selection: $draft.perGameDisableDepth,
                          isOn: settings.gsBoolHackEnabled("UserHacks_DisableDepthSupport"))
        }
    }

    private var ophFlagHackOn: Bool {
        let own = draft.perGameFixes["OPHFlagHack"] ?? -1
        return own == -1 ? settings.gameFixEnabled("OPHFlagHack") : own == 1
    }
}

extension PerGameSettingsDraft {
    var showsCustomResolution: Bool {
        upscaleMultiplier != -1 && (customResolutionPicked || !UpscaleOptions.isListed(upscaleMultiplier))
    }

    var showsCustomAspectRatio: Bool {
        let aspect = aspectRatio.isEmpty ? GraphicsTab.aspectNames[settings.aspectRatio] : aspectRatio
        let fmv = perGameFMVAspectRatio.isEmpty ? settings.fmvAspectRatio : perGameFMVAspectRatio
        return aspect == "Custom" || fmv == "Custom"
    }

    var usesMetalFX: Bool {
        settings.isMetalFXAvailable && (perGameUpscaler == -1 ? settings.upscaler : perGameUpscaler) == 1
    }

    var metalFXHasEffect: Bool {
        SettingsOptions.metalFXHasEffect(
            resolution: upscaleMultiplier == -1 ? settings.upscaleMultiplier : upscaleMultiplier,
            quality: perGameMetalFXQuality == -1 ? settings.metalFXQuality : perGameMetalFXQuality)
    }

    // A value the game already has stays visible while its switch is off.
    var showsMetalFXQuality: Bool {
        usesMetalFX || (settings.isMetalFXAvailable && perGameMetalFXQuality != -1)
    }

    var showsCASSharpness: Bool {
        (perGameCASMode == -1 ? settings.casMode : perGameCASMode) > 0 || perGameCASSharpness != -1
    }

    var showsShadeBoostRows: Bool {
        (perGameShadeBoost == -1 ? settings.shadeBoost : perGameShadeBoost == 1)
            || perGameShadeBoostBrightness != -1 || perGameShadeBoostContrast != -1
            || perGameShadeBoostSaturation != -1 || perGameShadeBoostGamma != -1
    }
}
