package com.armsx2.config

import com.armsx2.navigation.SettingsCategory
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.settingshub.resetCategory
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Before
import org.junit.Test

/**
 * The VU1 thread, the IOP thread and the GS split are Auto / On / Off choices (0 / 1 / 2), Auto by default. The core
 * reads them from VU1ThreadChoice, IOPThreadChoice and GSSplitChoice. The global on/off switches they replace are not
 * carried over: an old global save loads as Auto for all three. A game's own switches are the player's, and become its
 * On or Off (ConfigStore.migrateGameThreadChoices).
 */
class ThreadChoiceSettingTest {
    private lateinit var prefs: FakeSharedPreferences

    private val auto = Settings.THREAD_AUTO
    private val on = Settings.THREAD_ON
    private val off = Settings.THREAD_OFF

    private fun choices(vu1: Int, iop: Int, split: Int): Settings = Settings().let {
        it.copy(
            cpu = it.cpu.copy(vu1ThreadChoice = vu1, iopThreadChoice = iop),
            display = it.display.copy(gsSplitChoice = split),
        )
    }

    private fun Settings.threadChoices() = Triple(cpu.vu1ThreadChoice, cpu.iopThreadChoice, display.gsSplitChoice)

    private val vu1Key = "EmuCore/Speedhacks/VU1ThreadChoice"
    private val iopKey = "EmuCore/Speedhacks/IOPThreadChoice"
    private val splitKey = "EmuCore/GS/GSSplitChoice"

    @Before
    fun freshStore() {
        prefs = FakeSharedPreferences(folderChecked = true)
        MainActivityRuntime.prefs = prefs
    }

    @Test
    fun allThreeAreAutoByDefault() {
        assertEquals(Triple(auto, auto, auto), Settings().threadChoices())
        assertEquals(Triple(auto, auto, auto), Settings.fromJson(JSONObject()).threadChoices())
        assertEquals(Triple(auto, auto, auto), ConfigStore.freshInstallSettings(hasVulkan11 = true).threadChoices())
    }

    @Test
    fun anOldSaveWithTheOnOffSwitchesLoadsAsAuto() {
        val old = Settings().toJson()
            .put("mtvu", false)
            .put("iopThread", true)
            .put("gsBackThreadMode", 1)
        assertEquals(Triple(auto, auto, auto), Settings.fromJson(old).threadChoices())

        // The same for a game's own blob over a global that is still Auto.
        val blob = JSONObject().put("mtvu", false).put("iopThread", true).put("gsBackThreadMode", 1)
        assertEquals(Triple(auto, auto, auto), Settings.merge(Settings(), blob).threadChoices())
    }

    @Test
    fun theSettingsFileKeepsEachChoice() {
        val s = choices(off, on, on)
        assertEquals(Triple(off, on, on), Settings.fromJson(JSONObject(s.toJson().toString())).threadChoices())
        assertFalse(s.toJson().has("mtvu"))
        assertFalse(s.toJson().has("iopThread"))
        assertFalse(s.toJson().has("gsBackThreadMode"))
    }

    @Test
    fun theCoreGetsTheNewKeysAsNumbersAndNoneOfTheOldOnes() {
        val keys = choices(off, on, auto).emittedKeys()
        assertEquals("2", keys[vu1Key])
        assertEquals("1", keys[iopKey])
        assertEquals("0", keys[splitKey])
        assertFalse(keys.containsKey("EmuCore/Speedhacks/vuThread"))
        assertFalse(keys.containsKey("EmuCore/Speedhacks/iopThread"))
        assertFalse(keys.containsKey("EmuCore/GS/GSBackThreadMode"))
    }

    @Test
    fun theChoicesAreReadBackFromTheNewKeysOnly() {
        val ini = mapOf(vu1Key to "2", iopKey to "1", splitKey to "1")
        assertEquals(Triple(off, on, on), Settings().readFromIni(ini).threadChoices())
        val old = mapOf(
            "EmuCore/Speedhacks/vuThread" to "false",
            "EmuCore/Speedhacks/iopThread" to "true",
            "EmuCore/GS/GSBackThreadMode" to "1",
        )
        assertEquals(Triple(auto, auto, auto), Settings().readFromIni(old).threadChoices())
    }

