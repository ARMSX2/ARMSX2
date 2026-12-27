package com.armsx2.ui.settingshub

import com.armsx2.config.Settings
import com.armsx2.navigation.SettingsCategory
import org.json.JSONObject

/**
 * Which [Settings] fields each settings tab owns, so Reset can scope to the tab you're
 * looking at instead of wiping everything.
 *
 * The Reset button used to call `Settings()` (or clear the whole per-game override blob),
 * which reset EVERY tab: pressing Reset on the Renderer page also wiped Audio, Network and
 * Fixes. Controller settings appeared to survive only because they live in a separate store
 * (ControllerMappings), not because Reset was scoped — the Controls tab owns no Settings
 * fields at all, which is why it has no entry below.
 *
 * Names are the JSON keys from [Settings.toJson], which IS the persistence format
 * (ConfigStore.saveGlobal stores `toJson().toString()` and loads it back through
 * `Settings.fromJson`). That round-trip is therefore known-complete, which is what lets
 * [resetCategory] swap individual values against a default Settings() safely.
 *
 * KEEP IN SYNC with the matching *Tab.kt when you add a setting — a field missing here just
 * won't be reset by its tab's button (it is never destructive, only incomplete).
 */
internal val SETTINGS_CATEGORY_FIELDS: Map<SettingsCategory, List<String>> = mapOf(
    // PerformanceTab.kt
    SettingsCategory.Performance to listOf(
        "autoTune", "dynamicEeCycleRate", "dynamicPacing", "panelSync",
        "eeCycleRate", "eeCycleSkip", "eeFpuRoundMode", "fastForwardResolution",
        "fastCDVD", "fpsLimit", "frameLimitEnable", "gsSplitChoice", "frameSkip", "framerateNtsc", "frameratePal",
        "intcStat", "iopThreadChoice", "iopThreadLag", "vu1ThreadChoice", "vuAot", "nominalSpeedPercent", "skipDuplicateFrames", "vu0RoundMode",
        "vsyncQueueSize", "vu1Instant", "vu1RoundMode",
        "vuFlagHack", "waitLoop",
        // LsfgSection lives on this tab. lsfgDllPath is deliberately NOT here: Reset restores
        // settings, and forgetting which file the user imported is not a setting being restored,
        // it is making them go and find their Lossless.dll again.
        "lsfgEnabled", "lsfgMultiplier", "lsfgPerformance", "lsfgFp16", "lsfgModel", "lsfgFlowScale", "lsfgTargetRate",
    ),
    // RendererTab.kt
    SettingsCategory.Graphics to listOf(
        "accurateBlendingUnit", "aspectRatio", "casMode", "casSharpness",
        "coalesceRenderPasses", "customAspectRatio", "customDriverId", "deinterlaceMode", "displayBilinear", "dumpReplaceableTextures", "fmvAspectRatio",
        "forceMaliFbFetch", "fsrSharpness", "fxaa", "gpuProfile", "hardwareDownloadMode",
        "hwAa1", "hwMipmap", "hwScaler", "hwRov", "maxAnisotropy", "orientation", "overlayArt", "overlayOpacity",
        "osdShowTextureReplacements", "portraitRenderTop", "landscapeRenderTop", "stretchY", "vrSideBySide", "vrSize", "vrDistance", "vrHeight", "autoProgressiveScan",
        "renderer", "screenResOverride", "sgsrSharpness",
        "shadeBoost", "shadeBoostBrightness", "shadeBoostContrast", "shadeBoostGamma",
        "shadeBoostSaturation", "shaderChainEnabled", "shaderChainParams", "shaderChainPreset", "shaderChainScale",
        "textureFiltering", "texturePreloading", "textureUpscale", "triFilter", "tvShader", "upscaleFloat",
        "upscaler", "useAngleOpenGL",
    ),
    // AudioTab.kt
    SettingsCategory.Audio to listOf(
        "audioBufferMs", "audioFastForwardVolume", "audioMuted", "audioOpenSLES",
        "audioRecordingCompatible", "audioSwapChannels", "audioTimeStretch",
        "audioVolume", "spu2LightweightMix", "spu2NeonReverb",
        "micType", "micDevice1", "micDevice2", "micLevel",
    ),
    // NetworkTab.kt
    SettingsCategory.Network to listOf(
        "dev9Dns1", "dev9EthApi", "dev9EthDevice", "dev9EthEnable", "dev9EthHosts", "dev9EthLogDhcp",
        "dev9EthLogDns", "dev9ModeDns1", "dev9ModeDns2", "localLinkAddress", "localLinkHost",
        "localLinkPeerId", "localLinkPort", "localLinkRoomCode",
    ),
    // OverlayTab.kt
    SettingsCategory.OnScreen to listOf(
        "osdColor", "osdPosition", "osdScale", "osdShowCpu", "osdShowFps", "osdShowFrameTimes", "osdShowGpu",
        "osdShowGpuStats", "osdShowGsStats", "osdShowHardwareInfo", "osdShowInputs",
        "osdShowMessages", "osdShowResolution", "osdShowSettings", "osdShowSpeed",
        "osdShowVersion", "osdShowVps",
    ),
    // FixesTab.kt — also owns the GameDB fixes and the recompiler toggles, which moved here
    // from Performance and from the retired Recompiler tab.
    SettingsCategory.Advanced to listOf(
        "enableFastBoot", "enableGameFixes", "pineEnabled", "pineSlot",
        "gamefixBlitInternalFps", "gamefixDmaBusy", "gamefixEETiming",
        "gamefixFullVu0Sync", "gamefixGifFifo", "gamefixGoemonTlb", "gamefixIbit",
        "gamefixInstantDma", "gamefixOphFlag", "gamefixSkipMpeg",
        "gamefixSoftwareRendererFmv", "gamefixVif1Stall", "gamefixVuAddSub",
        "gamefixVuOverflow", "gamefixVuSync", "gamefixXgkick",
        "eeClampMode", "vuClampMode", "vu1ClampMode",
        "enableFastmem", "recEE", "recIOP", "recVU0", "recVU1", "extraMemory", "cdvdPrecache",
        "alignSprite", "antiBlur", "autoFlush", "autoFlushSw", "bilinearUpscale", "cpuClutRender",
        "cpuFramebufferConversion", "cpuSpriteRenderBw", "cpuSpriteRenderLevel", "cropBottom",
        "cropLeft", "cropRight", "cropTop", "displayZoom", "disableDepthEmulation", "disableFramebufferFetch",
        "disableInterlaceOffset", "disablePartialInvalidation", "disableRenderFixes",
        "disableSafeFeatures", "disableShaderCache", "disableSwapChainPreRotation", "disableVertexShaderExpand", "dithering",
        "drawBuffering", "estimateTextureRegion", "forceEvenSpritePosition",
        "gpuPaletteConversion", "gpuTargetClut", "halfPixelOffset", "hwAccurateAlphaTest",
        "integerScaling", "limit24BitDepth", "manualUserHacks", "mergeSprite", "mipmapSw",
        "nativeScaling", "overrideTextureBarriers", "preloadFrameData", "readTargetsWhenClosing",
        "roundSprite", "screenOffsets", "showOverscan", "skipDrawEnd", "skipDrawStart",
        "spinCpuReadbacks", "spinGpuReadbacks", "swThreads", "swThreadsHeight",
        "textureInsideRt", "textureOffsetX", "textureOffsetY",
        "unscaledPaletteDraw",
        // Not a Settings field: the game database entries switched off for this game, which the
        // Fixes tab lists. Resetting the tab turns them back on. Global scope never has it.
        com.armsx2.config.GameDbOverrides.OFF_KEY,
    ),
    // Controls / Hotkeys / Skins / General / Info / Patches / About own no Settings fields —
    // Controls keeps its binds and tunables in ControllerMappings and has its own reset row.
)

