package com.armsx2.ui

import androidx.compose.runtime.mutableStateOf
import com.armsx2.EmuState
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.settings.UPSCALE_OPTIONS
import com.armsx2.config.AutoTuneStore
import com.armsx2.config.ConfigStore
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import kr.co.iefriends.pcsx2.NativeApp

object InGameOverlay {
    val settingsState = mutableStateOf(Settings())
    val settingsScope = mutableStateOf(SettingsScope.Global)
    val currentSerial = mutableStateOf<String?>(null)
    val editingGame: Boolean get() = settingsScope.value == SettingsScope.Game && !currentSerial.value.isNullOrBlank()
    val hardcoreOn = mutableStateOf(false)
    val frameLimitOn = mutableStateOf(true)

    /** OSD hotkey mode. The hotkey now CYCLES rather than plain on/off (Cotcho): Full (every
     *  stat) → Min (fps + CPU/EE/VU line) → Custom (the user's saved per-stat selection) → Off →
     *  Full. Transient and in-game only; never mutates the saved Settings selection, so Custom
     *  always reflects exactly what the user chose. Starts at Custom so a fresh boot shows their
     *  stats and the first press advances to Off, matching the old "first press hides". */
    enum class OsdMode { Full, Min, Custom, Off }
    val osdMode = mutableStateOf(OsdMode.Custom)
    private val osdCycle = listOf(OsdMode.Full, OsdMode.Min, OsdMode.Custom, OsdMode.Off)
    private const val OsdModeKey = "ui.osdMode"
    private var osdLoaded = false

    /** Read the stored mode. Nothing else does until a game starts, so a screen that shows
     *  [osdMode] outside a game calls this first. */
    fun ensureOsdLoaded() {
        if (osdLoaded) return
        osdLoaded = true
        val name = runCatching { MainActivityRuntime.prefs.getString(OsdModeKey, null) }.getOrNull()
        osdMode.value = OsdMode.entries.firstOrNull { it.name == name } ?: OsdMode.Custom
    }

    /** Set the OSD mode (from the in-game menu selector or the hotkey), apply it live, and
     *  persist it so it survives a relaunch — matching the old per-stat toggles' persistence. */
    fun setOsdMode(mode: OsdMode) {
        ensureOsdLoaded()
        applyOsdMode(mode)
        runCatching { MainActivityRuntime.prefs.edit().putString(OsdModeKey, mode.name).apply() }
    }

    /** Re-assert the stored OSD mode after a game's settings apply on boot, so a non-Custom
     *  choice (Full / Min / Off) isn't reset to the per-stat selection every launch. */
    fun applyStoredOsdMode() {
        ensureOsdLoaded()
        applyOsdMode(osdMode.value)
    }

    /**
     * Re-assert a non-Custom OSD mode after [com.armsx2.config.Settings.applyTo] has run.
     *
     * applyTo pushes the per-stat osdShow* flags unconditionally, and it runs on EVERY settings
     * change — so changing anything at all, brightness, a speedhack, a controller binding, would
     * silently replace an active Full / Minimal / Off mode with the Custom flag set. For most
     * users the Custom set is mostly off, so what that looks like is the OSD vanishing whenever
     * you touch settings.
     *
     * Custom needs nothing done: applyTo just wrote exactly what Custom means. Only the three
     * modes that OVERRIDE the per-stat flags have to be restored, which is what
     * [reapplyOsdMode] already does for the second-display case.
     */
    fun reassertOsdModeAfterSettingsApply() {
        ensureOsdLoaded()
        if (osdMode.value != OsdMode.Custom)
            runCatching { applyOsdMode(osdMode.value) }
    }

    /** Short label for [mode], shown by the hotkey toast and the menu selector. */
    fun osdModeLabel(mode: OsdMode): String = when (mode) {
        OsdMode.Full -> "Full"
        OsdMode.Min -> "Minimal"
        OsdMode.Custom -> "Custom"
        OsdMode.Off -> "Off"
    }

    /** Per-tab scroll offset (px) of the in-game pause menu, retained across menu open/close so
     *  reopening a tab — especially the long Fixes list — returns to where you were instead of
     *  snapping back to the top. Keyed by EmulationMenuTab.name to avoid coupling to that enum. */
    val menuTabScroll = HashMap<String, Int>()

    internal fun refreshFrameLimit() {
        val serial = MainActivityRuntime.currentGame.value?.settingsKey ?: currentSerial.value
        MainActivityRuntime.changeFrameLimit(ConfigStore.resolveForGame(serial).frameLimit.frameLimitEnable)
    }

    /** Saves a change made on a settings screen, to the settings that screen shows. */
    fun saveSettings(changed: Settings) =
        save(settingsScope.value, currentSerial.value, settingsState.value, changed)

