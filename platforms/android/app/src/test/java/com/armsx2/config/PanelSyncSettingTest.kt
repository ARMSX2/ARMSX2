// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import com.armsx2.navigation.SettingsCategory
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.runtime.RefreshRateVote
import com.armsx2.runtime.RefreshRateVote.Mode
import com.armsx2.ui.settingshub.categoryOverrideKeys
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class PanelSyncSettingTest {
    private val game = "TEST-00001"
    private val other = "TEST-00002"
    private val oldKey = "syncToHostRefresh"
    private val oldIniKey = "EmuCore/GS/SyncToHostRefreshRate"
    private val iniKey = "EmuCore/GS/PanelSync"

    @Before
    fun freshStore() {
        MainActivityRuntime.prefs = FakeSharedPreferences()
    }

    @Test
    fun onByDefaultAndWrittenUnderItsOwnKey() {
        val settings = Settings()
        assertTrue(settings.display.panelSync)
        assertEquals("true", settings.emittedKeys()[iniKey])
        assertFalse(oldIniKey in settings.emittedKeys())
        assertFalse(settings.toJson().has(oldKey))
        assertTrue("panelSync" in categoryOverrideKeys(SettingsCategory.Performance))
        assertFalse(oldKey in categoryOverrideKeys(SettingsCategory.Advanced))
    }

    @Test
    fun aGameCanTurnItOffAlone() {
        ConfigStore.importSettings(mapOf(game to JSONObject().put("panelSync", false)))
        assertFalse(ConfigStore.loadOverrides(game)!!.getBoolean("panelSync"))
        assertFalse(ConfigStore.resolveForGame(game).display.panelSync)
        assertEquals("false", ConfigStore.resolveForGame(game).emittedKeys()[iniKey])
        assertTrue(ConfigStore.resolveForGame(other).display.panelSync)
    }

    @Test
    fun syncToHostOnBecomesPanelSyncOffInBothLayers() {
        // Old saves hold every field, so the global blob has the old key either way.
        for (globalOn in listOf(true, false)) {
            freshStore()
            MainActivityRuntime.prefs.edit()
                .putString("config.global", JSONObject().put(oldKey, globalOn).toString())
                .putString("config.game.$game", JSONObject().put(oldKey, !globalOn).toString())
                .putString("config.game.$other", JSONObject().put(oldKey, globalOn).toString())
                .apply()
            assertEquals(!globalOn, ConfigStore.loadGlobal().display.panelSync)
            assertEquals(globalOn, ConfigStore.resolveForGame(game).display.panelSync)
            assertEquals(!globalOn, ConfigStore.resolveForGame(other).display.panelSync)
            for (key in listOf(game, other)) {
                val stored = ConfigStore.loadOverrides(key)!!
                assertFalse(stored.has(oldKey))
                assertTrue(stored.has("panelSync"))
            }
            assertFalse(oldIniKey in ConfigStore.resolveForGame(game).emittedKeys())
        }
    }

    @Test
    fun aStoredPanelSyncWinsOverTheOldKey() {
        val both = JSONObject().put(oldKey, true).put("panelSync", true)
        assertTrue(SettingsScope.Global.filterStored(both).getBoolean("panelSync"))
        assertFalse(SettingsScope.Game.filterStored(both).has(oldKey))
        val untouched = JSONObject().put("antiBlur", false)
        assertTrue(withPanelSync(untouched) === untouched)
    }

    @Test
    fun anOldIniOrBackupCarriesTheChoice() {
        assertFalse(Settings().readFromIni(mapOf(oldIniKey to "true")).display.panelSync)
        assertTrue(Settings().readFromIni(mapOf(oldIniKey to "false")).display.panelSync)
        assertFalse(Settings().readFromIni(mapOf(oldIniKey to "false", iniKey to "false")).display.panelSync)

        val global = JSONObject().put(oldKey, true)
        val sparse = JSONObject().put(oldKey, false)
        val checkedGlobal = GameSettingsTransfer.checkGlobal(global).settings
        assertFalse(checkedGlobal.has(oldKey))
        assertFalse(checkedGlobal.getBoolean("panelSync"))
        val checkedGame = GameSettingsTransfer.checkGame(sparse).settings
        assertFalse(checkedGame.has(oldKey))
        assertTrue(checkedGame.getBoolean("panelSync"))
        assertNull(GameSettingsTransfer.checkGame(sparse).skipped[oldKey])
    }

    /** Off, the core never says that the panel lock would follow, so the request is the smallest timing error. */
    @Test
    fun offTheRefreshRequestIsTheSmallestTimingError() {
        val off = Settings().let { it.copy(display = it.display.copy(panelSync = false)) }
        val modes = listOf(Mode(1920, 1080, 100f), Mode(1920, 1080, 120f))
        val requests = mutableListOf<Float>()
        for (guestHz in listOf(59.94f, 50f)) {
            assertTrue(RefreshRateVote.settingsAllow(off, guestHz))
            RefreshRateVote { requests.add(it) }.update(guestHz, false, 1, Mode(1920, 1080, 60f), floatArrayOf(100f, 120f), modes)
        }
        assertEquals(listOf(120f, 100f), requests)
    }

    /** The switch of frame generation stays on without a Lossless.dll, on a GPU it does not support, and with OpenGL. */
    @Test
    fun onlyFrameGenerationThatCanRunStopsTheRefreshRequest() {
        val on = Settings().let { it.copy(graphics = it.graphics.copy(lsfgEnabled = true, lsfgDllPath = "a.dll")) }
        assertFalse(RefreshRateVote.settingsAllow(on, 59.94f) { path -> path == "a.dll" })
        assertTrue(RefreshRateVote.settingsAllow(on, 59.94f) { false })
        val openGl = on.copy(output = on.output.copy(renderer = "opengl"))
        assertTrue(RefreshRateVote.settingsAllow(openGl, 59.94f) { true })
    }
}