/** Default values for just this category's fields, leaving every other tab untouched. */
internal fun Settings.resetCategory(category: SettingsCategory): Settings {
    val fields = SETTINGS_CATEGORY_FIELDS[category] ?: return this
    val current = toJson()
    val defaults = Settings().toJson()
    for (key in fields) {
        if (defaults.has(key)) current.put(key, defaults.get(key)) else current.remove(key)
    }
    return Settings.fromJson(current)
}

/** The per-game override keys belonging to [category], for a scoped per-game reset. */
internal fun categoryOverrideKeys(category: SettingsCategory): List<String> =
    SETTINGS_CATEGORY_FIELDS[category].orEmpty()

/** Reset can drop a pin even when its value matches the current database default. */
internal fun resetsOnlyDynamicPacing(overrides: JSONObject, category: SettingsCategory): Boolean =
    categoryOverrideKeys(category).filter(overrides::has) == listOf("dynamicPacing")

/** True when this tab has anything the Reset button could restore. */
internal fun categoryHasResettableSettings(category: SettingsCategory): Boolean =
    !SETTINGS_CATEGORY_FIELDS[category].isNullOrEmpty()

/** Strip [keys] from a per-game override blob; null when nothing is left to store. */
internal fun pruneOverrides(overrides: JSONObject, keys: List<String>): JSONObject? {
    for (key in keys) overrides.remove(key)
    return if (overrides.length() == 0) null else overrides
}