    @Test
    fun aGameCanBeAutoUnderAGlobalOn() {
        val global = choices(on, on, on)
        val game = choices(auto, on, off)

        val overrides = Settings.diff(global, game)
        assertEquals(auto, overrides.getInt("vu1ThreadChoice"))
        assertEquals(off, overrides.getInt("gsSplitChoice"))
        assertFalse("the same as global, so not stored", overrides.has("iopThreadChoice"))
        assertEquals(Triple(auto, on, off), Settings.merge(global, overrides).threadChoices())

        // The game's file carries every key that differs from global's, so the per-game Auto reaches the core as an
        // explicit 0 instead of being left to inherit global's On.
        val baseline = global.emittedKeys()
        val effective = Settings.merge(global, overrides).emittedKeys()
        assertEquals("1", baseline[vu1Key])
        assertEquals("0", effective[vu1Key])
        assertEquals("2", effective[splitKey])
        assertEquals(baseline[iopKey], effective[iopKey])
    }

    @Test
    fun aGameSaveDropsTheOldSwitchesFromItsBlob() {
        prefs.edit()
            .putString("config.global", Settings().toJson().toString())
            .putString("config.game.SLUS-20001", """{"mtvu":false,"iopThread":true,"gsBackThreadMode":1,"audioVolume":56}""")
            .apply()

        val resolved = ConfigStore.resolveForGame("SLUS-20001")
        assertEquals(Triple(auto, auto, auto), resolved.threadChoices())
        ConfigStore.save(SettingsScope.Game, "SLUS-20001", resolved)

        val stored = JSONObject(prefs.getString("config.game.SLUS-20001", null)!!)
        assertFalse(stored.has("mtvu"))
        assertFalse(stored.has("iopThread"))
        assertFalse(stored.has("gsBackThreadMode"))
        assertEquals(56, stored.getInt("audioVolume"))
    }

    // ---- a game's settings screen saves with what it held before (ConfigStore.save's previous)

    private val gameKey = "SLUS-20001"

    /** One change on the game's settings screen, saved the way the screens save it. */
    private fun saveOnGameScreen(change: (Settings) -> Settings) {
        val screen = ConfigStore.resolveForGame(gameKey)
        ConfigStore.save(SettingsScope.Game, gameKey, change(screen), previous = screen)
    }

    private fun storedForGame(): JSONObject = ConfigStore.loadOverrides(gameKey) ?: JSONObject()

    @Test
    fun aGameScreenStoresAutoUnderAGlobalOn() {
        ConfigStore.saveGlobal(choices(on, on, on))

        saveOnGameScreen { it.copy(cpu = it.cpu.copy(vu1ThreadChoice = auto)) }

        // Auto is not global's value, so it is the game's own, and the game's file carries the 0: absent, the game
        // would follow global's On.
        assertEquals(setOf("vu1ThreadChoice"), storedForGame().keys().asSequence().toSet())
        assertEquals(auto, storedForGame().getInt("vu1ThreadChoice"))
        val resolved = ConfigStore.resolveForGame(gameKey)
        assertEquals(Triple(auto, on, on), resolved.threadChoices())
        assertEquals("1", ConfigStore.loadGlobal().emittedKeys()[vu1Key])
        assertEquals("0", resolved.emittedKeys()[vu1Key])
        // The row is marked as the game's own because Auto differs from global's On, even though
        // Auto is the factory default.
        assertEquals(com.armsx2.ui.settings.OverrideMark.User, vu1RowMark())
    }

    @Test
    fun aGameScreenSetBackToGlobalKeepsTheKeyAndLosesTheMark() {
        ConfigStore.saveGlobal(choices(on, on, on))

        saveOnGameScreen { it.copy(cpu = it.cpu.copy(vu1ThreadChoice = auto)) }
        saveOnGameScreen { it.copy(cpu = it.cpu.copy(vu1ThreadChoice = on)) }

        assertEquals(on, storedForGame().getInt("vu1ThreadChoice"))
        assertEquals(com.armsx2.ui.settings.OverrideMark.None, vu1RowMark())

        // Global moves on, the game stays where it was put, and the row says so again.
        ConfigStore.saveGlobal(choices(auto, on, on))
        assertEquals(on, ConfigStore.resolveForGame(gameKey).cpu.vu1ThreadChoice)
        assertEquals(com.armsx2.ui.settings.OverrideMark.User, vu1RowMark())
    }

    /** The mark on the game's VU1 thread row, from what is stored, as OverrideMarks works it out. */
    private fun vu1RowMark(): com.armsx2.ui.settings.OverrideMark {
        val field = "vu1ThreadChoice"
        return com.armsx2.ui.settings.decideMark(
            gameDbSetsIt = false, overridesDatabase = false, differsFromDefault = false,
            gameDiffersFromGlobal = storedForGame().has(field) && valueDiffers(
                ConfigStore.resolveForGame(gameKey).toJson().opt(field),
                ConfigStore.loadGlobal().toJson().opt(field),
            ),
        )
    }

