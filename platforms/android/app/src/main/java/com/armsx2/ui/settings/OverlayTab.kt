package com.armsx2.ui.settings

import androidx.compose.foundation.ScrollState
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.armsx2.config.Settings
import com.armsx2.i18n.str
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.UiScale
import androidx.core.content.edit

/** OSD text colours as 0xRRGGBB, index-aligned with [OSD_COLOR_LABEL_KEYS]. 0 = default white.
 *  Deliberately light/desaturated: the OSD draws over gameplay with only a soft shadow behind
 *  it, so fully-saturated colours read badly on bright scenes.
 *  Internal, not private: the in-game quick menu cycles the same palette, and two copies would
 *  drift the moment one gains a colour. */
internal val OSD_COLORS = listOf(
    0x000000, // default (white — 0 means "unset" to the renderer)
    0x66FF66, // green
    0x66E0FF, // cyan
    0xFFE066, // yellow
    0xFFA64D, // orange
    0xFF6666, // red
    0xFF7AC8, // pink
    0xC08CFF, // purple
)

/** PCSX2 OsdOverlayPos ordinals for the four corners, in the order the pickers show them.
 *  The core's enum also has the five centre positions; those are deliberately not offered —
 *  a stats block down the middle of the screen sits on top of the game. */
internal val OSD_POSITIONS = listOf(1, 3, 7, 9)

/** i18n keys for [OSD_POSITIONS], same order. */
internal val OSD_POSITION_LABEL_KEYS = listOf(
    "overlay.osdPosition.topLeft", "overlay.osdPosition.topRight",
    "overlay.osdPosition.bottomLeft", "overlay.osdPosition.bottomRight",
)

/** i18n keys for [OSD_COLORS], same order. */
internal val OSD_COLOR_LABEL_KEYS = listOf(
    "overlay.osdColor.default", "overlay.osdColor.green", "overlay.osdColor.cyan",
    "overlay.osdColor.yellow", "overlay.osdColor.orange", "overlay.osdColor.red",
    "overlay.osdColor.pink", "overlay.osdColor.purple",
)

/**
 * Performance Overlay element toggles. Lets the user show/hide individual
 * parts of the on-screen stats overlay, under the Full / Minimal / Custom / Off choice that the
 * in-game menu also has.
 *
 * The GPU toggle is special: turning it off also stops the GPU timing
 * queries (timestamp queries + per-frame readback have real overhead), so
 * it's a genuine performance lever, not just a display option — see GS.cpp
 * SetGPUTimingEnabled. Each toggle persists to base AND applies live via the
 * native osdShow* setters (see [InGameOverlay.applySafeLiveDelta]).
 */
