package com.armsx2.ui.settings

import com.armsx2.config.ConfigStore
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.config.GameDbOverrides
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.config.valueDiffers
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotSame
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Which mark a settings row gets. Getting this wrong does not crash anything, it tells the player
 * something false: that a value is the game database's when it is not, or that it is a default
 * when it is not.
 */
class OverrideMarkTest {
    @Test
    fun returningToGlobalKeepsTheStoredChoiceButClearsTheMark() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        val serial = "SLUS-21452"
        val global = Settings()
        ConfigStore.saveGlobal(global)
        fun mark(): OverrideMark =
            OverrideMarks(ConfigStore.resolveForGame(serial), serial, SettingsScope.Game).markFor("eeCycleRate")
        assertEquals(OverrideMark.None, mark())
        ConfigStore.saveOverrides(serial, JSONObject().put("eeCycleRate", 1))
        assertEquals(OverrideMark.User, mark())
        assertTrue(ConfigStore.save(SettingsScope.Game, serial, global, previous = ConfigStore.resolveForGame(serial)))
        assertEquals(0, ConfigStore.loadOverrides(serial)!!.getInt("eeCycleRate"))
        assertEquals(OverrideMark.None, mark())
        ConfigStore.saveGlobal(global.copy(cpu = global.cpu.copy(eeCycleRate = 1)))
        assertEquals(OverrideMark.User, mark())
    }

    // The JVM has no native game database. Supply the two answers the app caches from it.
    private fun withDatabaseEntry(serial: String, entry: GameDbOverrides.Entry, test: () -> Unit) {
        fun field(name: String) = GameDbOverrides.javaClass.getDeclaredField(name).apply { isAccessible = true }
        val keys = field("claimingKeyCache")
        val previous = keys.get(GameDbOverrides)
        @Suppress("UNCHECKED_CAST")
        val entries = field("entryCache").get(GameDbOverrides) as MutableMap<String, List<GameDbOverrides.Entry>>
        try {
            keys.set(GameDbOverrides, entry.keys.toSet())
            entries[serial] = listOf(entry)
            test()
        } finally {
            entries.remove(serial)
            keys.set(GameDbOverrides, previous)
        }
    }

    @Test
    fun aDatabaseSwitchThatChangesNoValueStillMovesTheMark() {
        val serial = "TEST-00003"
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        ConfigStore.saveGlobal(Settings())
        // What the database sets is the player's own value too.
        val entry = GameDbOverrides.Entry("instantVU1", 1, core = false, userHack = false, listOf("EmuCore/Speedhacks/vu1Instant"))
        withDatabaseEntry(serial, entry) {
            with(InGameOverlay) {
                try {
                    currentSerial.value = serial
                    settingsScope.value = SettingsScope.Game
                    settingsState.value = ConfigStore.resolveForDisplay(serial)
                    val shown = settingsState.value
                    assertTrue(shown.cpu.vu1Instant)
                    assertEquals(OverrideMark.GameDb, OverrideMarks.current().markFor("vu1Instant"))

                    GameDbOverrides.setSwitchedOff(serial, entry.name, true)
                    applyStored(serial)
                    assertEquals(shown, settingsState.value)
                    assertEquals(OverrideMark.None, OverrideMarks.current().markFor("vu1Instant"))

                    GameDbOverrides.setSwitchedOff(serial, entry.name, false)
                    applyStored(serial)
                    assertEquals(OverrideMark.GameDb, OverrideMarks.current().markFor("vu1Instant"))
                } finally {
                    currentSerial.value = null
                    settingsScope.value = SettingsScope.Global
                    settingsState.value = Settings()
                }
            }
        }
    }

    @Test
    fun theMarksAreWorkedOutOnceForOneStateOfTheStore() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        val marks = OverrideMarks.current()
        assertSame(marks, OverrideMarks.current())
        ConfigStore.saveGlobal(Settings())
        assertNotSame(marks, OverrideMarks.current())
    }

    @Test
    fun picturePreferencesStayNeutralRegardlessOfSource() {
        for (field in listOf("upscaleFloat", "aspectRatio", "displayBilinear")) {
            assertEquals(OverrideMark.None, decideMark(field, false, 1, 2))
            assertEquals(OverrideMark.None, decideMark(field, true, 1, 2))
        }
    }

    @Test
    fun databaseInForceStaysPurple() {
        assertEquals(OverrideMark.GameDb, decideMark("eeCycleRate", true, 1, 0))
        assertEquals(OverrideMark.GameDb, decideMark("eeCycleRate", true, 0, 0))
    }

    @Test
    fun compareTheDisplayedValueToWhatWouldApplyWithoutTheChoice() {
        assertEquals(OverrideMark.User, decideMark("eeCycleRate", false, 0, 1))
        assertEquals(OverrideMark.None, decideMark("eeCycleRate", false, 1, 1))
        assertEquals(OverrideMark.None, decideMark("eeCycleRate", false, 1, null))
    }

    @Test
    fun globalScreenComparesAgainstFactoryDefaults() {
        val defaults = Settings()
        val changed = defaults.copy(cpu = defaults.cpu.copy(eeCycleRate = 1))
        assertEquals(OverrideMark.None, OverrideMarks(defaults, null, SettingsScope.Global).markFor("eeCycleRate"))
        assertEquals(OverrideMark.User, OverrideMarks(changed, null, SettingsScope.Global).markFor("eeCycleRate"))
    }

    @Test
    fun valuesWithTheSameTextDoNotDiffer() {
        // A float out of toJson and the same number read back from stored text.
        assertFalse(valueDiffers(1.5f, 1.5))
        assertFalse(valueDiffers(true, true))
        assertFalse(valueDiffers(3, 3))
    }

    @Test
    fun valuesWithDifferentTextDiffer() {
        assertTrue(valueDiffers(3, 4))
        assertTrue(valueDiffers(true, false))
        assertTrue(valueDiffers("Sockets", "Auto"))
    }

    @Test
    fun aFieldMissingOnEitherSideIsNoDifference() {
        assertFalse(valueDiffers(null, 3))
        assertFalse(valueDiffers(3, null))
        assertFalse(valueDiffers(null, null))
    }
}
