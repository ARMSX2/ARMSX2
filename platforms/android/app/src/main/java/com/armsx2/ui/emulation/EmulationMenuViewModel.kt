package com.armsx2.ui.emulation

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import com.armsx2.config.Settings
import com.armsx2.i18n.I18n
import com.armsx2.input.ControllerMappings
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.achievements.AchievementItem
import com.armsx2.ui.achievements.baseSet
import com.armsx2.ui.achievements.parseAchievementItems
import kr.co.iefriends.pcsx2.NativeApp

enum class EmulationMenuTab(val titleKey: String) {
    Session("pause.game"),
    Graphics("pause.display"),
    Fixes("pause.fixes"),
    Performance("pause.speed"),
    Controls("tab.controls"),
    Features("pause.features"),
}

enum class PauseFeature(val titleKey: String, val glyph: String) {
    Textures("pause.packs", "▣"),
    Achievements("ra.title", "★"),
    Discord("about.discord", "💬"),
    RemotePlay("pause.remote", "▶"),
    Network("pause.network", "↔"),
    SecondScreen("pause.second", "▤"),
    Tv("pause.tv", "▭"),
    Cardboard("pause.vr", "◉"),
}

data class EmulationMenuUiState(
    val tab: EmulationMenuTab = EmulationMenuTab.Session,
    val feature: PauseFeature? = null,
    val saveSlot: Int = 0,
    val settings: Settings = Settings(),
    val rumbleEnabled: Boolean = true,
    val multitapEnabled: Boolean = false,
    val hardcore: Boolean = false,
    // Non-null while the hardcore confirm dialog is up; holds the target state.
    val pendingHardcore: Boolean? = null,
    val achievementSummary: String = I18n.get("ra.status.noAchievements.title"),
    // RA account line for the pause-menu panel (empty / 0 when not logged in).
    val raLoggedIn: Boolean = false,
    val raUserName: String = "",
    val raScore: Long = 0,
    val raSoftcoreScore: Long = 0,
    val raAvatarUrl: String = "",
    val achievements: List<AchievementItem> = emptyList(),
    // The game's set and any bonus sets loaded beside it (RetroAchievements' subsets), the game's
    // own first: more than one, and the list shows one set at a time under its own tab.
    val achievementSubsets: List<com.armsx2.ui.achievements.Subset> = emptyList(),
    // RetroAchievements rich-presence line ("what you're doing right now"); shown in the
    // pause-menu header when a set is loaded. Empty when RA is off / no set.
    val richPresence: String = "",
    // Current boot ELF CRC — the value that goes in a <SERIAL>_<CRC>.pnach filename.
    val gameCRC: String = "",
)

class EmulationMenuViewModel(application: Application) : AndroidViewModel(application) {
    var state = androidx.compose.runtime.mutableStateOf(EmulationMenuUiState())
        private set

    var dismissHandler: (() -> Unit)? = null

