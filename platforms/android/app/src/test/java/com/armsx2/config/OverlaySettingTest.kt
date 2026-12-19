package com.armsx2.config

import com.armsx2.OverlayRepo
import com.armsx2.runtime.MainActivityRuntime
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Before
import org.junit.Test

/**
 * The overlay artwork and its opacity are settings, global with a per-game copy as the shader
 * chain is, so an overlay picked for one game stays with that game. Tested against the store the
 * app reads, as GameScopeSaveTest is.
 */
class OverlaySettingTest {
    private val game = "SLUS-20946"
    private val other = "SLES-50330"

    @Before
    fun freshStore() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
    }

    private fun Settings.withOverlay(path: String, opacity: Int = 100) =
        copy(graphics = graphics.copy(overlayArt = path, overlayOpacity = opacity))

    /** One change on [serial]'s settings, saved the way the game's screens and the quick menu save it. */
    private fun saveForGame(serial: String, change: (Settings) -> Settings) {
        val screen = ConfigStore.resolveForGame(serial)
        ConfigStore.save(SettingsScope.Game, serial, change(screen), previous = screen)
    }

    @Test
    fun anOverlayPickedForAGameStaysWithThatGame() {
        saveForGame(game) { it.withOverlay("/data/overlays/a.png", 60) }

        assertEquals("/data/overlays/a.png", ConfigStore.resolveForGame(game).graphics.overlayArt)
        assertEquals(60, ConfigStore.resolveForGame(game).graphics.overlayOpacity)
        assertEquals("", ConfigStore.resolveForGame(other).graphics.overlayArt)
        assertEquals("", ConfigStore.loadGlobal().graphics.overlayArt)
    }

    @Test
    fun theGlobalOverlayIsForEveryGameWithoutItsOwn() {
        saveForGame(game) { it.withOverlay("/data/overlays/a.png") }
        ConfigStore.saveGlobal(ConfigStore.loadGlobal().withOverlay("/data/overlays/g.png", 80))

        assertEquals("/data/overlays/g.png", ConfigStore.resolveForGame(other).graphics.overlayArt)
        assertEquals(80, ConfigStore.resolveForGame(other).graphics.overlayOpacity)
        assertEquals("/data/overlays/a.png", ConfigStore.resolveForGame(game).graphics.overlayArt)
    }

    @Test
    fun aGameCanTurnTheGlobalOverlayOff() {
        ConfigStore.saveGlobal(ConfigStore.loadGlobal().withOverlay("/data/overlays/g.png"))
        saveForGame(game) { it.withOverlay("") }

        assertEquals("", ConfigStore.resolveForGame(game).graphics.overlayArt)
        assertEquals("/data/overlays/g.png", ConfigStore.resolveForGame(other).graphics.overlayArt)
    }

    @Test
    fun opacityReadsBackBetweenFiveAndAHundred() {
        assertEquals(5, Settings.fromJson(Settings().toJson().put("overlayOpacity", 0)).graphics.overlayOpacity)
        assertEquals(100, Settings.fromJson(Settings().toJson().put("overlayOpacity", 250)).graphics.overlayOpacity)
    }

    @Test
    fun anOverlayChosenBeforeItWasASettingBecomesTheGlobalOne() {
        MainActivityRuntime.prefs.edit()
            .putString("overlay.active", "/data/overlays/old.png")
            .putFloat("overlay.opacity", 0.4f)
            .apply()

        OverlayRepo.load()

        assertEquals("/data/overlays/old.png", ConfigStore.loadGlobal().graphics.overlayArt)
        assertEquals(40, ConfigStore.loadGlobal().graphics.overlayOpacity)
        assertFalse(MainActivityRuntime.prefs.contains("overlay.active"))
        assertFalse(MainActivityRuntime.prefs.contains("overlay.opacity"))
        // No game on screen: what is drawn is the global choice.
        assertEquals("/data/overlays/old.png", OverlayRepo.activePath.value)
    }

    @Test
    fun theOldChoiceNeverReplacesAGlobalOverlay() {
        ConfigStore.saveGlobal(ConfigStore.loadGlobal().withOverlay("/data/overlays/g.png"))
        MainActivityRuntime.prefs.edit().putString("overlay.active", "/data/overlays/old.png").apply()

        OverlayRepo.load()

        assertEquals("/data/overlays/g.png", ConfigStore.loadGlobal().graphics.overlayArt)
        assertFalse(MainActivityRuntime.prefs.contains("overlay.active"))
    }
}
