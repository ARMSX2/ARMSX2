// PerGameOverrideTable.swift — every setting a game can have of its own, and its keys in the INI
// SPDX-License-Identifier: GPL-3.0+

import Foundation

/// One row of the per-game panel. "Same" means the game has no key of its own for it.
@MainActor
struct PerGameOverride {
    let id: String
    let page: PerGameSettingsCategory
    let value: @MainActor (PerGameSettingsDraft) -> AnyHashable
    let isSame: @MainActor (PerGameSettingsDraft) -> Bool
    /// "section\nkey" to the value to write. NSNull deletes the key.
    let changes: @MainActor (PerGameSettingsDraft) -> [String: Any]
    let reset: @MainActor (PerGameSettingsDraft) -> Void

    private typealias Path<Value> = ReferenceWritableKeyPath<PerGameSettingsDraft, Value>

    private static func ini(_ section: String, _ key: String) -> String { "\(section)\n\(key)" }

    private static func row<Value: Hashable>(
        _ page: PerGameSettingsCategory,
        _ path: Path<Value>,
        same: Value,
        keys: [String],
        write: @escaping @MainActor (Value) -> [String: Any]
    ) -> PerGameOverride {
        PerGameOverride(
            id: keys[0],
            page: page,
            value: { $0[keyPath: path] },
            isSame: { $0[keyPath: path] == same },
            changes: { draft in
                let value = draft[keyPath: path]
                guard value == same else { return write(value) }
                return Dictionary(uniqueKeysWithValues: keys.map { ($0, NSNull() as Any) })
            },
            reset: { $0[keyPath: path] = same }
        )
    }

    private static func bool(
        _ page: PerGameSettingsCategory, _ section: String, _ key: String, _ path: Path<Int>
    ) -> PerGameOverride {
        row(page, path, same: -1, keys: [ini(section, key)]) { [ini(section, key): $0 == 1] }
    }

    private static func int(
        _ page: PerGameSettingsCategory, _ section: String, _ key: String, _ path: Path<Int>, same: Int = -1
    ) -> PerGameOverride {
        row(page, path, same: same, keys: [ini(section, key)]) { [ini(section, key): $0] }
    }

    // MARK: - Settings with more than one key

    private static let eeCore = row(
        .cpu, \.eeCoreType, same: -1,
        keys: [ini("EmuCore/CPU/Recompiler", "EnableEE")]
    ) { [ini("EmuCore/CPU/Recompiler", "EnableEE"): $0 != 1] }

    // Older builds wrote the VU1 thread as vuThread plus two markers, which the core no longer reads.
    private static let vu1Thread = row(
        .cpu, \.perGameVU1Thread, same: -1,
        keys: [
            ini("EmuCore/Speedhacks", "VU1ThreadChoice"),
            ini("EmuCore/Speedhacks", "vuThread"),
            ini("ARMSX2iOS/PerGame", "ManualMTVU"),
            ini("ARMSX2iOS/PerGame", "ManualMTVUVersion"),
        ]
    ) {
        [
            ini("EmuCore/Speedhacks", "VU1ThreadChoice"): $0,
            ini("EmuCore/Speedhacks", "vuThread"): NSNull(),
            ini("ARMSX2iOS/PerGame", "ManualMTVU"): NSNull(),
            ini("ARMSX2iOS/PerGame", "ManualMTVUVersion"): NSNull(),
        ]
    }

    private static let eeClamp = row(
        .cpu, \.perGameEEClamp, same: -1,
        keys: [
            ini("EmuCore/CPU/Recompiler", "fpuOverflow"),
            ini("EmuCore/CPU/Recompiler", "fpuExtraOverflow"),
            ini("EmuCore/CPU/Recompiler", "fpuFullMode"),
        ]
    ) {
        [
            ini("EmuCore/CPU/Recompiler", "fpuOverflow"): $0 >= 1,
            ini("EmuCore/CPU/Recompiler", "fpuExtraOverflow"): $0 >= 2,
            ini("EmuCore/CPU/Recompiler", "fpuFullMode"): $0 >= 3,
        ]
    }