    private fun save(scope: SettingsScope, serial: String?, previous: Settings, changed: Settings) {
        // Setting an auto-tuned value by hand in a game's settings turns auto-tune off for that game; global settings leave it alone.
        val updated = if (scope == SettingsScope.Game) AutoTuneStore.withAutoTuneOffForManualChange(previous, changed) else changed
        // `previous` matters: it's how ConfigStore tells a field the user just changed in
        // Game scope from one they never touched, so setting a per-game value that happens
        // to equal global still pins it instead of vanishing.
        if (!ConfigStore.save(scope, serial, updated, previous)) return
        // A settings screen can be showing other settings than the ones changed here.
        val shown = scope == settingsScope.value && serial == currentSerial.value
        if (shown) settingsState.value = updated

        if (MainActivityRuntime.nativeReady.value) {
            runCatching {
                if (MainActivityRuntime.eState.value != EmuState.STOPPED &&
                    previous.frameLimit.frameLimitEnable != updated.frameLimit.frameLimitEnable) {
                    refreshFrameLimit()
                }
                if (previous.output.upscaleFloat != updated.output.upscaleFloat &&
                    MainActivityRuntime.eState.value != EmuState.STOPPED
                ) {
                    NativeApp.renderUpscalemultiplier(updated.output.upscaleFloat.coerceIn(0.25f, 8.0f))
                    MainActivityRuntime.upscale.value = updated.output.upscaleFloat.coerceIn(0.25f, 8.0f)
                }
                if (MainActivityRuntime.eState.value != EmuState.STOPPED) {
                    if (!serial.isNullOrBlank()) {
                        // A global edit can make an old game key redundant. Regenerate and reload
                        // the sparse file in either scope, using stored choices, not display defaults.
                        val stored = ConfigStore.resolveForGame(serial)
                        val forGame = scope == SettingsScope.Game
                        val pacingOnly = forGame && updated.changesOnlyDynamicPacing(previous)
                        stored.applyToRunningGame(serial, pacingOnly, base = if (forGame) stored else updated)
                        if (pacingOnly) return@runCatching
                    } else {
                        updated.applyTo()
                    }
                }
                // ★ Re-assert the OSD MODE after the commit. The Minimal/Full/Off modes are a
                // LIVE-only flag apply (deliberately not persisted, so they don't overwrite the
                // user's per-stat selection) — but VMManager::ApplySettings re-derives all of
                // EmuConfig.GS from the layered config on every commit, which wiped that live
                // override. That is the reported "OSD still says Minimal but it's off after
                // changing upscale" (confirmed by bmdhacks). Re-pushing the current mode restores
                // exactly what the user had, without touching any saved setting.
                runCatching { reapplyOsdMode() }
            }
        }

        // ...and the same regeneration when there is NO VM. Without this, editing settings from the
        // library left a stale gamesettings/<serial>_<CRC>.ini in place, and because that file loads
        // into a HIGHER-priority layer than anything we write, every key it already contained
        // silently ignored the user forever. Confirmed the hard way: Local Link came up correctly on
        // a game with no INI and never initialised on one with an old [DEV9/Eth] block, across six
        // back-to-back boots. Only the category-Reset path rewrote the INI, which is why Reset was
        // the only thing that ever "worked". Uses the by-serial overload since there is no running
        // game to reach it through; a no-op when the game never wrote an INI.
        if (MainActivityRuntime.eState.value == EmuState.STOPPED) {
            runCatching {
                serial?.takeIf { it.isNotBlank() }?.let {
                    ConfigStore.resolveForGame(it).writeGameSettingsIni(ConfigStore.loadGlobal(), it)
                }
            }
        }

        // A save can change more than the edited field (database fixes turned off, hardware fixes set by hand,
        // a value put back at the database's own), so show what is stored rather than what was just edited.
        if (shown && scope == SettingsScope.Game && !serial.isNullOrBlank() &&
            com.armsx2.config.GameDbOverrides.entriesFor(serial).isNotEmpty()
        ) {
            settingsState.value = ConfigStore.resolveForDisplay(serial)
        }
    }

    /** Shows what is stored for [serial] (null: the global settings) again, if the screens show those settings. */
    internal fun showStored(serial: String?) {
        if (serial == currentSerial.value && scopeOf(serial) == settingsScope.value)
            settingsState.value = ConfigStore.resolveForDisplay(serial)
    }