@Composable
fun OverlayTab(state: MutableState<Settings>) {
    val s = state.value
    val scroll = settingsScrollState()
    ControllerAutoScroll(scroll)

    fun apply(updated: Settings) = InGameOverlay.saveSettings(updated)

    Column(
        modifier = Modifier
            .fillMaxWidth(),
    ) {
        Text(
            str("overlay.intro.description"),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            fontSize = 14.sp,
            modifier = Modifier.padding(bottom = 8.dp),
        )

        // The same choice as the in-game menu and the hotkey. Every mode but Custom overrides the
        // per-stat switches, so they are only shown for Custom.
        remember { InGameOverlay.ensureOsdLoaded() }
        val modes = InGameOverlay.OsdMode.entries
        val mode = InGameOverlay.osdMode.value
        SegmentedRow(
            label = str("overlay.master.label"),
            options = modes.map(InGameOverlay::osdModeLabel),
            selectedIndex = modes.indexOf(mode),
            description = str("overlay.master.description"),
            onChange = { InGameOverlay.setOsdMode(modes[it]) },
        )
        SettingsDivider()
        if (mode == InGameOverlay.OsdMode.Custom) CustomOverlayRows(state)
        if (mode != InGameOverlay.OsdMode.Off) DeviceTemperaturesRow()

        // All three size sliders sit together. The first scales the emulator's OSD
        // (the perf/stat readout drawn over the game); the two below scale the app's own menus.
        // They used to be split across the tab AND shared one label key, so this slider read as
        // "UI Size (borders)" while actually driving osdScale — two settings, one name.
        IntSliderRow(
            label = str("overlay.osdSize.label"),
            value = s.osd.osdScale,
            min = 50,
            max = 250,
            description = str("overlay.osdSize.description"),
            valueFormatter = { "$it%" },
            onChange = { apply(s.copy(osd = s.osd.copy(osdScale = it))) },
            field = "osdScale",
        )
        SettingsDivider()

        // OSD text colour. A preset row rather than an RGB picker: SegmentedRow is already
        // controller-navigable (Left/Right/Confirm), whereas a colour wheel would demand
        // pointer input and strand pad-only devices. 0 = leave it white, so nobody's OSD
        // changes appearance until they choose to.
        SegmentedRow(
            label = str("overlay.osdColor.label"),
            options = OSD_COLOR_LABEL_KEYS.map { str(it) },
            selectedIndex = OSD_COLORS.indexOf(s.osd.osdColor).coerceAtLeast(0),
            description = str("overlay.osdColor.description"),
            onChange = { apply(s.copy(osd = s.osd.copy(osdColor = OSD_COLORS[it]))) },
            field = "osdColor",
        )

        // Which corner the stats block sits in. Defaults to top-right (the core's own default),
        // so this only moves for someone who asks it to.
        SegmentedRow(
            label = str("overlay.osdPosition.label"),
            options = OSD_POSITION_LABEL_KEYS.map { str(it) },
            selectedIndex = OSD_POSITIONS.indexOf(s.osd.osdPosition).coerceAtLeast(0),
            description = str("overlay.osdPosition.description"),
            onChange = { apply(s.copy(osd = s.osd.copy(osdPosition = OSD_POSITIONS[it]))) },
            field = "osdPosition",
        )

        // Quick-menu handedness. A plain pref, not a Settings field — see QuickMenuSide.
        // PS2 Mode's in-game menu has no side to dock to, so its lists leave this out.
        RegularUiOnly {
            val menuLeft = com.armsx2.ui.QuickMenuSide.left
            SegmentedRow(
                label = str("overlay.quickMenuSide.label"),
                options = listOf(str("overlay.quickMenuSide.left"), str("overlay.quickMenuSide.right")),
                selectedIndex = if (menuLeft.value) 0 else 1,
                description = str("overlay.quickMenuSide.description"),
                onChange = { com.armsx2.ui.QuickMenuSide.set(it == 0) },
            )
        }
        SettingsDivider()

        // Interface scaling sizes the regular UI's chrome and text; PS2 Mode draws the console's
        // own screens in the BIOS font, so its lists leave it out (changing it there only restarts them).
        RegularUiOnly {
            // Interface scaling (global, not per-game): resize the library / menu chrome
            // and text for different screen aspect ratios / handheld sizes. Does NOT
            // touch the game image or the on-screen touch controls.
            Text(
                str("overlay.interfaceScaling.description"),
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                fontSize = 14.sp,
                modifier = Modifier.padding(top = 4.dp, bottom = 6.dp),
            )
            IntSliderRow(
                label = str("overlay.uiSize.label"),
                value = (UiScale.borderScale.value * 100f).toInt(),
                min = (UiScale.MIN * 100f).toInt(),
                max = (UiScale.BORDER_MAX * 100f).toInt(),
                description = str("overlay.uiSize.description"),
                valueFormatter = { "$it%" },
                onChange = { UiScale.setBorderScale(it / 100f) },
            )
            SettingsDivider()
            IntSliderRow(
                label = str("overlay.uiFontSize.label"),
                value = (UiScale.fontScale.value * 100f).toInt(),
                min = (UiScale.MIN * 100f).toInt(),
                max = (UiScale.MAX * 100f).toInt(),
                description = str("overlay.uiFontSize.description"),
                valueFormatter = { "$it%" },
                onChange = { UiScale.setFontScale(it / 100f) },
            )
            SettingsDivider()
        }

        OverlayNotificationsRow(state)
        // Android hotkey pop-ups (Fast-Forward on/off, etc.) — separate from the emulator
        // OSD, pref-backed. Cancel-previous already stops them stacking; this switches
        // them off entirely for heavy fast-forward users.
        val ffToasts = remember { mutableStateOf(com.armsx2.runtime.MainActivityRuntime.prefs.getBoolean("ui.hotkeyToasts", true)) }
        ToggleRow(
            str("overlay.toggle.fastForwardPopups"),
            ffToasts.value,
            description = str("overlay.toggle.fastForwardPopups.desc"),
        ) {
            ffToasts.value = it
            com.armsx2.runtime.MainActivityRuntime.prefs.edit { putBoolean("ui.hotkeyToasts", it) }
        }
        SettingsDivider()
        // The free-software notice each game boot shows (#453). On by default; turned off it stays
        // off, applied at once and again at every app start.
        val freeNotice = remember { mutableStateOf(com.armsx2.runtime.MainActivityRuntime.prefs.getBoolean("ui.freeSoftwareNotice", true)) }
        ToggleRow(
            str("overlay.toggle.freeSoftwareNotice"),
            freeNotice.value,
            description = str("overlay.toggle.freeSoftwareNotice.desc"),
        ) {
            freeNotice.value = it
            com.armsx2.runtime.MainActivityRuntime.prefs.edit { putBoolean("ui.freeSoftwareNotice", it) }
            runCatching { kr.co.iefriends.pcsx2.NativeApp.setFreeSoftwareNotice(it) }
        }
    }
}

