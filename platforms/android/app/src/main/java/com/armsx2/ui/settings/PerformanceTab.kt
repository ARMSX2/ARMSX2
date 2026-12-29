package com.armsx2.ui.settings

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.remember
import androidx.compose.runtime.produceState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import kotlinx.coroutines.delay
import com.armsx2.config.ConfigStore
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.EmuState
import kr.co.iefriends.pcsx2.NativeApp
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.armsx2.config.Settings
import com.armsx2.i18n.str
import com.armsx2.ui.InGameOverlay
import androidx.core.content.edit
import kotlin.math.roundToInt

/** The lag bounds the IOP thread's picker offers, in EE cycles. 4915200 is one frame and the default of
 *  [com.armsx2.config.CpuSettings.iopThreadLag]; the others are the earlier choices. */
internal val IOP_THREAD_LAG_CHOICES = listOf(4096, 6144, 12288, 24576, 4915200)

/** The labels of a thread choice's picker, indexed by its value (Settings.THREAD_AUTO, THREAD_ON, THREAD_OFF). */
@Composable
internal fun threadChoiceOptions(): List<String> = listOf(str("common.auto"), str("common.on"), str("common.off"))

/**
 * Performance section of the in-game settings overlay.
 *
 * Mutates the live [Settings] state and routes the write through
 * [InGameOverlay.saveSettings], which picks the global or per-game
 * storage tier based on the overlay's current scope. Applies via
 * [Settings.applyTo] so toggles take effect immediately on a running
 * VM. Every visible setting maps 1-1 onto an EmuCore key (see Settings
 * field comments for the exact `<section>/<key>`).
 *
 * Column + verticalScroll instead of LazyColumn so the tab can sit
 * inside the wrap-content RootTabs container without needing a hard
 * height bound. List is short (~9 rows) so non-lazy is fine.
 */
