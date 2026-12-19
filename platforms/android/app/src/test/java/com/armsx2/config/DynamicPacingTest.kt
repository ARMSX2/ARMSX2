// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import com.armsx2.navigation.SettingsCategory
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.settingshub.categoryOverrideKeys
import com.armsx2.ui.settingshub.pruneOverrides
import com.armsx2.ui.settingshub.resetsOnlyDynamicPacing
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class DynamicPacingTest {
    private val game = "TEST-00001"
    private val other = "TEST-00002"
    private val field = "dynamicPacing"
    private val key = "EmuCore/Speedhacks/DynamicPacing"

    @Before
    fun freshStore() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
    }

    // The JVM has no native game database. Supply just the two answers the app caches from JNI.
    private fun withDatabase(test: (GameDbOverrides.Entry) -> Unit) {
        val db = GameDbOverrides
        val keys = db.javaClass.getDeclaredField("claimingKeyCache").apply { isAccessible = true }
        val previous = keys.get(db)
        @Suppress("UNCHECKED_CAST")
        val entries = db.javaClass.getDeclaredField("entryCache").apply { isAccessible = true }
            .get(db) as MutableMap<String, List<GameDbOverrides.Entry>>
        val entry = GameDbOverrides.Entry(field, 1, true, false, listOf(key))
        try {
            keys.set(db, setOf(key))
            entries[game] = listOf(entry)
            entries[other] = emptyList()
            test(entry)
        } finally {
            entries.remove(game)
            entries.remove(other)
            keys.set(db, previous)
        }
    }

    private fun edit(serial: String, change: (Settings) -> Settings) {
        val before = ConfigStore.resolveForDisplay(serial)
        ConfigStore.save(SettingsScope.Game, serial, change(before), previous = before)
    }

    private fun set(serial: String, on: Boolean) =
        edit(serial) { it.copy(cpu = it.cpu.copy(dynamicPacing = on)) }

    private fun assertPin(serial: String, on: Boolean) {
        assertEquals(on, ConfigStore.loadOverrides(serial)!!.getBoolean(field))
        assertEquals(on, ConfigStore.resolveForDisplay(serial).cpu.dynamicPacing)
        val stored = ConfigStore.resolveForGame(serial)
        val emitted = stored.emittedKeys()
        assertEquals(on.toString(), emitted[key])
        // An explicit Off equals the baseline. The claim is what makes it into the sparse INI.
        assertTrue(key in GameDbOverrides.claimsFor(serial, stored, ConfigStore.loadGlobal(), emitted).keys)
    }

    @Test
    fun choicesSurviveOtherEditsAndTransferInBothDirections() = withDatabase {
        assertTrue(ConfigStore.resolveForDisplay(game).cpu.dynamicPacing)
        assertFalse(ConfigStore.resolveForDisplay(other).cpu.dynamicPacing)
        edit(game) { it.copy(audio = it.audio.copy(audioVolume = 62)) }
        assertFalse(ConfigStore.loadOverrides(game)!!.has(field))
        set(game, false)
        set(other, true)
        for (serial in listOf(game, other)) {
            edit(serial) { it.copy(audio = it.audio.copy(audioVolume = 72)) }
            assertPin(serial, serial == other)
        }
        val source = GameSettingsTransfer.Source("test", 1, null)
        val exported = GameSettingsTransfer.export(ConfigStore.allOverrides(), emptyMap(), null, source)
        val read = GameSettingsTransfer.parse(exported.toString())!!
        freshStore()
        ConfigStore.importSettings(read.games.associate { it.key!! to GameSettingsTransfer.checkGame(it.settings).settings })
        assertPin(game, false)
        assertPin(other, true)
    }

    @Test
    fun choosingTheDatabaseValueStaysPinnedUntilResetOrRelease() = withDatabase { entry ->
        set(game, false)
        set(game, true)
        assertPin(game, true)
        GameDbOverrides.releaseSetting(game, entry, ConfigStore.loadGlobal())
        assertNull(ConfigStore.loadOverrides(game))
        set(game, false)
        edit(game) { it.copy(audio = it.audio.copy(audioVolume = 77)) }
        val kept = pruneOverrides(ConfigStore.loadOverrides(game)!!, categoryOverrideKeys(SettingsCategory.Performance))!!
        ConfigStore.saveOverrides(game, kept)
        assertTrue(ConfigStore.resolveForDisplay(game).cpu.dynamicPacing)
        assertEquals(77, ConfigStore.resolveForGame(game).audio.audioVolume)
        assertFalse(kept.has(field))
        set(other, true)
        ConfigStore.clearOverrides(other)
        assertFalse(ConfigStore.resolveForDisplay(other).cpu.dynamicPacing)
    }

    @Test
    fun disablingGameFixesSuppressesOnlyTheDatabaseDefault() = withDatabase {
        with(InGameOverlay) {
            val previous = settingsState.value
            val serial = currentSerial.value
            val scope = settingsScope.value
            val limit = frameLimitOn.value
            try {
                currentSerial.value = game
                settingsScope.value = SettingsScope.Game
                assertTrue(editingGame)
                val shown = ConfigStore.resolveForDisplay(game)
                settingsState.value = shown
                assertTrue(shown.cpu.dynamicPacing)
                saveSettings(shown.copy(emuCore = shown.emuCore.copy(enableGameFixes = false)))
                val afterFixes = settingsState.value
                assertFalse(afterFixes.cpu.dynamicPacing)
                saveSettings(afterFixes.copy(cpu = afterFixes.cpu.copy(dynamicPacing = true)))
                assertPin(game, true)
                settingsScope.value = SettingsScope.Global
                assertFalse(editingGame)
            } finally {
                settingsState.value = previous
                currentSerial.value = serial
                settingsScope.value = scope
                frameLimitOn.value = limit
            }
        }
    }

    @Test
    fun onlyPacingEditsCanSkipReapplyingTheLimiter() = withDatabase {
        val on = ConfigStore.resolveForDisplay(game)
        set(game, false)
        val off = ConfigStore.resolveForDisplay(game)
        assertTrue(off.changesOnlyDynamicPacing(on))
        assertTrue(on.changesOnlyDynamicPacing(off))
        assertFalse(on.changesOnlyDynamicPacing(on))
        val mixed = off.copy(frameLimit = off.frameLimit.copy(nominalSpeedPercent = 150))
        assertFalse(mixed.changesOnlyDynamicPacing(on))
        assertFalse(mixed.changesOnlyDynamicPacing(off))
    }

    @Test
    fun resettingPacingReloadsItsLayerEvenWhenTheDatabaseAgrees() = withDatabase {
        set(game, false)
        set(game, true)
        edit(game) { it.copy(audio = it.audio.copy(audioVolume = 58)) }
        val overrides = ConfigStore.loadOverrides(game)!!
        assertTrue(resetsOnlyDynamicPacing(overrides, SettingsCategory.Performance))
        assertFalse(resetsOnlyDynamicPacing(overrides, SettingsCategory.Audio))
        overrides.put("nominalSpeedPercent", 125)
        assertFalse(resetsOnlyDynamicPacing(overrides, SettingsCategory.Performance))
        overrides.remove(field)
        assertFalse(resetsOnlyDynamicPacing(overrides, SettingsCategory.Performance))
    }

    @Test
    fun globalSettingsCannotEnablePacing() {
        val on = Settings().copy(cpu = CpuSettings(dynamicPacing = true))
        ConfigStore.saveGlobal(on)
        assertFalse(ConfigStore.resolveForGame(game).cpu.dynamicPacing)
        assertFalse(GameSettingsTransfer.checkGlobal(on.toJson()).settings.has(field))
        assertFalse(Settings().readFromIni(mapOf(key to "true")).cpu.dynamicPacing)
    }
}
