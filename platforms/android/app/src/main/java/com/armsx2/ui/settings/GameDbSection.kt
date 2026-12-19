package com.armsx2.ui.settings

import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import com.armsx2.EmuState
import com.armsx2.config.ConfigStore
import com.armsx2.config.GameDbFields
import com.armsx2.config.GameDbOverrides
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.ps2.LocalPs2Collector
import com.armsx2.ui.ps2.Ps2Collected
import com.armsx2.ui.ps2.Ps2Node

/** Automatic settings for the current game, optionally editable in the full settings screen. */
@Composable
internal fun GameDbSection(state: MutableState<Settings>, editable: Boolean = true) {
    val serial = InGameOverlay.currentSerial.value?.takeIf { it.isNotBlank() } ?: return
    if (InGameOverlay.settingsScope.value != SettingsScope.Game) return
    val entries = remember(serial) { GameDbOverrides.entriesFor(serial) }
    if (entries.isEmpty()) {
        GameDbReadOnlyLine("no-entries", str("gamedb.noEntries"))
        return
    }

    val s = state.value
    // Bumped after every switch: the switched-off list and the claims live in the store, not in
    // `s`, so a change here that leaves `s` alone still has to recompute them.
    var version by remember(serial) { mutableIntStateOf(0) }
    val global = remember(serial, s, version) { ConfigStore.loadGlobal() }
    // Whether an entry applies is decided on what is stored. `s` is what the screens show, which
    // has the database's values in it, and several of those are what makes hardware fixes look
    // set by hand.
    val stored = remember(serial, s, version) { ConfigStore.resolveForGame(serial) }
    val off = remember(serial, s, version) { GameDbOverrides.switchedOff(serial) }
    val claimedBySetting = remember(serial, s, version) {
        GameDbOverrides.keysClaimedBySettings(serial, stored, global)
    }
    val manualHardwareFixes = remember(stored) { stored.anyUserHackEnabled() }

    val states = entries.associateWith {
        GameDbOverrides.stateOf(it, off, claimedBySetting, stored, manualHardwareFixes)
    }
    val active = entries.filter { states[it] == GameDbOverrides.EntryState.InForce }
    val suppressed = entries.filter { states[it] != GameDbOverrides.EntryState.InForce }
    val storedValues = stored.toJson()
    val runningValues = HashMap<String, Any>()
    val changes = HashMap<GameDbOverrides.Entry, Pair<Any, Any>>()
    // Follow database order: a floor and cap on the same field may both apply.
    for (entry in active) {
        val how = GameDbFields.sets[entry.name] ?: continue
        val before = runningValues[how.field] ?: storedValues.opt(how.field) ?: continue
        val after = GameDbFields.effective(how, before, entry.value) ?: continue
        changes[entry] = before to after
        runningValues[how.field] = after
    }
    CollapsibleSection("${str("gamedb.title")} (${active.size})") {
        HelpText(str(if (editable) "gamedb.help" else "gamedb.readOnly.help"))
        for ((title, group) in listOf(str("gamedb.active") to active, str("gamedb.suppressed") to suppressed)) {
            if (group.isEmpty()) continue
            CollapsibleSection("$title (${group.size})", initiallyExpanded = true) {
                for (entry in group) {
                    androidx.compose.runtime.key(entry.name) {
                        val entryState = states.getValue(entry)
                        val switchedOff = entryState == GameDbOverrides.EntryState.SwitchedOff
                        val bySetting = entryState == GameDbOverrides.EntryState.YourSetting
                        val description = when (entryState) {
                            GameDbOverrides.EntryState.SwitchedOff -> str("gamedb.state.off")
                            GameDbOverrides.EntryState.YourSetting -> str("gamedb.state.yourSetting")
                            GameDbOverrides.EntryState.AutoFixesOff -> str("gamedb.state.autoFixesOff")
                            GameDbOverrides.EntryState.ManualFixes -> str("gamedb.state.manualFixes")
                            GameDbOverrides.EntryState.InForce -> null
                        }
                        val change = changes[entry]
                        val storedField = GameDbFields.sets[entry.name]?.field
                        val storedValue = storedField?.let(storedValues::opt)
                        val value = if (change != null) {
                            "${fieldValue(entry, change.first)} → ${fieldValue(entry, change.second)}"
                        } else if (entryState != GameDbOverrides.EntryState.InForce && storedValue != null) {
                            val effective = storedField?.let(runningValues::get) ?: storedValue
                            "${fieldValue(entry, storedValue)} → ${fieldValue(entry, effective)}"
                        } else entryValue(entry)
                        val label = "${entryName(entry)}: $value"
                        val detail = if (entryState != GameDbOverrides.EntryState.InForce && storedValue != null)
                            listOfNotNull(description, "${str("gamedb.databaseValue")} ${entryValue(entry)}").joinToString(" · ")
                        else description
                        if (!editable || entryState == GameDbOverrides.EntryState.AutoFixesOff ||
                            entryState == GameDbOverrides.EntryState.ManualFixes
                        ) {
                            GameDbReadOnlyLine(entry.name, listOfNotNull(label, detail).joinToString(" · "))
                        } else {
                            ToggleRow(
                                label = label,
                                value = entryState == GameDbOverrides.EntryState.InForce,
                                description = detail,
                                onChange = { apply ->
                                    if (apply) {
                                        if (switchedOff) GameDbOverrides.setSwitchedOff(serial, entry.name, false)
                                        if (bySetting) GameDbOverrides.releaseSetting(serial, entry, global)
                                    } else {
                                        GameDbOverrides.setSwitchedOff(serial, entry.name, true)
                                    }
                                    commit(serial, state, pacingOnly = entry.name == "dynamicPacing")
                                    version++
                                },
                            )
                        }
                    }
                }
            }
        }
    }
    SettingsDivider()
}