@Composable
fun PerformanceTab(state: MutableState<Settings>) {
    val s = state.value
    val scroll = settingsScrollState()
    ControllerAutoScroll(scroll)

    fun apply(updated: Settings) = InGameOverlay.saveSettings(updated)

    Column(
        modifier = Modifier
            .fillMaxWidth(),
    ) {
        SpeedGameRows(state)
        SettingsDivider()
        ToggleRow(
            label = str("perf.lowLatencyMode.label"),
            value = s.hwFixes.vsyncQueueSize == 0,
            description = str("perf.lowLatencyMode.description"),
            field = "vsyncQueueSize",
        ) { enabled ->
            apply(s.copy(hwFixes = s.hwFixes.copy(vsyncQueueSize = if (enabled) 0 else 2)))
        }
        SettingsDivider()
        CollapsibleSection(str("perf.speedhacks.title"), initiallyExpanded = true) {
            SegmentedRow(
                label = str("perf.eeFpuRoundMode.label"),
                options = listOf(str("perf.round.nearest"), str("perf.round.negative"), str("perf.round.positive"), str("perf.round.chop")),
                selectedIndex = s.emuCore.eeFpuRoundMode.coerceIn(0, 3),
                description = str("perf.eeFpuRoundMode.description"),
                onChange = { apply(s.copy(emuCore = s.emuCore.copy(eeFpuRoundMode = it))) },
                field = "eeFpuRoundMode",
            )
            SettingsDivider()
            SegmentedRow(
                label = str("perf.vu0RoundMode.label"),
                options = listOf(str("perf.round.nearest"), str("perf.round.negative"), str("perf.round.positive"), str("perf.round.chop")),
                selectedIndex = s.emuCore.vu0RoundMode.coerceIn(0, 3),
                description = str("perf.vu0RoundMode.description"),
                onChange = { apply(s.copy(emuCore = s.emuCore.copy(vu0RoundMode = it))) },
                field = "vu0RoundMode",
            )
            SettingsDivider()
            SegmentedRow(
                label = str("perf.vu1RoundMode.label"),
                options = listOf(str("perf.round.nearest"), str("perf.round.negative"), str("perf.round.positive"), str("perf.round.chop")),
                selectedIndex = s.emuCore.vu1RoundMode.coerceIn(0, 3),
                description = str("perf.vu1RoundMode.description"),
                onChange = { apply(s.copy(emuCore = s.emuCore.copy(vu1RoundMode = it))) },
                field = "vu1RoundMode",
            )
            SettingsDivider()
            CollapsibleSection(str("speed.emulationSpeed"), initiallyExpanded = true) {
                ToggleRow(str("perf.frameLimit.label"), s.frameLimit.frameLimitEnable, field = "frameLimitEnable") {
                    apply(s.copy(frameLimit = s.frameLimit.copy(frameLimitEnable = it)))
                }
                IntSliderRow(
                    label = str("speed.normalSpeed"),
                    value = s.frameLimit.nominalSpeedPercent.coerceIn(10, 1000),
                    min = 10,
                    max = 1000,
                    description = str("perf.speedLimit.description"),
                    valueFormatter = { "$it%" },
                    onChange = { apply(s.copy(frameLimit = s.frameLimit.copy(nominalSpeedPercent = it))) },
                    field = "nominalSpeedPercent",
                )
                DescribedActionRow("speed:normal-reset", str("speed.resetNormalSpeed"), str("speed.resetNormalSpeed.description")) {
                    apply(s.copy(frameLimit = s.frameLimit.copy(nominalSpeedPercent = 100)))
                }
                SettingsDivider()
                SegmentedRow(
                    label = str("speed.fastForwardResolution"),
                    options = listOf(str("common.auto"), str("speed.fastForwardResolution.keep"), str("speed.fastForwardResolution.native")),
                    selectedIndex = s.frameLimit.fastForwardResolution,
                    description = str("speed.fastForwardResolution.description"),
                    field = "fastForwardResolution",
                ) { choice ->
                    apply(s.copy(frameLimit = s.frameLimit.copy(fastForwardResolution = choice)))
                }
            }
            CollapsibleSection(str("speed.frameTiming"), initiallyExpanded = true) {
                DisplayFrameCap(state)
            }
            SettingsDivider()
            // Per-region emulated vsync rate (PCSX2 EmuCore/GS FramerateNTSC / FrameratePAL)
            // — the PS2 refresh the game targets. Defaults 60/50 Hz (true 59.94/50.00).
            // Speed Limit % is relative to this; this is the rate, not a display cap.
            IntSliderRow(
                label = str("perf.ntscFramerate.label"),
                value = s.output.framerateNtsc.roundToInt().coerceIn(20, 75),
                min = 20,
                max = 75,
                description = str("perf.ntscFramerate.description"),
                // The true PS2 NTSC rate is 59.94 Hz, which rounds to the "60" stop.
                // Label that stop honestly and snap it to the exact default, so the
                // canonical rate stays recoverable (an integer slider can't dial 59.94).
                valueFormatter = { if (it == 60) "59.94 Hz" else "$it Hz" },
                onReset = { apply(s.copy(output = s.output.copy(framerateNtsc = 59.94f))) },
                onChange = { apply(s.copy(output = s.output.copy(framerateNtsc = if (it == 60) 59.94f else it.toFloat()))) },
                field = "framerateNtsc",
            )
            SettingsDivider()
            IntSliderRow(
                label = str("perf.palFramerate.label"),
                value = s.output.frameratePal.roundToInt().coerceIn(20, 75),
                min = 20,
                max = 75,
                description = str("perf.palFramerate.description"),
                valueFormatter = { "$it Hz" },
                onReset = { apply(s.copy(output = s.output.copy(frameratePal = 50f))) },
                onChange = { apply(s.copy(output = s.output.copy(frameratePal = it.toFloat()))) },
                field = "frameratePal",
            )

        }
        // Frame generation. Its own group above the speedhacks because it is not one: it
        // changes what is PRESENTED, not what is emulated, and it is the only row here that
        // depends on a file the user has to supply.
        SettingsDivider()
        if (!com.armsx2.BuildConfig.LINUX) com.armsx2.ui.common.LsfgSection(
            enabled = s.graphics.lsfgEnabled,
            multiplier = s.graphics.lsfgMultiplier,
            dllPath = s.graphics.lsfgDllPath,
            performance = s.graphics.lsfgPerformance,
            fp16 = s.graphics.lsfgFp16,
            model = s.graphics.lsfgModel,
            onModel = { m -> apply(s.copy(graphics = s.graphics.copy(lsfgModel = m))) },
            flowScale = s.graphics.lsfgFlowScale,
            targetRate = s.graphics.lsfgTargetRate,
        ) { on, mult, dll, perf, flow, target, half ->
            apply(s.copy(
                graphics = s.graphics.copy(
                    lsfgEnabled = on,
                    lsfgMultiplier = mult,
                    lsfgDllPath = dll,
                    lsfgPerformance = perf,
                    lsfgFp16 = half,
                    lsfgFlowScale = flow,
                    lsfgTargetRate = target,
                ),
            ))
        }

        SettingsDivider()
        CollapsibleSection(str("perf.advancedSpeedhacks.title")) {
            Spacer(Modifier.height(8.dp))
            // The lag bound is advanced: only the usual choices are offered, and a value the file holds
            // that is not one of them shows the nearest (the core clamps it to 4096..9830400, two frames, anyway).
            val lagChoices = IOP_THREAD_LAG_CHOICES
            SegmentedRow(
                label = str("perf.hack.iopThreadLag"),
                options = lagChoices.map { it.toString() },
                selectedIndex = lagChoices.indices.minByOrNull { kotlin.math.abs(lagChoices[it] - s.cpu.iopThreadLag) } ?: 1,
                description = str("perf.hack.iopThreadLag.desc"),
                field = "iopThreadLag",
            ) { apply(s.copy(cpu = s.cpu.copy(iopThreadLag = lagChoices[it]))) }
            ToggleRow(str("perf.hack.instantVu1"), s.cpu.vu1Instant, description = str("perf.hack.instantVu1.desc"), field = "vu1Instant") { apply(s.copy(cpu = s.cpu.copy(vu1Instant = it))) }
            ToggleRow(str("perf.hack.vuFlagHack"), s.cpu.vuFlagHack, description = str("perf.hack.vuFlagHack.desc"), field = "vuFlagHack") { apply(s.copy(cpu = s.cpu.copy(vuFlagHack = it))) }
            ToggleRow(str("perf.hack.fastCdvd"), s.cpu.fastCDVD, description = str("perf.hack.fastCdvd.desc"), field = "fastCDVD") { apply(s.copy(cpu = s.cpu.copy(fastCDVD = it))) }
            ToggleRow(str("perf.hack.intcStat"), s.cpu.intcStat, description = str("perf.hack.intcStat.desc"), field = "intcStat") { apply(s.copy(cpu = s.cpu.copy(intcStat = it))) }
            ToggleRow(str("perf.hack.waitLoop"), s.cpu.waitLoop, description = str("perf.hack.waitLoop.desc"), field = "waitLoop") { apply(s.copy(cpu = s.cpu.copy(waitLoop = it))) }
            ToggleRow(str("perf.hack.skipDupeFrames"), s.emuCore.skipDuplicateFrames, description = str("perf.hack.skipDupeFrames.desc"), field = "skipDuplicateFrames") { apply(s.copy(emuCore = s.emuCore.copy(skipDuplicateFrames = it))) }
        }
    }
}


