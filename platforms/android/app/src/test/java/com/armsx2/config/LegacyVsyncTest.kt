// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import com.armsx2.navigation.SettingsCategory
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.settingshub.categoryOverrideKeys
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class LegacyVsyncTest {
    private val game = "TEST-00001"
    private val oldKey = "vsyncEnable"
    private val oldIniKey = "EmuCore/GS/VsyncEnable"
    private val queue = "EmuCore/GS/VsyncQueueSize"

    @Before
    fun freshStore() {
        MainActivityRuntime.prefs = FakeSharedPreferences()
    }

    @Test
    fun oldIniValuesDoNotReachEitherExport() {
        for (value in listOf("true", "false", "1", "0", null)) {
            val ini = mutableMapOf(queue to "0")
            if (value != null) ini[oldIniKey] = value
            val restored = Settings().readFromIni(ini)
            val emitted = restored.emittedKeys()
            assertFalse(oldIniKey in emitted)
            assertEquals("0", emitted[queue])
            assertFalse(restored.toJson().has(oldKey))
            assertFalse(restored.toGlobalJson().has(oldKey))
        }
        assertFalse(oldKey in categoryOverrideKeys(SettingsCategory.Graphics))
        assertTrue("vsyncQueueSize" in categoryOverrideKeys(SettingsCategory.Performance))
    }

    @Test
    fun legacyPreferencesCannotShadowTheGameOrCreateAnEmptyPin() {
        for (value in listOf(true, false)) {
            val global = JSONObject().put(oldKey, value).put("dynamicPacing", true)
            val sparse = JSONObject().put(oldKey, !value)
            MainActivityRuntime.prefs.edit()
                .putString("config.global", global.toString())
                .putString("config.game.$game", sparse.toString())
                .apply()
            assertFalse(ConfigStore.loadGlobal().cpu.dynamicPacing)
            assertNull(ConfigStore.loadOverrides(game))
            assertFalse(game in ConfigStore.allOverrides())
            assertFalse(oldIniKey in ConfigStore.resolveForGame(game).emittedKeys())

            sparse.put("dynamicPacing", false).put("vsyncQueueSize", 0)
            ConfigStore.importSettings(mapOf(game to sparse))
            val stored = ConfigStore.loadOverrides(game)!!
            assertFalse(stored.has(oldKey))
            assertFalse(stored.getBoolean("dynamicPacing"))
            assertEquals(0, ConfigStore.resolveForGame(game).hwFixes.vsyncQueueSize)
        }
    }

    @Test
    fun anOldBackupCannotRestoreManualVsync() {
        val global = JSONObject().put(oldKey, true).put("dynamicPacing", true)
        val sparse = JSONObject().put(oldKey, false).put("dynamicPacing", true)
        assertFalse(GameSettingsTransfer.checkGlobal(global).settings.has(oldKey))
        assertFalse(GameSettingsTransfer.checkGame(sparse).settings.has(oldKey))
        val file = GameSettingsTransfer.export(
            mapOf(game to sparse), emptyMap(), global, GameSettingsTransfer.Source("test", 1, null),
        )
        val imported = GameSettingsTransfer.parse(file.toString())!!
        assertFalse(imported.global!!.has(oldKey))
        assertFalse(imported.global!!.has("dynamicPacing"))
        val settings = imported.games.single().settings
        assertFalse(settings.has(oldKey))
        assertTrue(settings.getBoolean("dynamicPacing"))
    }
}