/**
 * Put a switch into effect. The switch changes this game's stored settings directly rather than
 * through InGameOverlay.saveSettings, whose pinning would put straight back a per-game value that
 * a switch just released.
 */
private fun commit(serial: String, state: MutableState<Settings>, pacingOnly: Boolean) {
    val resolved = ConfigStore.resolveForGame(serial)
    // The screens show what the game runs; the game's file and the core get what is stored.
    val shown = ConfigStore.resolveForDisplay(serial)
    state.value = shown
    InGameOverlay.settingsState.value = shown
    val running = MainActivityRuntime.nativeReady.value &&
        MainActivityRuntime.eState.value != EmuState.STOPPED &&
        MainActivityRuntime.currentGame.value?.settingsKey == serial
    runCatching {
        if (running) {
            resolved.applyToRunningGame(serial, pacingOnly)
        } else {
            // Rewrites the file only if the game has one. Otherwise the next boot writes it
            // (MainActivityRuntime stages it from this game's stored settings).
            resolved.writeGameSettingsIni(ConfigStore.loadGlobal(), serial)
        }
    }
}

@Composable
private fun entryName(entry: GameDbOverrides.Entry): String {
    val key = when (entry.name) {
        "eeRoundMode" -> "perf.eeFpuRoundMode.label"
        "eeDivRoundMode" -> "gamedb.name.eeDivRoundMode"
        "vu0RoundMode" -> "perf.vu0RoundMode.label"
        "vu1RoundMode" -> "perf.vu1RoundMode.label"
        "eeClampMode" -> "perf.eeFpuClamping.label"
        "vu0ClampMode" -> "gamedb.name.vu0ClampMode"
        "vu1ClampMode" -> "perf.vu1Clamping.label"
        "mvuFlag" -> "perf.hack.vuFlagHack"
        "instantVU1" -> "perf.hack.instantVu1"
        "dynamicPacing" -> "perf.dynamicPacing.label"
        "eeCycleRate" -> "perf.eeCycleRate.label"
        "FpuMul" -> "gamedb.name.fpuMul"
        "GoemonTlb" -> "perf.fix.goemonTlb"
        "SoftwareRendererFMV" -> "perf.fix.fmvSoftware"
        "SkipMPEG" -> "perf.fix.skipMpeg"
        "OPHFlag" -> "perf.fix.ophFlag"
        "EETiming" -> "perf.fix.eeTiming"
        "InstantDMA" -> "perf.fix.instantDma"
        "DMABusy" -> "perf.fix.dmaBusy"
        "GIFFIFO" -> "perf.fix.gifFifo"
        "VIFFIFO" -> "gamedb.name.vifFifo"
        "VIF1Stall" -> "perf.fix.vif1Stall"
        "VuAddSub" -> "perf.fix.vuAddSub"
        "Ibit" -> "perf.fix.iBit"
        "VUSync" -> "perf.fix.vuSync"
        "VUOverflow" -> "perf.fix.vuOverflow"
        "XGKick" -> "perf.fix.extraXgkick"
        "BlitInternalFPS" -> "perf.fix.blitFps"
        "FullVU0Sync" -> "perf.fix.fullVu0Sync"
        "autoFlush" -> "fixes.autoFlush.label"
        "cpuFramebufferConversion" -> "fixes.cpuFramebufferConversion.label"
        "readTCOnClose" -> "fixes.readTargetsWhenClosing.label"
        "disableDepthSupport" -> "fixes.disableDepthEmulation.label"
        "preloadFrameData" -> "fixes.preloadFrameData.label"
        "disablePartialInvalidation" -> "fixes.disablePartialInvalidation.label"
        "textureInsideRT" -> "fixes.textureInsideRt.label"
        "limit24BitDepth" -> "fixes.limit24BitDepth.label"
        "alignSprite" -> "fixes.alignSprite.label"
        "mergeSprite" -> "fixes.mergeSprite.label"
        "mipmap" -> "renderer.hwMipmapping.label"
        "accurateAlphaTest" -> "fixes.hwAccurateAlphaTest.label"
        "forceEvenSpritePosition" -> "gamedb.name.forceEvenSpritePosition"
        "bilinearUpscale" -> "fixes.upscaledFiltering"
        "nativePaletteDraw" -> "fixes.unscaledPaletteDraw.label"
        "estimateTextureRegion" -> "fixes.estimateTextureRegion.label"
        "drawBuffering" -> "fixes.drawBuffering.label"
        "rewriteLargeST", "rewriteLargeSTCoords" -> "gamedb.name.rewriteLargeST"
        "PCRTCOffsets" -> "fixes.screenOffsets.label"
        "PCRTCOverscan" -> "fixes.showOverscan.label"
        "coalesceRenderPasses" -> "renderer.coalesceRenderPasses.label"
        "trilinearFiltering" -> "renderer.trilinear.label"
        "skipDrawStart" -> "fixes.skipDrawStart.label"
        "skipDrawEnd" -> "fixes.skipDrawEnd.label"
        "halfPixelOffset" -> "fixes.halfPixelOffset.label"
        "roundSprite" -> "fixes.roundSprite.label"
        "nativeScaling" -> "fixes.upscalingFixes.label"
        "texturePreloading" -> "renderer.texturePreloading.label"
        "deinterlace" -> "renderer.deinterlacing.label"
        "cpuSpriteRenderBW" -> "fixes.cpuSprite.width"
        "cpuSpriteRenderLevel" -> "fixes.cpuSprite.coverage"
        "cpuCLUTRender" -> "fixes.cpuClutRender.label"
        "gpuTargetCLUT" -> "fixes.gpuTargetClut.label"
        "gpuPaletteConversion" -> "fixes.gpuPaletteConversion.label"
        "minimumBlendingLevel" -> "gamedb.name.minBlending"
        "maximumBlendingLevel" -> "gamedb.name.maxBlending"
        // A ceiling that only bites on devices that pay for each read of the frame being drawn (a
        // copy of it, or a barrier), so the name says when it applies. Splashdown is the one user.
        "copyRoadMaximumBlendingLevel" -> "gamedb.name.copyRoadMaxBlending"
        "fieldShift" -> "gamedb.name.fieldShift"
        "hwDownloadMode" -> "renderer.hardwareDownloadMode.label"
        // The database's own name, which is also what the log prints: better than nothing for
        // an entry added upstream after this list.
        else -> return entry.name
    }
    return str(key)
}