@Composable
private fun SpeedGroup(key: String, quick: Boolean, content: @Composable () -> Unit) {
    if (quick) {
        com.armsx2.ui.emulation.PauseHeading(key)
        Column { content() }
    } else {
        CollapsibleSection(str(key), initiallyExpanded = true, content = content)
    }
}

@Composable
internal fun SpeedGameRows(state: MutableState<Settings>, quick: Boolean = false, deviceClocks: @Composable () -> Unit = {}) {
    val s = state.value
    fun apply(updated: Settings) = InGameOverlay.saveSettings(updated)

    SpeedGroup("speed.gamePerformance", quick) {
        ToggleRow(
            label = str("speed.automaticTuning"),
            value = s.emuCore.autoTune,
            description = str("perf.autoTune.description"),
            field = "autoTune",
        ) { apply(s.copy(emuCore = s.emuCore.copy(autoTune = it))) }
        if (InGameOverlay.editingGame) DynamicPacingRow(state)
        ToggleRow(
            label = str("perf.panelSync.label"),
            value = s.display.panelSync,
            description = str("perf.panelSync.description"),
            field = "panelSync",
        ) { apply(s.copy(display = s.display.copy(panelSync = it))) }
    }
    SpeedGroup("speed.eeTiming", quick) {
            IntSliderRow(
                label = str("perf.eeCycleRate.label"),
                value = s.cpu.eeCycleRate,
                min = -3,
                max = 3,
                description = str("perf.eeCycleRate.description"),
                valueFormatter = { rate ->
                    when (rate) {
                        -3 -> "50%"
                        -2 -> "60%"
                        -1 -> "75%"
                        0 -> "100%"
                        1 -> "130%"
                        2 -> "180%"
                        3 -> "300%"
                        else -> "$rate"
                    }
                },
                onChange = { apply(s.copy(cpu = s.cpu.copy(eeCycleRate = it))) },
                field = "eeCycleRate",
            )
            SettingsDivider()
            IntSliderRow(
                label = str("perf.eeCycleSkip.label"),
                value = s.cpu.eeCycleSkip,
                min = 0,
                max = 3,
                description = str("pause.skipWarning"),
                onChange = { apply(s.copy(cpu = s.cpu.copy(eeCycleSkip = it))) },
                field = "eeCycleSkip",
            )
    }
    deviceClocks()
    SpeedGroup("speed.threads", quick) {
            SegmentedRow(
                label = str("renderer.gsBackThread.label"),
                options = threadChoiceOptions(),
                selectedIndex = s.display.gsSplitChoice,
                description = str("renderer.gsSplit.description"),
                field = "gsSplitChoice",
            ) { apply(s.copy(display = s.display.copy(gsSplitChoice = it))) }
            SegmentedRow(
                label = str("perf.hack.vu1Thread"),
                options = threadChoiceOptions(),
                selectedIndex = s.cpu.vu1ThreadChoice,
                description = str("perf.hack.vu1Thread.desc"),
                field = "vu1ThreadChoice",
            ) { apply(s.copy(cpu = s.cpu.copy(vu1ThreadChoice = it))) }
            SegmentedRow(
                label = str("perf.hack.iopThread"),
                options = threadChoiceOptions(),
                selectedIndex = s.cpu.iopThreadChoice,
                description = str("perf.hack.iopThreadChoice.desc"),
                field = "iopThreadChoice",
            ) { apply(s.copy(cpu = s.cpu.copy(iopThreadChoice = it))) }
            ToggleRow(str("perf.hack.vuAot"), s.cpu.vuAot, description = str("perf.hack.vuAot.desc"), field = "vuAot") { apply(s.copy(cpu = s.cpu.copy(vuAot = it))) }
    }
    AutoTuneSection()
}