    /** Puts a change made in the store itself into effect: on the screens that show [serial]'s settings (null: the
     *  global ones), in the game's file and in the core of a running game. [saveSettings] would not do, since it
     *  stores a value just given back to the global settings as the game's own again. */
    internal fun applyStored(serial: String?, pacingOnly: Boolean = false) {
        showStored(serial)
        val running = MainActivityRuntime.nativeReady.value && MainActivityRuntime.eState.value != EmuState.STOPPED
        val stored = ConfigStore.resolveForGame(serial)
        runCatching {
            when {
                serial != null && running && serial == runningGameKey() -> stored.applyToRunningGame(serial, pacingOnly)
                // Rewrites the game's file if it has one. Otherwise the next boot writes it.
                serial != null -> stored.writeGameSettingsIni(ConfigStore.loadGlobal(), serial)
                running -> {
                    // The running game's file holds what differs from the global settings, so it changes with them.
                    val game = runningGameKey()
                    if (game != null) ConfigStore.resolveForGame(game).applyToRunningGame(game, base = stored)
                    else stored.applyTo()
                }
            }
        }
    }

    /** The key the running game's settings are stored under, or null when only the global ones apply:
     *  with no game, and in the BIOS. */
    internal fun runningGameKey(): String? =
        MainActivityRuntime.currentGame.value?.settingsKey
            ?: runCatching { gameKey(NativeApp.getPauseGameSerial(), NativeApp.isArcadeSession()) }.getOrNull()

    /** The key of a game started without a library entry (Boot Disc), from [coreName], the core's name for
     *  what runs: "SLUS-21621 (A422BB13)", or a program's file name in place of the serial, which can have brackets of
     *  its own. A start from the library looks its settings up by what is before the CRC.
     *  A CRC of 0 is an [arcade] game's, or the BIOS's, whose serial is the date it was built. */
    internal fun gameKey(coreName: String, arcade: Boolean): String? =
        if (coreName.endsWith(" (00000000)") && !arcade) null
        else coreName.substringBeforeLast(" (").trim().takeIf(String::isNotBlank)

    private fun scopeOf(serial: String?) = if (serial == null) SettingsScope.Global else SettingsScope.Game

    /** The running game's settings, for what shows them outside a settings screen. [settingsState]
     *  holds them unless a settings screen has loaded others. */
    fun runningSettings(): Settings {
        val serial = runningGameKey()
        return if (serial == currentSerial.value) settingsState.value else ConfigStore.resolveForDisplay(serial)
    }

    /** Changes the running game's settings from outside a settings screen (a hotkey, the second screen).
     *  [change] gets them as they are stored: [settingsState] can hold the global settings or another
     *  game's, whichever a settings screen loaded last. */
    fun changeRunningGame(change: (Settings) -> Settings) {
        val serial = runningGameKey()
        val stored = ConfigStore.resolveForDisplay(serial)
        save(scopeOf(serial), serial, stored, change(stored))
    }

    /** What the resolution hotkeys step through: the choices below 1x of the resolution list, then 1x to 8x. */
    private val resolutionSteps = UPSCALE_OPTIONS.map { it.value }.filter { it < 1f } + (1..8).map(Int::toFloat)

    /** Steps the running game's resolution up or down, and returns the multiplier in force. Down ends at 1x, but for a
     *  game that is below it already. */
    fun stepResolution(dir: Int): Float {
        val current = MainActivityRuntime.upscale.value
        val next = when {
            dir > 0 -> resolutionSteps.firstOrNull { it > current }
            current == 1f -> null
            else -> resolutionSteps.lastOrNull { it < current }
        } ?: current
        // At an end of the scale there can be nothing to change, and a save makes the core load every setting.
        if (next != current || next != ConfigStore.resolveForGame(runningGameKey()).output.upscaleFloat) {
            // The save only sends the resolution when the stored one changes, and the core can run at another.
            // Sent first: the settings load after it turns the fixes for upscaling on above 1x and off at 1x.
            MainActivityRuntime.upscale.value = next
            runCatching { NativeApp.renderUpscalemultiplier(next) }
            changeRunningGame { it.copy(output = it.output.copy(upscaleFloat = next)) }
        }
        return next
    }

    /** Points the menu's settings at the game that runs: when it opens, and when Swap Disc's game
     *  starts, since the menu can still be up over it. */
    internal fun loadRunningGame() {
        val serial = runningGameKey()
        currentSerial.value = serial
        settingsScope.value = scopeOf(serial)
        settingsState.value = ConfigStore.resolveForDisplay(serial)
    }

    /** [loadRunningGame] when a game has started, or has just been identified. A menu or settings screen
     *  over it keeps the settings it edits: a restart leaves the screen it was asked for on up. */
    internal fun loadStartedGame() {
        if (!WindowImpl.overlayVisible.value && WindowImpl.inGameScreen.value == null) loadRunningGame()
    }