    @Test
    fun aChoiceSetForAGameStaysItsOwnWhenGlobalComesToEqualIt() {
        saveOnGameScreen { it.copy(cpu = it.cpu.copy(iopThreadChoice = on)) }
        ConfigStore.saveGlobal(choices(auto, on, auto))
        saveOnGameScreen { it.copy(display = it.display.copy(gsSplitChoice = off)) }

        assertEquals(setOf("iopThreadChoice", "gsSplitChoice"), storedForGame().keys().asSequence().toSet())
        ConfigStore.saveGlobal(choices(auto, off, auto))
        assertEquals(Triple(auto, on, off), ConfigStore.resolveForGame(gameKey).threadChoices())
    }

    @Test
    fun aGameScreenLeavesAThreadChoiceItDidNotChangeToGlobal() {
        // The screen was read while global was On; global is Off by the time the screen saves another change.
        ConfigStore.saveGlobal(choices(on, on, on))
        val screen = ConfigStore.resolveForGame(gameKey)
        ConfigStore.saveGlobal(choices(off, off, off))

        ConfigStore.save(SettingsScope.Game, gameKey, screen.copy(audio = screen.audio.copy(audioVolume = 56)), previous = screen)

        assertEquals(setOf("audioVolume"), storedForGame().keys().asSequence().toSet())
        assertEquals(Triple(off, off, off), ConfigStore.resolveForGame(gameKey).threadChoices())
    }

    @Test
    fun aGameScreenSaveDropsTheOldSwitchesFromItsBlob() {
        prefs.edit()
            .putString("config.game.$gameKey", """{"mtvu":false,"iopThread":true,"gsBackThreadMode":1,"affinityMode":7,"audioVolume":56}""")
            .apply()

        saveOnGameScreen { it.copy(audio = it.audio.copy(audioVolume = 60)) }

        assertEquals(setOf("audioVolume"), storedForGame().keys().asSequence().toSet())
        assertEquals(60, storedForGame().getInt("audioVolume"))
    }

    @Test
    fun aGamesOldSwitchesBecomeItsChoices() {
        val blob = JSONObject().put("mtvu", false).put("iopThread", true).put("gsBackThreadMode", 1).put("audioVolume", 56)
        val moved = ConfigStore.withThreadChoicesMigrated(blob, null)!!
        assertEquals(off, moved.getInt("vu1ThreadChoice"))
        assertEquals(on, moved.getInt("iopThreadChoice"))
        assertEquals(on, moved.getInt("gsSplitChoice"))
        assertFalse(moved.has("mtvu"))
        assertFalse(moved.has("iopThread"))
        assertFalse(moved.has("gsBackThreadMode"))
        assertEquals(56, moved.getInt("audioVolume"))
        assertEquals(Triple(off, on, on), Settings.merge(Settings(), moved).threadChoices())

        val offs = ConfigStore.withThreadChoicesMigrated(JSONObject().put("iopThread", false).put("gsBackThreadMode", 0), null)!!
        assertEquals(off, offs.getInt("iopThreadChoice"))
        assertEquals(off, offs.getInt("gsSplitChoice"))
        assertFalse(offs.has("vu1ThreadChoice"))
    }

    @Test
    fun aGameWithoutTheOldSwitchesIsLeftAloneAndAChoiceItHasStays() {
        assertNull(ConfigStore.withThreadChoicesMigrated(JSONObject().put("vu1ThreadChoice", on), null))
        val moved = ConfigStore.withThreadChoicesMigrated(JSONObject().put("mtvu", false).put("vu1ThreadChoice", auto), null)!!
        assertEquals(auto, moved.getInt("vu1ThreadChoice"))
        assertFalse(moved.has("mtvu"))
    }

    @Test
    fun aSwitchAutoTuneWroteIsNotThePlayers() {
        val blob = JSONObject().put("iopThread", true).put("gsBackThreadMode", 1)
        val priors = JSONObject()
            .put("iopThread", JSONObject().put("committed", true))
            .put("gsBackThreadMode", JSONObject().put("prior", 0).put("committed", 1))
        val moved = ConfigStore.withThreadChoicesMigrated(blob, priors)!!
        assertFalse("the game had no switch of its own before auto-tune", moved.has("iopThreadChoice"))
        assertEquals("the player's off before auto-tune", off, moved.getInt("gsSplitChoice"))

        // The player changed it after auto-tune: theirs.
        val changed = ConfigStore.withThreadChoicesMigrated(JSONObject().put("iopThread", false), priors)!!
        assertEquals(off, changed.getInt("iopThreadChoice"))
    }

