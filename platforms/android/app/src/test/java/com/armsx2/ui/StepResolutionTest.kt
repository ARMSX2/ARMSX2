package com.armsx2.ui

import android.content.SharedPreferences
import com.armsx2.EmuState
import com.armsx2.config.ConfigStore
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.runtime.MainActivityRuntime
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/** The resolution hotkeys: what they store is what a change in the quick menu stores. */
class StepResolutionTest {
    private val running = "SCUS-97472"

    @Before
    fun aGameRuns() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        ConfigStore.saveGlobal(ConfigStore.loadGlobal().withResolution(2f))
        MainActivityRuntime.currentGame.value = gameWithSerial(running)
        MainActivityRuntime.eState.value = EmuState.RUNNING
        MainActivityRuntime.upscale.value = 2f
        InGameOverlay.currentSerial.value = running
        InGameOverlay.settingsScope.value = SettingsScope.Game
        InGameOverlay.settingsState.value = ConfigStore.resolveForDisplay(running)
    }

    @After
    fun stopped() {
        MainActivityRuntime.currentGame.value = null
        MainActivityRuntime.eState.value = EmuState.STOPPED
        MainActivityRuntime.upscale.value = 1f
        InGameOverlay.currentSerial.value = null
        InGameOverlay.settingsScope.value = SettingsScope.Global
        InGameOverlay.settingsState.value = Settings()
    }

    private fun Settings.withResolution(scale: Float) = copy(output = output.copy(upscaleFloat = scale))
    private fun Settings.withAutoTune(on: Boolean) = copy(emuCore = emuCore.copy(autoTune = on))

    private fun store(change: (Settings) -> Settings) {
        val before = ConfigStore.resolveForGame(running)
        ConfigStore.save(SettingsScope.Game, running, change(before), previous = before)
    }

    private fun stored() = ConfigStore.resolveForGame(running)

    @Test
    fun aStepIsStoredForTheRunningGameAlone() {
        assertEquals(3f, InGameOverlay.stepResolution(1), 0f)

        assertEquals(3f, stored().output.upscaleFloat, 0f)
        assertEquals(3f, MainActivityRuntime.upscale.value, 0f)
        assertEquals(2f, ConfigStore.loadGlobal().output.upscaleFloat, 0f)
        assertEquals(setOf("upscaleFloat"), ConfigStore.loadOverrides(running)!!.keys().asSequence().toSet())
    }

    @Test
    fun aStepTurnsAutoTuneOffForTheGameAsAChangeInTheMenuDoes() {
        ConfigStore.saveGlobal(ConfigStore.loadGlobal().withAutoTune(true))

        InGameOverlay.stepResolution(1)

        assertFalse(stored().emuCore.autoTune)
        assertTrue(ConfigStore.loadGlobal().emuCore.autoTune)
    }

    @Test
    fun theMenuShowsTheResolutionTheHotkeySet() {
        InGameOverlay.stepResolution(1)

        assertEquals(3f, InGameOverlay.settingsState.value.output.upscaleFloat, 0f)
    }

    @Test
    fun aStepStartsFromWhatAutoTuneLastSet() {
        // Auto-tune writes the store and the live value, not what the menu holds.
        store { it.withAutoTune(true).withResolution(1f) }
        MainActivityRuntime.upscale.value = 1f

        assertEquals(2f, InGameOverlay.stepResolution(1), 0f)

        assertEquals(2f, stored().output.upscaleFloat, 0f)
        assertFalse(stored().emuCore.autoTune)
    }

    @Test
    fun theStepsEndAtOneAndEightAndStoreThat() {
        MainActivityRuntime.upscale.value = 8f
        assertEquals(8f, InGameOverlay.stepResolution(1), 0f)
        assertEquals(8f, stored().output.upscaleFloat, 0f)
        MainActivityRuntime.upscale.value = 1f
        assertEquals(1f, InGameOverlay.stepResolution(-1), 0f)
        assertEquals(1f, stored().output.upscaleFloat, 0f)
    }

    @Test
    fun belowNativeAStepGoesToTheNextChoiceOfTheList() {
        for ((from, down, up) in listOf(
            Triple(0.75f, 0.5f, 1f), Triple(0.5f, 0.25f, 0.75f), Triple(0.6f, 0.5f, 0.75f), Triple(0.25f, 0.25f, 0.5f),
        )) {
            for ((dir, to) in listOf(-1 to down, 1 to up)) {
                MainActivityRuntime.upscale.value = from
                assertEquals(to, InGameOverlay.stepResolution(dir), 0f)
                assertEquals(to, MainActivityRuntime.upscale.value, 0f)
                assertEquals(to, stored().output.upscaleFloat, 0f)
            }
        }
    }

    @Test
    fun betweenTwoWholeMultiplesAStepGoesToTheNearerOneThatWay() {
        for ((from, down, up) in listOf(Triple(2.5f, 2f, 3f), Triple(1.5f, 1f, 2f))) {
            MainActivityRuntime.upscale.value = from
            assertEquals(down, InGameOverlay.stepResolution(-1), 0f)
            MainActivityRuntime.upscale.value = from
            assertEquals(up, InGameOverlay.stepResolution(1), 0f)
        }
    }

    @Test
    fun atAnEndOfTheScaleThatIsStoredNothingIsSaved() {
        for ((end, dir) in listOf(8f to 1, 1f to -1)) {
            store { it.withResolution(end) }
            MainActivityRuntime.upscale.value = end
            val real = MainActivityRuntime.prefs
            var saves = 0
            MainActivityRuntime.prefs = object : SharedPreferences by real {
                override fun edit() = real.edit().also { saves++ }
            }

            assertEquals(end, InGameOverlay.stepResolution(dir), 0f)

            assertEquals(0, saves)
            MainActivityRuntime.prefs = real
        }
    }

    @Test
    fun aStepToTheStoredResolutionIsMadeWhenTheGameRunsAtAnother() {
        store { it.withResolution(3f) }

        assertEquals(3f, InGameOverlay.stepResolution(1), 0f)

        assertEquals(3f, MainActivityRuntime.upscale.value, 0f)
        assertEquals(3f, stored().output.upscaleFloat, 0f)
    }

    @Test
    fun aStepLeavesAnotherGamesSettingsOnAScreenAlone() {
        val others = Settings().withResolution(5f)
        InGameOverlay.currentSerial.value = "SCUS-97481"
        InGameOverlay.settingsState.value = others

        InGameOverlay.stepResolution(1)

        assertEquals(others, InGameOverlay.settingsState.value)
        assertEquals(3f, stored().output.upscaleFloat, 0f)
    }
}