    fun open() {
        if (WindowImpl.overlayVisible.value) return
        loadRunningGame()
        hardcoreOn.value = runCatching { NativeApp.isHardcoreMode() }.getOrDefault(false)
        if (MainActivityRuntime.eState.value != EmuState.STOPPED) MainActivityRuntime.pauseForOverlay()
        com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.MENU_OPEN)
        WindowImpl.overlayVisible.value = true
    }

    fun toggle() {
        if (WindowImpl.overlayVisible.value) closeAndResume() else open()
    }

    /** Advance the OSD cycle one step, apply it live, and return a short label for the
     *  on-screen note. Applies live-only — the saved per-stat Settings are never mutated. */
    fun cycleOsd(): String {
        ensureOsdLoaded()
        val next = osdCycle[(osdCycle.indexOf(osdMode.value) + 1) % osdCycle.size]
        setOsdMode(next)
        return "OSD: " + osdModeLabel(next)
    }

    /** Re-push the CURRENT osd mode to native. Used when something suppressed the OSD live (the
     *  second-display panel routing it to the other screen) and needs to hand it back exactly as
     *  the user had it, without touching any saved setting. */
    fun reapplyOsdMode() = applyOsdMode(osdMode.value)

    private fun applyOsdMode(mode: OsdMode) {
        osdMode.value = mode
        // Every mode also drives the GPU pipeline-stats line (VSI/PSI) explicitly: it has its
        // own setter outside osdApplyFlags' 12 flags, so leaving it out is what let it survive
        // the old "off" toggle and stay on screen (Cotcho).
        when (mode) {
            OsdMode.Full -> {
                NativeApp.osdApplyFlags(true, true, true, true, true, true, true, true, true, true, true, true)
                NativeApp.osdShowGpuStats(true)
            }
            OsdMode.Min -> {
                // fps + the CPU line (EE/VU/GS breakdown) — the at-a-glance set Cotcho described.
                NativeApp.osdApplyFlags(true, false, false, true, false, false, false, false, false, false, false, false)
                NativeApp.osdShowGpuStats(false)
            }
            OsdMode.Custom -> applyOsdFlags(customOsd())
            OsdMode.Off -> {
                NativeApp.osdApplyFlags(false, false, false, false, false, false, false, false, false, false, false, false)
                NativeApp.osdShowGpuStats(false)
            }
        }
    }

    /** The settings whose per-stat selection the Custom mode shows: the running game's as stored.
     *  [settingsState] can hold another scope's (#385). */
    internal fun customOsd(): Settings = ConfigStore.resolveForGame(runningGameKey())

    /** Push a Settings object's saved per-stat OSD selection to native: the Custom mode. */
    private fun applyOsdFlags(s: com.armsx2.config.Settings) {
        NativeApp.osdApplyFlags(
            s.osd.osdShowFps, s.osd.osdShowVps, s.osd.osdShowSpeed, s.osd.osdShowCpu, s.osd.osdShowGpu,
            s.osd.osdShowResolution, s.osd.osdShowGsStats, s.osd.osdShowFrameTimes, s.osd.osdShowHardwareInfo,
            s.osd.osdShowVersion, s.osd.osdShowSettings, s.osd.osdShowInputs,
        )
        NativeApp.osdShowGpuStats(s.osd.osdShowGpuStats)
    }

    fun editTouchLayout() {
        com.armsx2.ui.touch.TouchControls.ensureLoaded()
        com.armsx2.ui.touch.TouchControls.editMode.value = true
        WindowImpl.overlayVisible.value = false
    }

    fun openSaveStatePicker() {
        // Freeze the game behind the (opaque) picker; dismiss resumes it. The
        // pause-menu path is already paused, so this only bites the on-screen
        // touch-button path that fires mid-game.
        if (MainActivityRuntime.eState.value != EmuState.STOPPED) MainActivityRuntime.pauseForOverlay()
        WindowImpl.openInGameScreen(InGameScreen.SaveState)
    }

    fun openLoadStatePicker() {
        if (MainActivityRuntime.eState.value != EmuState.STOPPED) MainActivityRuntime.pauseForOverlay()
        WindowImpl.openInGameScreen(InGameScreen.LoadState)
    }

    private fun closeAndResume() {
        WindowImpl.overlayVisible.value = false
        // Resume on PAUSED *or* RUNNING. Opening the menu queues the pause asynchronously —
        // eState only flips to PAUSED once Host::OnVMPaused fires on the CPU thread — so a quick
        // open→close can reach here with eState still RUNNING, and gating on == PAUSED skipped
        // the resume, leaving the game stuck paused once the queued pause landed. resume() is safe
        // in both cases: it's ordered after the pending pause (FIFO on the CPU thread), and it's a
        // no-op when the VM is genuinely still running.
        val st = MainActivityRuntime.eState.value
        if ((st == EmuState.PAUSED || st == EmuState.RUNNING) && !WindowImpl.showLibrary.value &&
            !com.armsx2.ui.touch.TouchControls.editMode.value
        ) {
            MainActivityRuntime.resume()
        }
    }
}