    @Test
    fun theStoreMovesEveryGamesOldSwitches() {
        prefs.edit()
            .putString("config.global", Settings().toJson().toString())
            .putString("config.game.SLUS-20001", """{"mtvu":false,"audioVolume":56}""")
            .putString("config.game.SLUS-20002", """{"audioVolume":40}""")
            .putString("config.game.SLUS-20003", """{"iopThread":true}""")
            .putString("config.autotune.prior.SLUS-20003", """{"iopThread":{"committed":true}}""")
            .apply()
        ConfigStore.migrateGameThreadChoices()

        assertEquals(Triple(off, auto, auto), ConfigStore.resolveForGame("SLUS-20001").threadChoices())
        val first = JSONObject(prefs.getString("config.game.SLUS-20001", null)!!)
        assertFalse(first.has("mtvu"))
        assertEquals(56, first.getInt("audioVolume"))
        assertEquals("""{"audioVolume":40}""", prefs.getString("config.game.SLUS-20002", null))
        assertNull("auto-tune's switch leaves an empty game behind", prefs.getString("config.game.SLUS-20003", null))
    }

    @Test
    fun clampingAndRoundingResetIndependently() {
        val defaults = Settings()
        val changed = defaults.copy(
            cpu = defaults.cpu.copy(eeClampMode = 2, vuClampMode = 2, vu1ClampMode = 2),
            emuCore = defaults.emuCore.copy(eeFpuRoundMode = 0, vu0RoundMode = 0, vu1RoundMode = 0),
        )
        val speed = changed.resetCategory(SettingsCategory.Performance)
        assertEquals(changed.cpu, speed.cpu)
        assertEquals(defaults.emuCore.eeFpuRoundMode, speed.emuCore.eeFpuRoundMode)
        assertEquals(defaults.emuCore.vu0RoundMode, speed.emuCore.vu0RoundMode)
        assertEquals(defaults.emuCore.vu1RoundMode, speed.emuCore.vu1RoundMode)
        val fixes = changed.resetCategory(SettingsCategory.Advanced)
        assertEquals(defaults.cpu.eeClampMode, fixes.cpu.eeClampMode)
        assertEquals(defaults.cpu.vuClampMode, fixes.cpu.vuClampMode)
        assertEquals(defaults.cpu.vu1ClampMode, fixes.cpu.vu1ClampMode)
        assertEquals(changed.emuCore.eeFpuRoundMode, fixes.emuCore.eeFpuRoundMode)
        assertEquals(changed.emuCore.vu0RoundMode, fixes.emuCore.vu0RoundMode)
        assertEquals(changed.emuCore.vu1RoundMode, fixes.emuCore.vu1RoundMode)
    }

    @Test
    fun resetGivesAuto() {
        val forced = choices(off, on, on)
        val perf = forced.resetCategory(SettingsCategory.Performance)
        assertEquals(auto, perf.cpu.vu1ThreadChoice)
        assertEquals(auto, perf.cpu.iopThreadChoice)
        assertEquals(auto, perf.display.gsSplitChoice)
        assertEquals("Speed owns all three thread choices", on, forced.resetCategory(SettingsCategory.Graphics).display.gsSplitChoice)
    }

    @Test
    fun aValueOutsideTheThreeIsAutoAsInTheCore() {
        val keys = choices(7, -1, 3).emittedKeys()
        assertEquals("0", keys[vu1Key])
        assertEquals("0", keys[iopKey])
        assertEquals("0", keys[splitKey])

        // A hand-edited file, an imported set or a game's blob loads as Auto, so the row shows what runs.
        val ini = mapOf(vu1Key to "7", iopKey to "-1", splitKey to "3")
        assertEquals(Triple(auto, auto, auto), Settings().readFromIni(ini).threadChoices())
        val json = Settings().toJson().put("vu1ThreadChoice", 7).put("iopThreadChoice", -1).put("gsSplitChoice", 3)
        assertEquals(Triple(auto, auto, auto), Settings.fromJson(json).threadChoices())
        val blob = JSONObject().put("vu1ThreadChoice", 7).put("iopThreadChoice", -1).put("gsSplitChoice", 3)
        assertEquals(Triple(auto, auto, auto), Settings.merge(choices(on, on, on), blob).threadChoices())
    }
}
