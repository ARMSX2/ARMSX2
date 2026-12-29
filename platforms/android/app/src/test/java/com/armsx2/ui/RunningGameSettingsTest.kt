package com.armsx2.ui

import com.armsx2.EmuState
import com.armsx2.config.ConfigStore
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.runtime.MainActivityRuntime
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/**
 * Settings changed while a game runs from somewhere that is not a settings screen (the second
 * screen's Aspect tile). They are the running game's, whatever a settings screen loaded last, or
 * when none has been opened since the app started.
 */
class RunningGameSettingsTest {
    private val running = "SCUS-97472"
    private val other = "SCUS-97481"

    @Before
    fun aGameRunsAndNoMenuHasOpened() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        ConfigStore.loadGlobal() // The one-time changes to an older install's settings.
        ConfigStore.saveGlobal(Settings().withVolume(40).withFps(true))
        show(null, Settings())
        MainActivityRuntime.currentGame.value = gameWithSerial(running)
        MainActivityRuntime.eState.value = EmuState.RUNNING
    }

    @After
    fun stopped() {
        MainActivityRuntime.currentGame.value = null
        MainActivityRuntime.eState.value = EmuState.STOPPED
        show(null, Settings())
    }

    private fun Settings.withVolume(volume: Int) = copy(audio = audio.copy(audioVolume = volume))
    private fun Settings.withFps(on: Boolean) = copy(osd = osd.copy(osdShowFps = on))
    private fun Settings.withAspect(aspect: Int) = copy(output = output.copy(aspectRatio = aspect))

    /** What a settings screen for [serial] (null for the global one) leaves behind. */
    private fun show(serial: String?, settings: Settings = ConfigStore.resolveForDisplay(serial)) {
        InGameOverlay.currentSerial.value = serial
        InGameOverlay.settingsScope.value = if (serial == null) SettingsScope.Global else SettingsScope.Game
        InGameOverlay.settingsState.value = settings
    }

    private fun store(serial: String, change: (Settings) -> Settings) {
        val before = ConfigStore.resolveForGame(serial)
        ConfigStore.save(SettingsScope.Game, serial, change(before), previous = before)
    }

    private fun storedKeys(serial: String): Set<String> =
        ConfigStore.loadOverrides(serial)?.keys()?.asSequence()?.toSet().orEmpty()

    private fun changeAspect() = InGameOverlay.changeRunningGame { it.withAspect(it.output.aspectRatio + 1) }

    @Test
    fun aChangeBeforeAnyMenuOpenedLeavesTheGlobalSettingsAlone() {
        val global = ConfigStore.loadGlobal()

        changeAspect()

        assertEquals(global, ConfigStore.loadGlobal())
        assertEquals(setOf("aspectRatio"), storedKeys(running))
        assertEquals(global.output.aspectRatio + 1, ConfigStore.resolveForGame(running).output.aspectRatio)
    }

    @Test
    fun eachChangeStartsFromTheOneBefore() {
        store(running) { it.withAspect(3) }

        changeAspect()
        changeAspect()

        assertEquals(5, ConfigStore.resolveForGame(running).output.aspectRatio)
        assertEquals(5, InGameOverlay.runningSettings().output.aspectRatio)
    }

    @Test
    fun aChangeAfterAnotherGamesSettingsWereOpenGoesToTheRunningGame() {
        store(other) { it.withAspect(6) }
        show(other)

        changeAspect()

        assertEquals(6, ConfigStore.resolveForGame(other).output.aspectRatio)
        assertEquals(ConfigStore.loadGlobal().output.aspectRatio + 1, ConfigStore.resolveForGame(running).output.aspectRatio)
    }

    @Test
    fun aSettingsScreenThatIsUpKeepsWhatItEdits() {
        show(null)

        changeAspect()

        assertEquals(SettingsScope.Global, InGameOverlay.settingsScope.value)
        assertEquals(null, InGameOverlay.currentSerial.value)
        assertEquals(ConfigStore.loadGlobal(), InGameOverlay.settingsState.value)
        assertEquals(setOf("aspectRatio"), storedKeys(running))
    }

    @Test
    fun aMenuShowingTheRunningGameShowsTheChange() {
        show(running)

        changeAspect()

        assertEquals(ConfigStore.resolveForGame(running), InGameOverlay.settingsState.value)
        assertEquals(setOf("aspectRatio"), storedKeys(running))
    }

    @Test
    fun theTileShowsTheRunningGamesSettingWhateverAScreenLoaded() {
        store(running) { it.withAspect(3) }
        store(other) { it.withAspect(6) }

        assertEquals(3, InGameOverlay.runningSettings().output.aspectRatio)
        show(other)
        assertEquals(3, InGameOverlay.runningSettings().output.aspectRatio)
        show(null)
        assertEquals(3, InGameOverlay.runningSettings().output.aspectRatio)
    }

    @Test
    fun theCustomDisplayIsTheOneThePlayerChose() {
        assertTrue(InGameOverlay.customOsd().osd.osdShowFps)

        store(running) { it.copy(osd = it.osd.copy(osdShowFps = false, osdShowCpu = true)) }
        show(null)
        assertEquals(false, InGameOverlay.customOsd().osd.osdShowFps)
        assertEquals(true, InGameOverlay.customOsd().osd.osdShowCpu)
    }

    @Test
    fun withNoGameOfItsOwnAChangeIsTheGlobalOne() {
        // The BIOS.
        MainActivityRuntime.currentGame.value = null

        changeAspect()

        val global = ConfigStore.loadGlobal()
        assertEquals(Settings().output.aspectRatio + 1, global.output.aspectRatio)
        assertEquals(40, global.audio.audioVolume)
    }
}