    fun load(initialTab: EmulationMenuTab?, feature: PauseFeature? = null) {
        val settings = InGameOverlay.settingsState.value
        // The native JSON emits the unlock list under "items"; count from that rather
        // than the non-existent "unlocked"/"total" keys the old code read (which always
        // fell through to rich presence). Fall back to rich presence when no set loaded.
        val raJson = runCatching { NativeApp.getAchievementsJSON().orEmpty() }.getOrDefault("")
        val items = runCatching { parseAchievementItems(raJson) }.getOrDefault(emptyList())
        val raRoot = runCatching { org.json.JSONObject(raJson) }.getOrNull()
        val richPresence = runCatching { NativeApp.getRichPresence().orEmpty() }.getOrDefault("")
        // Cheap: getGameCRC is a plain read of VMManager::GetCurrentCRC(), and with no VM it
        // reports 00000000 — which the filter below drops rather than showing as a real CRC.
        val gameCRC = runCatching { NativeApp.getGameCRC().orEmpty().trim().uppercase() }
            .getOrDefault("")
            .takeIf { it.matches(com.armsx2.DiscIdentity.CRC_PATTERN) && it != "00000000" }
            .orEmpty()
        val subsets = runCatching { com.armsx2.ui.achievements.parseSubsets(raJson) }.getOrDefault(emptyList())
        // The game's own set, as RetroAchievements counts it: bonus sets loaded beside it stay out.
        val base = items.baseSet(subsets)
        val summary = if (base.isNotEmpty()) {
            "${base.count { it.unlocked }} / ${base.size}"
        } else {
            richPresence.ifBlank { I18n.get("ra.status.noAchievements.title") }
        }
        state.value = state.value.copy(
            tab = initialTab ?: state.value.tab,
            feature = feature,
            saveSlot = MainActivityRuntime.currentSaveSlot.value,
            settings = settings,
            rumbleEnabled = ControllerMappings.rumbleEnabled(),
            multitapEnabled = ControllerMappings.multitapEnabled(),
            hardcore = runCatching { NativeApp.isHardcoreMode() }.getOrDefault(false),
            achievementSummary = summary,
            raLoggedIn = raRoot?.optBoolean("loggedIn") == true,
            raUserName = raRoot?.optString("userName").orEmpty(),
            raScore = (raRoot?.optLong("score") ?: 0L).coerceAtLeast(0),
            raSoftcoreScore = (raRoot?.optLong("softcoreScore") ?: 0L).coerceAtLeast(0),
            raAvatarUrl = raRoot?.optString("avatarUrl").orEmpty(),
            achievements = items,
            achievementSubsets = subsets,
            richPresence = richPresence,
            gameCRC = gameCRC,
        )
    }