@Composable
private fun DynamicPacingRow(state: MutableState<Settings>) {
    val serial = InGameOverlay.currentSerial.value ?: return
    var selected by remember(serial, state.value) { androidx.compose.runtime.mutableIntStateOf(
        ConfigStore.loadOverrides(serial)?.let { if (!it.has("dynamicPacing")) 0 else if (it.optBoolean("dynamicPacing")) 1 else 2 } ?: 0
    ) }
    SegmentedRow(
        label = str("perf.dynamicPacing.label"),
        options = listOf(str("speed.followGameDatabase"), str("common.on"), str("common.off")),
        selectedIndex = selected,
        description = str("perf.dynamicPacing.description"),
        field = "dynamicPacing",
    ) { choice ->
        if (!InGameOverlay.editingGame || InGameOverlay.currentSerial.value != serial || choice == selected) return@SegmentedRow
        val stored = ConfigStore.loadOverrides(serial) ?: org.json.JSONObject()
        if (choice == 0) stored.remove("dynamicPacing")
        else stored.put("dynamicPacing", choice == 1)
        // An explicit override changes ownership even when its value matches the database.
        if (choice != 0 && state.value.emuCore.autoTune) stored.put("autoTune", false)
        ConfigStore.saveOverrides(serial, stored)
        val autoTuneKept = ConfigStore.resolveForGame(serial).emuCore.autoTune == state.value.emuCore.autoTune
        InGameOverlay.applyStored(serial, pacingOnly = autoTuneKept)
        selected = choice
    }
}

internal fun effectiveFrameCapChoices(videoRate: Float): List<Int> =
    listOf(0) + (1..120).filter { videoRate.isFinite() && it < videoRate - 0.5f }