/** The stats that [InGameOverlay.OsdMode.Custom] shows. The other modes ignore these. */
@Composable
internal fun CustomOverlayRows(state: MutableState<Settings>) {
    val s = state.value
    fun apply(updated: Settings) = InGameOverlay.saveSettings(updated)
    ToggleRow(str("overlay.toggle.gpuUsage"), s.osd.osdShowGpu, field = "osdShowGpu") {
        apply(s.copy(osd = s.osd.copy(osdShowGpu = it)))
    }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.cpuUsage"), s.osd.osdShowCpu, field = "osdShowCpu") { apply(s.copy(osd = s.osd.copy(osdShowCpu = it))) }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.fps"), s.osd.osdShowFps, field = "osdShowFps") { apply(s.copy(osd = s.osd.copy(osdShowFps = it))) }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.vps"), s.osd.osdShowVps, field = "osdShowVps") { apply(s.copy(osd = s.osd.copy(osdShowVps = it))) }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.emulationSpeed"), s.osd.osdShowSpeed, field = "osdShowSpeed") { apply(s.copy(osd = s.osd.copy(osdShowSpeed = it))) }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.internalResolution"), s.osd.osdShowResolution, field = "osdShowResolution") { apply(s.copy(osd = s.osd.copy(osdShowResolution = it))) }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.gsStatistics"), s.osd.osdShowGsStats, field = "osdShowGsStats") { apply(s.copy(osd = s.osd.copy(osdShowGsStats = it))) }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.frameTimesGraph"), s.osd.osdShowFrameTimes, field = "osdShowFrameTimes") { apply(s.copy(osd = s.osd.copy(osdShowFrameTimes = it))) }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.hardwareInfo"), s.osd.osdShowHardwareInfo, field = "osdShowHardwareInfo") { apply(s.copy(osd = s.osd.copy(osdShowHardwareInfo = it))) }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.gpuPipelineStats"), s.osd.osdShowGpuStats, field = "osdShowGpuStats") { apply(s.copy(osd = s.osd.copy(osdShowGpuStats = it))) }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.emulatorVersion"), s.osd.osdShowVersion, field = "osdShowVersion") { apply(s.copy(osd = s.osd.copy(osdShowVersion = it))) }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.settingsSummary"), s.osd.osdShowSettings, field = "osdShowSettings") { apply(s.copy(osd = s.osd.copy(osdShowSettings = it))) }
    SettingsDivider()
    ToggleRow(str("overlay.toggle.controlInputs"), s.osd.osdShowInputs, field = "osdShowInputs") { apply(s.copy(osd = s.osd.copy(osdShowInputs = it))) }
    SettingsDivider()
}

/** Device temperatures (Cotcho). Not a core setting like the rows around it: the core has no way
 *  to read a temperature, so the app polls and pushes the values in. Drawn with the stats, so every
 *  mode but Off shows it. */
@Composable
internal fun DeviceTemperaturesRow() {
    val ctx = androidx.compose.ui.platform.LocalContext.current
    ToggleRow(str("osd.temps"), com.armsx2.Thermals.osdEnabled.value) {
        com.armsx2.Thermals.setOsdEnabled(ctx, it)
    }
    SettingsDivider()
}

/** The core's notifications do not depend on [InGameOverlay.osdMode]. */
@Composable
internal fun OverlayNotificationsRow(state: MutableState<Settings>) {
    val s = state.value
    ToggleRow(str("overlay.toggle.onScreenNotifications"), s.osd.osdShowMessages, field = "osdShowMessages") {
        InGameOverlay.saveSettings(s.copy(osd = s.osd.copy(osdShowMessages = it)))
    }
    SettingsDivider()
}