    fun selectTab(tab: EmulationMenuTab) {
        // Nav tick when flipping to a different in-game menu tab (bumpers via cycleTab, or a tap).
        if (tab != state.value.tab) com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.NAV)
        state.value = state.value.copy(tab = tab, feature = null)
        com.armsx2.ui.MenuPlace.note(tab, inContent = false, controlId = null)
    }

    fun showFeature(feature: PauseFeature?) {
        state.value = state.value.copy(tab = EmulationMenuTab.Features, feature = feature)
        com.armsx2.ui.MenuPlace.note(EmulationMenuTab.Features, inContent = true, controlId = null)
    }

    fun cycleTab(delta: Int) {
        val tabs = EmulationMenuTab.entries
        val current = tabs.indexOf(state.value.tab)
        selectTab(tabs[(current + delta).floorMod(tabs.size)])
    }

    fun resume() {
        dismissHandler?.invoke() ?: resumeImmediately()
    }

    fun resumeImmediately() {
        InGameOverlay.toggle()
    }

    /**
     * Item 3: the in-game compact menu only exposes a reduced set of settings. This opens the
     * FULL per-game settings (every category — OSD, Skins, Audio, Hotkeys, Network, Recompiler,
     * ...) over the running game via the app-nav's showLibrary layer, scoped to the current game.
     * Changes live-apply through the settings system while the VM is running.
     */
    fun openFullSettings() = com.armsx2.ui.WindowImpl.openInGameScreen(com.armsx2.ui.InGameScreen.Settings)

    /** In-game access to the manager screens the library drawer exposes. */
    fun openMemcard() = com.armsx2.ui.WindowImpl.openInGameScreen(com.armsx2.ui.InGameScreen.Memcard)

    fun openPatches() = com.armsx2.ui.WindowImpl.openInGameScreen(com.armsx2.ui.InGameScreen.Patches)

    fun openControlsManager() = com.armsx2.ui.WindowImpl.openInGameScreen(com.armsx2.ui.InGameScreen.Controls)

    fun openControllerPreview() = com.armsx2.ui.WindowImpl.openInGameScreen(com.armsx2.ui.InGameScreen.ControllerPreview)

    fun openTextures() = com.armsx2.ui.WindowImpl.openInGameScreen(com.armsx2.ui.InGameScreen.Textures)

    fun openSkins() = com.armsx2.ui.WindowImpl.openInGameScreen(com.armsx2.ui.InGameScreen.Skins)

    fun openHotkeys() = com.armsx2.ui.WindowImpl.openInGameScreen(com.armsx2.ui.InGameScreen.Hotkeys)

    fun saveState() {
        MainActivityRuntime.instance?.saveState()
    }

    fun loadState() {
        // Resume/dismiss only after the state has actually loaded (avoids the race
        // where the menu resumed the VM before the load landed).
        MainActivityRuntime.instance?.loadState { resume() }
    }

    fun previousSlot() = setSaveSlot((state.value.saveSlot - 1).floorMod(10))

    fun nextSlot() = setSaveSlot((state.value.saveSlot + 1) % 10)

    fun setSaveSlot(slot: Int) {
        val normalized = slot.coerceIn(0, 9)
        MainActivityRuntime.currentSaveSlot.value = normalized
        state.value = state.value.copy(saveSlot = normalized)
    }

    fun setRenderer(renderer: String) {
        updateSettings { it.copy(output = it.output.copy(renderer = renderer)) }
        MainActivityRuntime.renderer.value = renderer
        when (renderer) {
            "vulkan" -> MainActivityRuntime.renderVulkan()
            "opengl" -> MainActivityRuntime.renderOpenGL()
            "software" -> MainActivityRuntime.renderSoftware()
            else -> NativeApp.renderAuto()
        }
    }

    fun setUpscale(value: Float) {
        // Allow sub-native (0.25x–0.75x, issue #207) — the in-game menu offers them via
        // UPSCALE_OPTIONS, so don't clamp them up to Native like the old 1f floor did (that
        // made every below-Native pick silently apply as Native). Matches the settings tab.
        val normalized = value.coerceIn(0.25f, 8f)
        updateSettings { it.copy(output = it.output.copy(upscaleFloat = normalized)) }
        MainActivityRuntime.upscale.value = normalized
        NativeApp.renderUpscalemultiplier(normalized)
    }

    fun setAspectRatio(value: Int) = updateSettings { it.copy(output = it.output.copy(aspectRatio = value.coerceIn(0, 8))) }

    fun setTextureFiltering(value: Int) = updateSettings { it.copy(graphics = it.graphics.copy(textureFiltering = value.coerceIn(0, 3))) }

    fun setBlending(value: Int) = updateSettings { it.copy(graphics = it.graphics.copy(accurateBlendingUnit = value.coerceIn(0, 5))) }

    fun setTexturePreloading(value: Int) = updateSettings { it.copy(graphics = it.graphics.copy(texturePreloading = value.coerceIn(0, 2))) }

    // Upper bound MUST track the highest GSHardwareDownloadMode (5 = Asynchronous). At 4 this
    // silently clamped a tap on "Async" down to Disabled, so the option could never be selected
    // and quietly picked a different mode instead.
    fun setHardwareDownloadMode(value: Int) = updateSettings { it.copy(graphics = it.graphics.copy(hardwareDownloadMode = value.coerceIn(0, 5))) }

    fun setEeCycleRate(value: Int) = updateSettings { it.copy(cpu = it.cpu.copy(eeCycleRate = value.coerceIn(-3, 3))) }

    fun setEeCycleSkip(value: Int) = updateSettings { it.copy(cpu = it.cpu.copy(eeCycleSkip = value.coerceIn(0, 3))) }

    fun setSpeed(it: Int) = updateSettings { settings -> settings.copy(frameLimit = settings.frameLimit.copy(nominalSpeedPercent = it.coerceIn(50, 200))) }

    fun setFpsLimit(value: Int) = updateSettings { it.copy(frameLimit = it.frameLimit.copy(fpsLimit = value.coerceIn(0, 240))) }

    fun setFrameSkip(value: Int) = updateSettings { it.copy(frameLimit = it.frameLimit.copy(frameSkip = value.coerceIn(0, 5))) }

    fun setVolume(value: Int) = updateSettings { it.copy(audio = it.audio.copy(audioVolume = value.coerceIn(0, 200))) }

    fun setAudioBuffer(value: Int) = updateSettings { it.copy(audio = it.audio.copy(audioBufferMs = value.coerceIn(10, 200))) }

    /** Universal on-screen-display toggle (old-UI style): flips the perf stats as a
     *  group; the granular per-stat toggles stay in All Settings. Notifications are
     *  left alone so achievement/message popups aren't affected. */
    // The one-tap OSD master mirrors what refresh showed by default: FPS/VPS, speed,
    // the EE/GS/VU/GPU perf lines, resolution, GS + GPU pipeline stats, frame times,
    // the hardware-info line, and the "ARMSX2 <version>" banner. Granular control of
    // each stays in All Settings; the bottom Settings-summary / Inputs overlays are
    // left out so this can't force those debug strips on.
    fun setOsdMaster(enabled: Boolean) = updateSettings {
        it.copy(
            osd = it.osd.copy(
                osdShowFps = enabled,
                osdShowVps = enabled,
                osdShowSpeed = enabled,
                osdShowCpu = enabled,
                osdShowGpu = enabled,
                osdShowResolution = enabled,
                osdShowGsStats = enabled,
                osdShowFrameTimes = enabled,
                osdShowHardwareInfo = enabled,
                osdShowGpuStats = enabled,
                osdShowVersion = enabled,
            ),
        )
    }

    /** Simple OSD: just the FPS/VPS counter, none of the verbose CPU/GPU/GS/frame-time/
     *  hardware lines. Mutually exclusive with the full OSD through the shared osdShow*
     *  fields — the menu reads "FPS on + everything-else off" as the simple state. */
    fun setOsdSimple(enabled: Boolean) = updateSettings {
        it.copy(
            osd = it.osd.copy(
                osdShowFps = enabled,
                osdShowVps = false,
                osdShowSpeed = false,
                osdShowCpu = false,
                osdShowGpu = false,
                osdShowResolution = false,
                osdShowGsStats = false,
                osdShowFrameTimes = false,
                osdShowHardwareInfo = false,
                osdShowGpuStats = false,
                osdShowVersion = false,
            ),
        )
    }

    fun setRumble(enabled: Boolean) {
        ControllerMappings.setRumbleEnabled(enabled)
        NativeApp.sRumbleEnabled = enabled
        state.value = state.value.copy(rumbleEnabled = enabled)
    }

    fun setMultitap(enabled: Boolean) {
        ControllerMappings.setMultitapEnabledForRunningGame(enabled)
        state.value = state.value.copy(multitapEnabled = enabled)
    }

    fun editTouchControls() {
        dismissHandler = null
        InGameOverlay.editTouchLayout()
    }

    // Hardcore toggle is confirmed (both directions): enabling restarts the game and
    // disables save states/cheats; disabling drops to casual so unlocks stop counting.
    fun requestToggleHardcore() {
        state.value = state.value.copy(pendingHardcore = !state.value.hardcore)
    }

    fun confirmToggleHardcore() {
        val target = state.value.pendingHardcore ?: return
        // A standard setting, saved in this menu's scope -- this game, with one running -- like
        // every other RetroAchievements option (Settings.achievements.hardcore).
        updateSettings { it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(hardcore = target))) }
        state.value = state.value.copy(hardcore = target, pendingHardcore = null)
        // Enabling hardcore only takes hold on a system reset, and the VM is paused
        // behind this menu — so the native "will be enabled on system reset" toast
        // just sits there. Reboot now so "Enable & restart" actually restarts.
        // (Disabling stays live — casual mode applies immediately.)
        if (target) MainActivityRuntime.restart()
    }

    fun cancelToggleHardcore() {
        state.value = state.value.copy(pendingHardcore = null)
    }

    /** Open the full RetroAchievements screen (list + options) over the paused game. */
    fun openAchievements() = com.armsx2.ui.WindowImpl.openInGameScreen(com.armsx2.ui.InGameScreen.Achievements)

    fun updateSettings(transform: (Settings) -> Settings) {
        // ★ Transform the LIVE shared settings, not this screen's snapshot. state.value.settings is
        // only refreshed in load(), so every write here shipped the whole Settings object as it
        // looked when the menu opened — silently reverting anything changed elsewhere since. That
        // is the long-standing whole-object clobber, and it is why the FPS cap read back as 0
        // moments after being set: a later save from a stale snapshot re-pushed the old value.
        val updated = transform(InGameOverlay.settingsState.value)
        InGameOverlay.saveSettings(updated)
        // Not `updated`: for a game with database entries the save shows what is stored now.
        state.value = state.value.copy(settings = InGameOverlay.settingsState.value)
    }

    private fun Int.floorMod(modulus: Int): Int = ((this % modulus) + modulus) % modulus
}

