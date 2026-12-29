package com.armsx2.ui

import com.armsx2.config.ConfigStore
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.runtime.MainActivityRuntime
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Before
import org.junit.Test

/** The settings the menus hold once a game has started, before any of them has opened. */
class StartedGameSettingsTest {
    private val running = "SCUS-97472"
    private val before = "SCUS-97481"

    @Before
    fun freshStore() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        val global = ConfigStore.loadGlobal()
        ConfigStore.save(SettingsScope.Game, running, global.copy(output = global.output.copy(aspectRatio = 3)), previous = global)
        hold(before)
        MainActivityRuntime.currentGame.value = gameWithSerial(running)
    }

    @After
    fun stopped() {
        MainActivityRuntime.currentGame.value = null
        WindowImpl.inGameScreen.value = null
        WindowImpl.overlayVisible.value = false
        hold(null)
    }

    private fun hold(serial: String?) {
        InGameOverlay.currentSerial.value = serial
        InGameOverlay.settingsScope.value = if (serial == null) SettingsScope.Global else SettingsScope.Game
        InGameOverlay.settingsState.value = Settings()
    }

    @Test
    fun theyAreTheGamesThatStarted() {
        InGameOverlay.loadStartedGame()

        assertEquals(running, InGameOverlay.currentSerial.value)
        assertEquals(SettingsScope.Game, InGameOverlay.settingsScope.value)
        assertEquals(ConfigStore.resolveForGame(running), InGameOverlay.settingsState.value)
    }

    @Test
    fun theBiosHasTheGlobalOnes() {
        MainActivityRuntime.currentGame.value = null

        InGameOverlay.loadStartedGame()

        assertNull(InGameOverlay.currentSerial.value)
        assertEquals(SettingsScope.Global, InGameOverlay.settingsScope.value)
        assertEquals(ConfigStore.loadGlobal(), InGameOverlay.settingsState.value)
    }

    @Test
    fun aSettingsScreenOverARestartedGameKeepsWhatItEdits() {
        hold(null)
        WindowImpl.inGameScreen.value = InGameScreen.Settings

        InGameOverlay.loadStartedGame()

        assertNull(InGameOverlay.currentSerial.value)
        assertEquals(SettingsScope.Global, InGameOverlay.settingsScope.value)
    }

    @Test
    fun aMenuOverTheGameKeepsWhatItEdits() {
        hold(null)
        WindowImpl.overlayVisible.value = true

        InGameOverlay.loadStartedGame()

        assertNull(InGameOverlay.currentSerial.value)
    }
}