    private static let vuClamp = row(
        .cpu, \.perGameVUClamp, same: -1,
        keys: [
            ini("EmuCore/CPU/Recompiler", "vu0Overflow"),
            ini("EmuCore/CPU/Recompiler", "vu0ExtraOverflow"),
            ini("EmuCore/CPU/Recompiler", "vu0SignOverflow"),
            ini("EmuCore/CPU/Recompiler", "vu1Overflow"),
            ini("EmuCore/CPU/Recompiler", "vu1ExtraOverflow"),
            ini("EmuCore/CPU/Recompiler", "vu1SignOverflow"),
        ]
    ) {
        [
            ini("EmuCore/CPU/Recompiler", "vu0Overflow"): $0 >= 1,
            ini("EmuCore/CPU/Recompiler", "vu0ExtraOverflow"): $0 >= 2,
            ini("EmuCore/CPU/Recompiler", "vu0SignOverflow"): $0 >= 3,
            ini("EmuCore/CPU/Recompiler", "vu1Overflow"): $0 >= 1,
            ini("EmuCore/CPU/Recompiler", "vu1ExtraOverflow"): $0 >= 2,
            ini("EmuCore/CPU/Recompiler", "vu1SignOverflow"): $0 >= 3,
        ]
    }

    /// Older files keep an FPS target inside NominalScalar. Changing the limiter or the target
    /// writes both keys, so that target moves to its own key instead of getting lost.
    private static func limiterChanges(_ draft: PerGameSettingsDraft) -> [String: Any] {
        [
            ini("Framerate", "NominalScalar"): draft.perGameFrameLimiter == -1
                ? NSNull() as Any
                : SettingsStore.nominalScalarForFrameLimiter(enabled: draft.perGameFrameLimiter == 1),
            ini("ARMSX2iOS/FramePacing", "TargetFPS"): draft.perGameTargetFPS < SettingsStore.minTargetFPS
                ? NSNull() as Any
                : draft.perGameTargetFPS,
        ]
    }

    private static let frameLimiter = PerGameOverride(
        id: ini("Framerate", "NominalScalar"),
        page: .framePacing,
        value: { $0.perGameFrameLimiter },
        isSame: { $0.perGameFrameLimiter == -1 },
        changes: limiterChanges,
        reset: { $0.perGameFrameLimiter = -1 }
    )

    private static let targetFPS = PerGameOverride(
        id: ini("ARMSX2iOS/FramePacing", "TargetFPS"),
        page: .framePacing,
        value: { $0.perGameTargetFPS },
        isSame: { $0.perGameTargetFPS == -1 },
        changes: limiterChanges,
        reset: { $0.perGameTargetFPS = -1 }
    )

    /// PerGameShaderSelection writes "ShaderChainEnabled", "ShaderChainPresetRef" and
    /// "ShaderChainPreset" together, so there is nothing to write here.
    static let shaders = PerGameOverride(
        id: ini("EmuCore/GS", "ShaderChainEnabled"),
        page: .graphics,
        value: { draft in
            // A slider changes no key, but the preview has to load the preset again.
            let sequence = draft.perGameShaderChain == 1 ? draft.shaderParameterPreviewSequence : 0
            return [AnyHashable(draft.perGameShaderChain), draft.perGameShaderPresetRef, sequence]
        },
        isSame: { $0.perGameShaderChain == -1 },
        changes: { _ in [:] },
        reset: {
            $0.perGameShaderChain = -1
            $0.perGameShaderPresetRef = ""
        }
    )

    private static let fixes = SettingsStore.gameFixOptions.map { option in
        let key = ini("EmuCore/Gamefixes", option.key)
        return PerGameOverride(
            id: key,
            page: .fixes,
            value: { $0.perGameFixes[option.key] ?? -1 },
            isSame: { $0.perGameFixes[option.key] ?? -1 == -1 },
            changes: { draft in
                let state = draft.perGameFixes[option.key] ?? -1
                return [key: state == -1 ? NSNull() as Any : state == 1]
            },
            reset: { $0.perGameFixes[option.key] = -1 }
        )
    }

    // MARK: - All of them

    static let all: [PerGameOverride] = graphics + emulation + fixes