@Composable
private fun DisplayFrameCap(state: MutableState<Settings>) {
    val s = state.value
    val videoRate by produceState(0f, MainActivityRuntime.eState.value) {
        while (true) {
            value = if (MainActivityRuntime.nativeReady.value && MainActivityRuntime.eState.value != EmuState.STOPPED)
                runCatching { NativeApp.getNominalFrameRate() }.getOrDefault(0f)
            else minOf(state.value.output.frameratePal, state.value.output.framerateNtsc)
            delay(500)
        }
    }
    val choices = effectiveFrameCapChoices(videoRate)
    val cap = s.frameLimit.fpsLimit
    if (cap > 0 && cap !in choices) HelpText(str("speed.ineffectiveCap").format(cap))
    val selected = choices.indexOf(cap)
    val off = str("common.off")
    if (choices.size > 1) IntSliderRow(
        label = str("speed.displayCap"),
        value = if (selected < 0) 0 else cap,
        min = 0,
        max = choices.last().coerceAtLeast(1),
        description = str("speed.displayCap.description"),
        valueFormatter = { if (it == 0) off else "$it FPS" },
        onChange = { if (it in choices) InGameOverlay.saveSettings(state.value.copy(frameLimit = state.value.frameLimit.copy(fpsLimit = it))) },
        field = "fpsLimit",
    )
    IntSliderRow(
        label = str("speed.fixedSkip"),
        value = s.frameLimit.frameSkip.coerceIn(0, 5),
        min = 0,
        max = 5,
        description = str("speed.fixedSkip.description"),
        valueFormatter = { if (it == 0) off else "$it" },
        onChange = { InGameOverlay.saveSettings(state.value.copy(frameLimit = state.value.frameLimit.copy(frameSkip = it))) },
        field = "frameSkip",
    )
}

@Composable
internal fun DevicePerformanceRows() {
        // ---- Sustained Performance (#128) ---------------------------------------
        // Asks Android to hold a steady, thermally-sustainable clock instead of
        // boost-then-throttle. Better for long sessions on handhelds, but it CAPS the
        // peak clock so peak-hungry games can lose fps — a user choice, default Off.
        // Global pref, applied at launch (MainActivityRuntime.onCreate) and live here via the window.
        if (android.os.Build.VERSION.SDK_INT >= 24 && (androidx.compose.ui.platform.LocalContext.current.getSystemService(android.content.Context.POWER_SERVICE) as? android.os.PowerManager)?.isSustainedPerformanceModeSupported == true) {
            val sustained = remember { androidx.compose.runtime.mutableStateOf(com.armsx2.runtime.MainActivityRuntime.prefs.getBoolean("ui.sustainedPerf", false)) }
            SegmentedRow(
                label = str("perf.sustainedPerformance.label"),
                options = listOf(str("common.off"), str("common.on")),
                selectedIndex = if (sustained.value) 1 else 0,
                description = str("perf.sustainedPerformance.description") +
                    if (com.armsx2.runtime.AynClocks.capping()) "\n\n" + str("underclock.sustainedNote") else "",
                onChange = {
                    val on = it == 1
                    sustained.value = on
                    com.armsx2.runtime.MainActivityRuntime.prefs.edit {
                        putBoolean(
                            "ui.sustainedPerf",
                            on
                        )
                    }
                    if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.N) {
                        runCatching {
                            (com.armsx2.runtime.MainActivityRuntime.surface.value?.context as? android.app.Activity)
                                ?.window?.setSustainedPerformanceMode(on)
                        }
                    }
                },
            )
        }
        // ---- CPU clock hint (ADPF) ---------------------------------------------
        // PerformanceHintManager: reports the per-frame CPU work to the OS scheduler so it can
        // raise the EE/GS/MTVU threads' CPU frequency toward the frame deadline, countering the
        // DVFS governor under-clocking emulation's bursty load. EXPERIMENTAL, default OFF.
        // No-op below API 33. Applied at launch (MainActivityRuntime) + live here.
        if (android.os.Build.VERSION.SDK_INT >= 33) {
            val adpf = remember { androidx.compose.runtime.mutableStateOf(com.armsx2.runtime.MainActivityRuntime.prefs.getBoolean("ui.adpf", false)) }
            SegmentedRow(
                label = str("perf.adpf.label"),
                options = listOf(str("common.off"), str("common.on")),
                selectedIndex = if (adpf.value) 1 else 0,
                description = str("perf.adpf.description"),
                onChange = {
                    val on = it == 1
                    adpf.value = on
                    com.armsx2.runtime.MainActivityRuntime.prefs.edit { putBoolean("ui.adpf", on) }
                    runCatching { kr.co.iefriends.pcsx2.NativeApp.setAdpfEnabled(on) }
                },
            )
        }
}