object EmulationMenuInputController {
    private var owner: EmulationMenuViewModel? = null
    private var pendingFeature: PauseFeature? = null
    private var pendingTab: EmulationMenuTab? = null

    // Two-zone nav. `inContent` = false means the D-pad walks the TAB STRIP, where moving
    // switches the shown pane outright; stepping off it towards the content enters the
    // CONTENT pane, in which every control is a SettingsControllerNav registry item and the
    // router drives it (move, adjust, A confirm). B — or stepping back off the near edge —
    // returns to the strip.
    //
    // WHICH WAY each of those is depends on the layout, so it is [tabsHorizontal] that says,
    // never a constant here.
    val inContent = androidx.compose.runtime.mutableStateOf(false)

    /**
     * True when the tab strip runs left-to-right above the content (the compact layout, which
     * is every handheld), false when it is the vertical rail to the RIGHT of it.
     *
     * Set by the screen from the same `compact` it lays itself out with, because a hardcoded
     * axis is precisely the bug this replaces: the strip moved from a left-hand column to a
     * top row and a right-hand rail, and the D-pad kept walking the column that no longer
     * existed — Up/Down cycling tabs laid out horizontally, and Right stepping "into" content
     * that was below or to the left.
     */
    val tabsHorizontal = androidx.compose.runtime.mutableStateOf(true)
    private val nav get() = com.armsx2.ui.settings.SettingsControllerNav