@Composable
private fun GameDbReadOnlyLine(id: String, text: String) {
    val collector = LocalPs2Collector.current
    if (collector != null) {
        Ps2Collected(collector, Ps2Node.Line("gamedb-$id", text))
    } else {
        HelpText(text)
    }
}

@Composable
private fun fieldValue(entry: GameDbOverrides.Entry, value: Any): String = when (value) {
    is Boolean -> str(if (value) "common.on" else "common.off")
    is Int -> {
        if (entry.name == "vu1ClampMode" && value < 0) str("perf.clamp.followVu0")
        else entryValue(entry, value)
    }
    else -> value.toString()
}

@Composable
private fun entryValue(entry: GameDbOverrides.Entry, v: Int = entry.value): String {
    fun pick(vararg options: String): String = options.getOrNull(v) ?: v.toString()
    val on = str("common.on")
    val off = str("common.off")
    return when (entry.name) {
        "eeRoundMode", "eeDivRoundMode", "vu0RoundMode", "vu1RoundMode" -> pick(
            str("perf.round.nearest"), str("perf.round.negative"), str("perf.round.positive"), str("perf.round.chop"),
        )
        "eeClampMode" -> pick(
            str("perf.clamp.none"), str("perf.clamp.normal"), str("perf.clamp.extra"), str("perf.clamp.full"), str("perf.clamp.exact"),
        )
        "vu0ClampMode", "vu1ClampMode" -> pick(
            str("perf.clamp.none"), str("perf.clamp.normal"), str("perf.clamp.extra"), str("perf.clamp.extraSign"), str("perf.clamp.exact"),
        )
        "eeCycleRate" -> if (v > 0) "+$v" else v.toString()
        "autoFlush" -> pick(str("fixes.opt.off"), str("fixes.opt.sprites"), str("fixes.allPrimitives"))
        "textureInsideRT" -> pick(str("fixes.opt.off"), str("fixes.opt.inside"), str("fixes.opt.merge"))
        "limit24BitDepth" -> pick(str("fixes.opt.off"), str("fixes.opt.upper"), str("fixes.opt.lower"))
        "halfPixelOffset" -> pick(
            str("fixes.opt.off"), str("fixes.opt.normal"), str("fixes.opt.special"), str("fixes.opt.aggr"),
            str("fixes.opt.native"), str("fixes.opt.nwTex"),
        )
        "roundSprite" -> pick(str("fixes.opt.off"), str("fixes.opt.half"), str("fixes.opt.full"))
        "nativeScaling" -> pick(
            str("fixes.opt.off"), str("fixes.opt.normal"), str("fixes.opt.aggr"), str("fixes.opt.normalPlus"), str("fixes.opt.aggrPlus"),
        )
        "cpuCLUTRender" -> pick(str("fixes.opt.off"), str("fixes.opt.normal"), str("fixes.opt.aggr"))
        "trilinearFiltering" -> pick(off, "PS2", str("fixes.opt.forced"))
        "texturePreloading" -> pick(off, str("gamedb.partial"), str("fixes.opt.full"))
        "deinterlace" -> pick(
            str("fixes.opt.auto"), off, str("fixes.weaveTff"), str("fixes.weaveBff"), str("fixes.bobTff"), str("fixes.bobBff"),
            str("fixes.blendTff"), str("fixes.blendBff"), str("fixes.adaptTff"), str("fixes.adaptBff"),
        )
        "minimumBlendingLevel", "maximumBlendingLevel", "copyRoadMaximumBlendingLevel" ->
            pick("Minimum", "Basic", "Medium", "High", "Full", "Maximum")
        "hwDownloadMode" -> pick("Accurate", "Force Full", "No Readbacks", "Unsync", "Disabled", "Async")
        "cpuSpriteRenderBW" -> if (v <= 0) off else "${v * 64}px"
        "gpuPaletteConversion" -> when (v) { 0 -> off; 1 -> on; else -> str("gamedb.value.paletteWithFullPreload") }
        "bilinearUpscale" -> pick(str("fixes.opt.auto"), str("fixes.bilinear.force"), str("fixes.nearest.force"))
        "cpuSpriteRenderLevel" -> cpuSpriteCoverageLabels().getOrNull(v.coerceIn(0, 2)) ?: v.toString()
        "gpuTargetCLUT" -> pick(off, str("fixes.gpuClut.exact"), str("fixes.insideTarget"))
        "mipmap" -> v.toString()
        "skipDrawStart", "skipDrawEnd" -> v.toString()
        // Everything left is an on/off fix; the game fixes are only ever listed switched on.
        else -> if (v != 0) on else off
    }
}