@Composable
internal fun SpeedOutputRows(state: MutableState<Settings>) {
    val s = state.value
    fun apply(updated: Settings) = InGameOverlay.saveSettings(updated)
        // ---- Display Resolution (HW scaler), NetherSX2-style ----------------
        // Shrinks the game's OUTPUT surface (hardware-composer upscales to the
        // screen) to cut GPU present cost, heat and battery. Global pref (not a
        // Settings field) applied live to the active output surface.
        run {
            // Per-game scoped (Duda, 2026-07-28): this used to write MainActivityRuntime.prefs
            // directly, so changing it in Game scope silently moved the Global value too —
            // there was no per-game copy to write. Now it routes through the same
            // saveSettings() path as every other row in this tab.
            SegmentedRow(
                label = str("perf.displayResolution.label"),
                options = listOf(str("perf.displayResolution.screen"), str("perf.displayResolution.3xPs2"), str("perf.displayResolution.2xPs2"), str("perf.displayResolution.1xPs2")),
                selectedIndex = when (s.output.hwScaler) { 3 -> 1; 2 -> 2; 1 -> 3; else -> 0 },
                description = str("perf.displayResolution.description"),
                onChange = {
                    apply(s.copy(output = s.output.copy(hwScaler = when (it) { 1 -> 3; 2 -> 2; 3 -> 1; else -> 0 })))
                    com.armsx2.runtime.MainActivityRuntime.surface.value?.applyOutputScale()
                },
                field = "hwScaler",
            )
        }
        SettingsDivider()
        // ---- Screen resolution override (#398) ------------------------------
        // Forces the game's OUTPUT surface to a fixed 16:9 resolution instead of the
        // detected panel size — fixes 16:10 / mis-detected panels (e.g. reported 1920x1200
        // on a 1080p screen) that squish 16:9 games and widescreen patches. Global pref,
        // live-applied to the output surface; composes with the HW scaler above.
        run {
            // Per-game scoped for the same reason as the HW scaler above.
            val presets = listOf("auto", "2560x1440", "1920x1080", "1280x720")
            SegmentedRow(
                label = str("perf.screenRes.label"),
                options = listOf(str("perf.screenRes.auto"), "1440p", "1080p", "720p"),
                selectedIndex = presets.indexOf(s.output.screenResOverride).let { if (it >= 0) it else 0 },
                description = str("perf.screenRes.description"),
                onChange = { idx ->
                    apply(s.copy(output = s.output.copy(screenResOverride = presets[idx])))
                    com.armsx2.runtime.MainActivityRuntime.surface.value?.applyOutputScale()
                },
                field = "screenResOverride",
            )
        }
}

@Composable
internal fun SpeedClampingRows(state: MutableState<Settings>) {
    val s = state.value
    fun apply(updated: Settings) = InGameOverlay.saveSettings(updated)
            // Recompiler float-clamping accuracy (PCSX2 parity). Higher = more
            // accurate float handling (fixes SPS / missing geometry / VU glitches)
            // at a speed cost. Needs a recompiler reset, so restart the game.
            SegmentedRow(
                label = str("perf.eeFpuClamping.label"),
                options = listOf(str("perf.clamp.none"), str("perf.clamp.normal"), str("perf.clamp.extra"), str("perf.clamp.full"), str("perf.clamp.exact")),
                selectedIndex = s.cpu.eeClampMode.coerceIn(0, 4),
                description = str("perf.eeFpuClamping.description"),
                onChange = { apply(s.copy(cpu = s.cpu.copy(eeClampMode = it))) },
                field = "eeClampMode",
            )
            SettingsDivider()
            SegmentedRow(
                label = str("perf.vuClamping.label"),
                options = listOf(str("perf.clamp.none"), str("perf.clamp.normal"), str("perf.clamp.extra"), str("perf.clamp.extraSign"), str("perf.clamp.exact")),
                selectedIndex = s.cpu.vuClampMode.coerceIn(0, 4),
                description = str("perf.vuClamping.description"),
                onChange = { apply(s.copy(cpu = s.cpu.copy(vuClampMode = it))) },
                field = "vuClampMode",
            )
            SettingsDivider()
            SegmentedRow(
                label = str("perf.vu1Clamping.label"),
                options = listOf(str("perf.clamp.followVu0"), str("perf.clamp.none"), str("perf.clamp.normal"), str("perf.clamp.extra"), str("perf.clamp.extraSign"), str("perf.clamp.exact")),
                selectedIndex = if (s.cpu.vu1ClampMode < 0) 0 else s.cpu.vu1ClampMode.coerceIn(0, 4) + 1,
                description = str("perf.vu1Clamping.description"),
                onChange = { apply(s.copy(cpu = s.cpu.copy(vu1ClampMode = it - 1))) },
                field = "vu1ClampMode",
            )
            SettingsDivider()
}