    // Set by a modal panel drawn OVER the menu (e.g. a Remote Play request) for as long as it is open; the lambda
    // closes it.
    //
    // Without this the pad kept driving the menu underneath: move() falls through to the tab
    // column whenever inContent is false, so the D-pad walked tabs behind the panel and the
    // panel's own buttons — which are in the same registry — could never be reached. The overlay
    // is on top visually, so it has to be on top for input too.
    var overlayDismiss: (() -> Unit)? = null

    fun bind(viewModel: EmulationMenuViewModel) {
        owner = viewModel
        // Where the menu was left (MenuPlace), unless it was opened for a tab.
        val place = com.armsx2.ui.MenuPlace.takeIf { pendingTab == null }
        viewModel.load(pendingTab ?: place?.tab, pendingFeature)
        pendingFeature = null
        pendingTab = null
        inContent.value = false
        // Left by the pad inside a pane: back in it, on the control it had. The pane composes a frame after
        // this, so the control is picked as it registers (unless the pad has moved by then).
        val id = place?.controlId
        // Only while the pad is in use: after a touch the tab reopens at its own scroll, and selecting
        // the control would scroll the page back to it.
        if (place != null && place.inContent && id != null && place.tab == viewModel.state.value.tab &&
            com.armsx2.ui.common.PadInput.active.value
        ) {
            inContent.value = true
            nav.clearSelection()
            if (!nav.selectById(id)) nav.focusWhenRegistered(null, id)
        }
    }

    fun unbind(viewModel: EmulationMenuViewModel) {
        if (owner === viewModel) owner = null
    }

    /** Opens the menu on [tab]; with none (the pad's menu button), where it was left (MenuPlace). An open menu
     *  just switches to [tab]. */
    fun open(tab: EmulationMenuTab? = null) {
        val bound = owner
        // A bound menu takes the tab now; kept for bind() it would be applied again on the next opening.
        if (bound != null) tab?.let { bound.selectTab(it) } else pendingTab = tab
        if (!com.armsx2.ui.WindowImpl.overlayVisible.value) InGameOverlay.open()
        inContent.value = false
    }

    fun openAchievements() {
        if (owner == null) pendingFeature = PauseFeature.Achievements
        open(EmulationMenuTab.Features)
        owner?.showFeature(PauseFeature.Achievements)
    }

    fun openSettings() {
        if (overlayDismiss == null && !SessionOrder.arranging) owner?.openFullSettings()
    }

