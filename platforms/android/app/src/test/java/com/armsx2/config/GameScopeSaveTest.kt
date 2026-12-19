package com.armsx2.config

import com.armsx2.runtime.MainActivityRuntime
import org.json.JSONArray
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/**
 * What a game's settings screen stores when it saves. Every screen hands [ConfigStore.save] the
 * whole settings object, and whatever the store keeps for the game stops following the global
 * setting, so only what the player changed for the game may be kept.
 *
 * Tested against the store the app reads (SharedPreferences: `config.global` and the per-game
 * `config.game.<serial>` blobs). The game database is not loaded in a JVM test, so no database
 * entry applies here.
 */
class GameScopeSaveTest {
    private val serial = "SLUS-20946"

    @Before
    fun freshStore() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
    }

    private fun stored(): JSONObject = ConfigStore.loadOverrides(serial) ?: JSONObject()

    private fun storedKeys(): Set<String> = stored().keys().asSequence().toSet()

    private fun changeGlobal(change: (Settings) -> Settings) = ConfigStore.saveGlobal(change(ConfigStore.loadGlobal()))

    /** One change made on a game's screen that holds [screen], saved the way the screens save it. */
    private fun saveOnGameScreen(screen: Settings, change: (Settings) -> Settings) {
        ConfigStore.save(SettingsScope.Game, serial, change(screen), previous = screen)
    }

    private fun Settings.withVolume(volume: Int) = copy(audio = audio.copy(audioVolume = volume))
    private fun Settings.withBlending(level: Int) = copy(graphics = graphics.copy(accurateBlendingUnit = level))
    private fun Settings.withCheats(on: Boolean) = copy(emuCore = emuCore.copy(enableCheats = on))
    private fun Settings.withUpscale(scale: Float) = copy(output = output.copy(upscaleFloat = scale))

    // ---- a screen holding settings read before a change made elsewhere

    @Test
    fun aScreenReadBeforeAGlobalChangeDoesNotKeepTheOldValueForTheGame() {
        val screen = ConfigStore.resolveForGame(serial)
        changeGlobal { it.withBlending(3) }

        saveOnGameScreen(screen) { it.withVolume(91) }

        assertEquals(setOf("audioVolume"), storedKeys())
        assertEquals(91, stored().getInt("audioVolume"))
        assertEquals(3, ConfigStore.resolveForGame(serial).graphics.accurateBlendingUnit)
    }

    @Test
    fun aScreenReadBeforeAChangeForTheGameDoesNotWriteOverIt() {
        val screen = ConfigStore.resolveForGame(serial)
        // Changed somewhere else while the screen still holds blending 1: global, then the game's own.
        changeGlobal { it.withBlending(3) }
        saveOnGameScreen(ConfigStore.resolveForGame(serial)) { it.withBlending(4) }

        saveOnGameScreen(screen) { it.withVolume(91) }

        assertEquals(4, stored().getInt("accurateBlendingUnit"))
        assertEquals(91, stored().getInt("audioVolume"))
        assertEquals(setOf("accurateBlendingUnit", "audioVolume"), storedKeys())
    }

    @Test
    fun aSaveThatChangesNothingStoresNothing() {
        changeGlobal { it.withBlending(3).withVolume(50) }
        val screen = Settings()

        ConfigStore.save(SettingsScope.Game, serial, screen, previous = screen)

        assertTrue(storedKeys().isEmpty())
        assertEquals(3, ConfigStore.resolveForGame(serial).graphics.accurateBlendingUnit)
        assertEquals(50, ConfigStore.resolveForGame(serial).audio.audioVolume)
    }

    // ---- what the player sets is the game's own

    @Test
    fun aChangedSettingIsKeptForTheGame() {
        saveOnGameScreen(ConfigStore.resolveForGame(serial)) { it.withUpscale(3f) }

        assertEquals(setOf("upscaleFloat"), storedKeys())
        assertEquals(3f, ConfigStore.resolveForGame(serial).output.upscaleFloat, 0f)
        changeGlobal { it.withUpscale(2f) }
        assertEquals(3f, ConfigStore.resolveForGame(serial).output.upscaleFloat, 0f)
    }

    @Test
    fun aSettingPutBackAtTheGlobalValueStaysTheGames() {
        changeGlobal { it.withCheats(true) }
        saveOnGameScreen(ConfigStore.resolveForGame(serial)) { it.withCheats(false) }
        saveOnGameScreen(ConfigStore.resolveForGame(serial)) { it.withCheats(true) }

        assertTrue(stored().getBoolean("enableCheats"))
        changeGlobal { it.withCheats(false) }
        assertTrue(ConfigStore.resolveForGame(serial).emuCore.enableCheats)
    }

    @Test
    fun theGamesOtherValuesAreKeptWhenOneChanges() {
        saveOnGameScreen(ConfigStore.resolveForGame(serial)) { it.withBlending(4) }
        saveOnGameScreen(ConfigStore.resolveForGame(serial)) { it.withVolume(80) }

        assertEquals(4, stored().getInt("accurateBlendingUnit"))
        assertEquals(80, stored().getInt("audioVolume"))
    }

    @Test
    fun whatTheBlobHoldsBesideSettingsIsKept() {
        val off = JSONArray().put("SoftwareRendererFMV")
        ConfigStore.saveOverrides(serial, JSONObject().put(GameDbOverrides.OFF_KEY, off))

        saveOnGameScreen(ConfigStore.resolveForGame(serial)) { it.withVolume(91) }

        assertEquals(setOf("SoftwareRendererFMV"), GameDbOverrides.switchedOff(stored()))
        assertEquals(91, stored().getInt("audioVolume"))
    }

    // ---- a save without what the screen held before

    @Test
    fun withoutThePreviousSettingsWhatDiffersFromGlobalIsKept() {
        // The caller passes the game's settings with its one change made (the resolution step).
        ConfigStore.save(SettingsScope.Game, serial, ConfigStore.resolveForGame(serial).withUpscale(2f))

        assertEquals(setOf("upscaleFloat"), storedKeys())
        assertEquals(2f, ConfigStore.resolveForGame(serial).output.upscaleFloat, 0f)
    }

    @Test
    fun withoutThePreviousSettingsTheGamesOwnValuesStay() {
        saveOnGameScreen(ConfigStore.resolveForGame(serial)) { it.withCheats(true) }
        changeGlobal { it.withCheats(true) }

        ConfigStore.save(SettingsScope.Game, serial, ConfigStore.resolveForGame(serial).withUpscale(2f))

        assertEquals(setOf("enableCheats", "upscaleFloat"), storedKeys())
        changeGlobal { it.withCheats(false) }
        assertTrue(ConfigStore.resolveForGame(serial).emuCore.enableCheats)
    }

    // ---- the global screen

    @Test
    fun aGlobalSaveTouchesNoGame() {
        saveOnGameScreen(ConfigStore.resolveForGame(serial)) { it.withVolume(91) }

        ConfigStore.save(SettingsScope.Global, null, ConfigStore.loadGlobal().withVolume(40))

        assertEquals(40, ConfigStore.loadGlobal().audio.audioVolume)
        assertEquals(91, ConfigStore.resolveForGame(serial).audio.audioVolume)
        assertEquals(setOf("audioVolume"), storedKeys())
    }
}