    private static let graphics: [PerGameOverride] = [
        row(.graphics, \.upscaleMultiplier, same: -1, keys: [ini("EmuCore/GS", "upscale_multiplier")]) {
            [ini("EmuCore/GS", "upscale_multiplier"): $0]
        },
        int(.graphics, "EmuCore/GS", "Upscaler", \.perGameUpscaler),
        int(.graphics, "EmuCore/GS", "MetalFXQuality", \.perGameMetalFXQuality),
        row(.graphics, \.aspectRatio, same: "", keys: [ini("EmuCore/GS", "AspectRatio")]) {
            [ini("EmuCore/GS", "AspectRatio"): $0]
        },
        row(.graphics, \.perGameCustomAspectRatio, same: -1, keys: [ini("EmuCore/GS", "CustomAspectRatio")]) {
            [ini("EmuCore/GS", "CustomAspectRatio"): $0]
        },
        row(.graphics, \.perGameFMVAspectRatio, same: "", keys: [ini("EmuCore/GS", "FMVAspectRatioSwitch")]) {
            [ini("EmuCore/GS", "FMVAspectRatioSwitch"): $0]
        },
        int(.graphics, "EmuCore/GS", "filter", \.textureFiltering),
        bool(.graphics, "EmuCore/GS", "fxaa", \.perGameFXAA),
        int(.graphics, "EmuCore/GS", "CASMode", \.perGameCASMode),
        int(.graphics, "EmuCore/GS", "CASSharpness", \.perGameCASSharpness),
        bool(.graphics, "EmuCore/GS", "ShadeBoost", \.perGameShadeBoost),
        int(.graphics, "EmuCore/GS", "ShadeBoost_Brightness", \.perGameShadeBoostBrightness),
        int(.graphics, "EmuCore/GS", "ShadeBoost_Contrast", \.perGameShadeBoostContrast),
        int(.graphics, "EmuCore/GS", "ShadeBoost_Saturation", \.perGameShadeBoostSaturation),
        int(.graphics, "EmuCore/GS", "ShadeBoost_Gamma", \.perGameShadeBoostGamma),
        int(.graphics, "EmuCore/GS", "TVShader", \.perGameTVShader),
        shaders,

        int(.graphics, "EmuCore/GS", "deinterlace_mode", \.interlaceMode),
        bool(.graphics, "EmuCore/GS", "pcrtc_offsets", \.perGamePCRTCOffsets),
        bool(.graphics, "EmuCore/GS", "pcrtc_overscan", \.perGamePCRTCOverscan),
        bool(.graphics, "EmuCore/GS", "pcrtc_antiblur", \.perGamePCRTCAntiBlur),
        bool(.graphics, "EmuCore/GS", "disable_interlace_offset", \.perGameDisableInterlaceOffset),
        bool(.graphics, "EmuCore/GS", "SkipDuplicateFrames", \.perGameSkipDupFrames),
        bool(.graphics, "EmuCore/GS", "IntegerScaling", \.perGameIntegerScaling),
        int(.graphics, "EmuCore/GS", "linear_present_mode", \.perGameDisplayFiltering),
        row(.graphics, \.perGameStretchY, same: -1, keys: [ini("EmuCore/GS", "StretchY")]) {
            [ini("EmuCore/GS", "StretchY"): $0]
        },
        int(.graphics, "EmuCore/GS", "CropLeft", \.perGameCropLeft),
        int(.graphics, "EmuCore/GS", "CropTop", \.perGameCropTop),
        int(.graphics, "EmuCore/GS", "CropRight", \.perGameCropRight),
        int(.graphics, "EmuCore/GS", "CropBottom", \.perGameCropBottom),

        int(.graphics, "EmuCore/GS", "Renderer", \.perGameRenderer),
        int(.graphics, "EmuCore/GS", "GSSplitChoice", \.perGameGSSplit),
        int(.graphics, "EmuCore/GS", "accurate_blending_unit", \.blendingAccuracy),
        int(.graphics, "EmuCore/GS", "dithering_ps2", \.perGameDithering),
        bool(.graphics, "EmuCore/GS", "hw_mipmap", \.hardwareMipmapping),
        int(.graphics, "EmuCore/GS", "MaxAnisotropy", \.perGameMaxAnisotropy),
        int(.graphics, "EmuCore/GS", "TextureUpscale", \.perGameTextureUpscale),
        int(.graphics, "EmuCore/GS", "UserHacks_AutoFlushLevel", \.perGameAutoFlush),

        int(.graphics, "EmuCore/GS", "TriFilter", \.trilinearFiltering,
            same: PerGameSettingsDraft.signedUseGlobalSentinel),
        int(.graphics, "EmuCore/GS", "UserHacks_HalfPixelOffset", \.halfPixelOffset),
        int(.graphics, "EmuCore/GS", "UserHacks_round_sprite_offset", \.roundSprite),
        bool(.graphics, "EmuCore/GS", "UserHacks_align_sprite_X", \.alignSprite),
        bool(.graphics, "EmuCore/GS", "UserHacks_merge_pp_sprite", \.mergeSprite),
        bool(.graphics, "EmuCore/GS", "UserHacks_ForceEvenSpritePosition", \.wildArmsOffset),
        int(.graphics, "EmuCore/GS", "UserHacks_TCOffsetX", \.textureOffsetX,
            same: PerGameSettingsDraft.signedUseGlobalSentinel),
        int(.graphics, "EmuCore/GS", "UserHacks_TCOffsetY", \.textureOffsetY,
            same: PerGameSettingsDraft.signedUseGlobalSentinel),
        int(.graphics, "EmuCore/GS", "UserHacks_SkipDraw_Start", \.skipDrawStart),
        int(.graphics, "EmuCore/GS", "UserHacks_SkipDraw_End", \.skipDrawEnd),

        bool(.graphics, "EmuCore/GS", "HWAccurateAlphaTest", \.perGameAAT),
        bool(.graphics, "EmuCore/GS", "HWAA1", \.perGameAA1),
        int(.graphics, "EmuCore/GS", "UserHacks_TextureInsideRt", \.perGameTextureInsideRt),
        int(.graphics, "EmuCore/GS", "UserHacks_CPUCLUTRender", \.perGameCPUCLUT),
        int(.graphics, "EmuCore/GS", "UserHacks_GPUTargetCLUTMode", \.perGameGPUTargetCLUT),
        int(.graphics, "EmuCore/GS", "HWDownloadMode", \.perGameHWDownloadMode),
        bool(.graphics, "EmuCore/GS", "UserHacks_DisableDepthSupport", \.perGameDisableDepth),

        bool(.textures, "EmuCore/GS", "LoadTextureReplacements", \.perGameLoadTextureReplacements),
        bool(.textures, "EmuCore/GS", "LoadTextureReplacementsAsync", \.perGameLoadTextureReplacementsAsync),
        bool(.textures, "EmuCore/GS", "PrecacheTextureReplacements", \.perGamePrecacheTextureReplacements),
    ]