    private fun enterContent() {
        inContent.value = true
        nav.clearSelection()
        // The first control already in view, so the pane stays where it was left (and where it
        // reopens): its first row would scroll it back to the top.
        val view = SessionOrder.viewport
        if (view != null) nav.selectFirstVisibleInLayer(view.top, view.bottom, sfx = true) else nav.selectFirstInLayer(sfx = true)
        notePlace()
    }

    private fun exitContent() {
        inContent.value = false
        nav.clearSelection()
        notePlace()
    }

    /** The pad's place in the menu, for MenuPlace: its tab, and in the pane the control it has. */
    private fun notePlace() {
        val viewModel = owner ?: return
        if (overlayDismiss != null) return
        com.armsx2.ui.MenuPlace.note(viewModel.state.value.tab, inContent.value, nav.currentSelectedId())
    }

    fun move(dx: Int, dy: Int): Boolean {
        // A row picked up in the first tab's arrange view: up and down carry it.
        if (overlayDismiss == null && SessionOrder.lifted != null) {
            if (dy != 0) SessionOrder.step(if (dy < 0) -1 else 1)
            return true
        }
        // A panel is over the menu: everything is registry nav, there is no tab column to walk.
        if (overlayDismiss != null) {
            when {
                dy != 0 -> nav.moveSpatial(0, dy)
                dx != 0 -> if (!nav.adjust(dx)) nav.moveSpatial(dx, 0)
            }
            return true
        }
        val viewModel = owner ?: return false
        val horizontal = tabsHorizontal.value
        if (!inContent.value) {
            // Walk the strip along its OWN axis, and step into the content in the direction the
            // content actually lies: below a top row, left of a right-hand rail.
            when {
                horizontal && dx < 0 -> viewModel.cycleTab(-1)
                horizontal && dx > 0 -> viewModel.cycleTab(1)
                horizontal && dy > 0 -> enterContent()
                !horizontal && dy < 0 -> viewModel.cycleTab(-1)
                !horizontal && dy > 0 -> viewModel.cycleTab(1)
                !horizontal && dx < 0 -> enterContent()
            }
            return true
        }
        // Content pane: registry-driven. Leaving it is always "step off the edge nearest the
        // strip", so which axis carries the exit is the mirror of the one that walks the strip
        // — and the other axis is free to adjust values, as it is everywhere else.
        if (horizontal) {
            when {
                dy < 0 -> if (!nav.moveSpatial(0, -1)) exitContent()
                dy > 0 -> nav.moveSpatial(0, 1)
                dx != 0 -> if (!nav.adjust(dx)) nav.moveSpatial(dx, 0)
            }
        } else {
            when {
                dy != 0 -> nav.moveSpatial(0, dy)
                dx > 0 -> if (!nav.adjust(1) && !nav.moveSpatial(1, 0)) exitContent()
                dx < 0 -> if (!nav.adjust(-1)) nav.moveSpatial(-1, 0)
            }
        }
        notePlace()
        return true
    }

    /** L1 / R1 always cycle tabs, snapping back to the tab column. */
    fun tab(delta: Int): Boolean {
        // Swallowed while a panel is up: the tabs are behind it, and silently switching the pane
        // you cannot see is worse than doing nothing.
        if (overlayDismiss != null) return true
        val viewModel = owner ?: return false
        SessionOrder.finishArranging()
        if (inContent.value) exitContent()
        viewModel.cycleTab(delta)
        return true
    }

    fun confirm(): Boolean {
        if (overlayDismiss != null) { nav.confirm(); return true }
        owner ?: return false
        if (!inContent.value) { enterContent(); return true }
        nav.confirm()
        notePlace()
        return true
    }

    fun back(): Boolean {
        // Back closes the panel, not the menu behind it.
        overlayDismiss?.let { dismiss -> dismiss(); return true }
        // In the arrange view, B puts a picked-up row back, and otherwise leaves the view.
        if (SessionOrder.arranging) {
            if (SessionOrder.lifted != null) SessionOrder.putBack() else SessionOrder.finishArranging()
            return true
        }
        if (owner?.state?.value?.feature != null) {
            owner?.showFeature(null)
            return true
        }
        if (inContent.value) { exitContent(); return true }
        owner?.resume() ?: return false
        return true
    }
}
