package com.armsx2.config

import com.armsx2.runtime.MainActivityRuntime
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/**
 * The IOP thread choice is Auto by default, and a save made while the lag defaulted to 24576 is moved to the one-frame
 * default once.
 *
 * The migration is tested against the store the app reads (SharedPreferences: `config.global` and the per-game
 * `config.game.<serial>` blobs), not the `armsx2-settings.json` mirror in the data folder, which [ConfigStore] only
 * writes through to and reads back when `config.global` is missing.
 */
class IopThreadLagMigrationTest {
    private lateinit var prefs: FakeSharedPreferences

    /** What Settings.toJson wrote while the lag default was 24576. */
    private fun oldSave(lag: Int = 24576, iopThreadChoice: Int = Settings.THREAD_AUTO): String =
        Settings().toJson().put("iopThreadChoice", iopThreadChoice).put("iopThreadLag", lag).toString()

    @Before
    fun freshStore() {
        prefs = FakeSharedPreferences()
        MainActivityRuntime.prefs = prefs
    }

    // ---- the defaults

    @Test
    fun theThreadIsAutoAndTheLagIsOneFrameByDefault() {
        assertEquals(Settings.THREAD_AUTO, Settings().cpu.iopThreadChoice)
        assertEquals(4_915_200, Settings().cpu.iopThreadLag)
    }

    @Test
    fun aSettingsFileThatNamesNeitherKeyGetsTheDefaults() {
        val loaded = Settings.fromJson(JSONObject())
        assertEquals(Settings.THREAD_AUTO, loaded.cpu.iopThreadChoice)
        assertEquals(4_915_200, loaded.cpu.iopThreadLag)
    }

    // ---- the move itself

    @Test
    fun anOldSaveGetsTheOneFrameLag() {
        val moved = ConfigStore.withIopThreadLagMigrated(Settings.fromJson(JSONObject(oldSave())))
        assertEquals(4_915_200, moved.cpu.iopThreadLag)
    }

    @Test
    fun anyOtherLagIsKept() {
        for (lag in listOf(4096, 6144, 12288, 24575, 24577, 196_608, 4_915_200, 9_830_400)) {
            val moved = ConfigStore.withIopThreadLagMigrated(Settings.fromJson(JSONObject(oldSave(lag))))
            assertEquals("lag $lag", lag, moved.cpu.iopThreadLag)
        }
    }

    @Test
    fun aSaveThatNeedsNoMoveComesBackAsTheSameObject() {
        val current = Settings()
        assertSame(current, ConfigStore.withIopThreadLagMigrated(current))
    }

    @Test
    fun onlyTheLagIsTouchedAndTheThreadSettingStaysWhateverItWas() {
        for (thread in listOf(Settings.THREAD_AUTO, Settings.THREAD_ON, Settings.THREAD_OFF)) {
            val old = Settings.fromJson(JSONObject(oldSave(iopThreadChoice = thread)))
            val moved = ConfigStore.withIopThreadLagMigrated(old)
            assertEquals(thread, moved.cpu.iopThreadChoice)
            assertEquals(old.copy(cpu = old.cpu.copy(iopThreadLag = 4_915_200)), moved)
        }
    }

    // ---- against the live store

    @Test
    fun theMigrationMovesTheGlobalSaveInSharedPreferences() {
        prefs.edit().putString("config.global", oldSave()).apply()

        ConfigStore.migrateIopThreadLag()

        val stored = JSONObject(prefs.getString("config.global", null)!!)
        assertEquals(4_915_200, stored.getInt("iopThreadLag"))
        assertEquals("the thread setting is not moved", Settings.THREAD_AUTO, stored.getInt("iopThreadChoice"))
        assertEquals(4_915_200, ConfigStore.loadGlobal().cpu.iopThreadLag)
        assertTrue(prefs.getBoolean("config.migrated.iopThreadLag", false))
    }

    @Test
    fun aThreadTheUserTurnedOnIsLeftOn() {
        prefs.edit().putString("config.global", oldSave(iopThreadChoice = Settings.THREAD_ON)).apply()
        ConfigStore.migrateIopThreadLag()
        val loaded = ConfigStore.loadGlobal()
        assertEquals(Settings.THREAD_ON, loaded.cpu.iopThreadChoice)
        assertEquals(4_915_200, loaded.cpu.iopThreadLag)
    }

    @Test
    fun aLagThePlayerPickedInTheStoreIsKept() {
        prefs.edit().putString("config.global", oldSave(lag = 12288)).apply()
        ConfigStore.migrateIopThreadLag()
        assertEquals(12288, ConfigStore.loadGlobal().cpu.iopThreadLag)
    }

    @Test
    fun itRunsOnceAndALagPickedAfterwardsStays() {
        prefs.edit().putString("config.global", oldSave()).apply()
        ConfigStore.migrateIopThreadLag()

        // The player picks the old lag on purpose.
        val global = ConfigStore.loadGlobal()
        ConfigStore.saveGlobal(global.copy(cpu = global.cpu.copy(iopThreadLag = 24576)))

        ConfigStore.migrateIopThreadLag() // the next launch

        assertEquals(24576, ConfigStore.loadGlobal().cpu.iopThreadLag)
    }

    @Test
    fun theGamesWithTheirOwnLagKeepIt() {
        prefs.edit()
            .putString("config.global", oldSave())
            // Pinned at the old default lag for this game.
            .putString("config.game.SLUS-20001", """{"iopThreadLag":24576}""")
            // A game that turned the thread on for itself.
            .putString("config.game.SLUS-20002", """{"iopThreadChoice":1}""")
            // A game with a blob that says nothing about the thread.
            .putString("config.game.SLUS-20003", """{"vu1ThreadChoice":2}""")
            .apply()

        ConfigStore.migrateIopThreadLag()

        // The blobs are byte for byte what they were.
        assertEquals("""{"iopThreadLag":24576}""", prefs.getString("config.game.SLUS-20001", null))
        assertEquals("""{"iopThreadChoice":1}""", prefs.getString("config.game.SLUS-20002", null))
        assertEquals("""{"vu1ThreadChoice":2}""", prefs.getString("config.game.SLUS-20003", null))

        // What each game runs with: its own choice where it made one, the new global lag where it did not.
        assertEquals(24576, ConfigStore.resolveForGame("SLUS-20001").cpu.iopThreadLag)
        assertEquals(4_915_200, ConfigStore.resolveForGame("SLUS-20002").cpu.iopThreadLag)
        assertEquals(Settings.THREAD_ON, ConfigStore.resolveForGame("SLUS-20002").cpu.iopThreadChoice)
        assertEquals(4_915_200, ConfigStore.resolveForGame("SLUS-20003").cpu.iopThreadLag)
        assertEquals(Settings.THREAD_AUTO, ConfigStore.resolveForGame("SLUS-20003").cpu.iopThreadChoice)
        assertEquals(4_915_200, ConfigStore.resolveForGame(null).cpu.iopThreadLag)
    }

    @Test
    fun anInstallWithNoSaveHasNothingToMoveAndIsMarkedDone() {
        ConfigStore.migrateIopThreadLag()

        assertNull(prefs.getString("config.global", null))
        assertTrue(prefs.getBoolean("config.migrated.iopThreadLag", false))
        assertEquals(4_915_200, ConfigStore.loadGlobal().cpu.iopThreadLag)
    }

    @Test
    fun aSaveThatNeedsNoMoveIsNotRewritten() {
        val current = Settings().toJson().toString()
        prefs.edit().putString("config.global", current).apply()
        ConfigStore.migrateIopThreadLag()
        assertEquals(current, prefs.getString("config.global", null))
    }
}