    private static let emulation: [PerGameOverride] = [
        int(.framePacing, "ARMSX2iOS/FramePacing", "Preset", \.perGameFramePacingPreset),
        frameLimiter,
        targetFPS,
        int(.framePacing, "EmuCore/GS", "VsyncQueueSize", \.perGameVsyncQueue),
        bool(.framePacing, "EmuCore/GS", "SyncToHostRefreshRate", \.perGameSyncToHostRefresh),
        int(.framePacing, "SPU2/Output", "BufferMS", \.perGameBufferMS),
        int(.framePacing, "SPU2/Output", "OutputLatencyMS", \.perGameOutputLatencyMS),

        int(.audio, "SPU2/Output", "StandardVolume", \.volumePercent),
        int(.audio, "SPU2/Output", "FastForwardVolume", \.perGameFastForwardVolume),

        bool(.cpu, "EmuCore", "EnableFastBoot", \.fastBoot),
        int(.cpu, "EmuCore/Speedhacks", "EECycleRate", \.eeCycleRate,
            same: PerGameSettingsDraft.signedUseGlobalSentinel),
        int(.cpu, "EmuCore/Speedhacks", "EECycleSkip", \.eeCycleSkip),
        vu1Thread,
        int(.cpu, "EmuCore/Speedhacks", "IOPThreadChoice", \.perGameIOPThread),
        bool(.cpu, "EmuCore/Speedhacks", "DynamicPacing", \.perGameDynamicPacing),
        eeCore,
        bool(.cpu, "EmuCore/CPU/Recompiler", "EnableIOP", \.perGameIOP),
        bool(.cpu, "EmuCore/CPU/Recompiler", "EnableVU0", \.perGameVU0),
        bool(.cpu, "EmuCore/CPU/Recompiler", "EnableVU1", \.perGameVU1),
        int(.cpu, "EmuCore/CPU", "FPU.Roundmode", \.perGameEEFpuRound),
        int(.cpu, "EmuCore/CPU", "VU0.Roundmode", \.perGameVU0Round),
        int(.cpu, "EmuCore/CPU", "VU1.Roundmode", \.perGameVU1Round),
        eeClamp,
        vuClamp,

        bool(.fixes, "EmuCore", "EnableGameFixes", \.enableGameFixes),
        // The key says the opposite: manual hacks on means the database fixes are off.
        row(.fixes, \.enableGameDBHardwareFixes, same: -1, keys: [ini("EmuCore/GS", "UserHacks")]) {
            [ini("EmuCore/GS", "UserHacks"): $0 == 0]
        },

        bool(.cheats, "EmuCore", "EnableWideScreenPatches", \.perGameWidescreen),
        bool(.cheats, "EmuCore", "EnableNoInterlacingPatches", \.perGameNoInterlace),

        bool(.retroAchievements, "Achievements", "Enabled", \.raEnabledOverride),
        bool(.retroAchievements, "Achievements", "ChallengeMode", \.raHardcoreOverride),
    ]
}
