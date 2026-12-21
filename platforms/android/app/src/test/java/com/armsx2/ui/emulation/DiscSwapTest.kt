package com.armsx2.ui.emulation

import com.armsx2.config.ConfigStore
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.emulation.DiscSwap.Disc
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/**
 * Whose settings are in force after Swap Disc. The program that runs goes on when the disc is
 * changed, and the other discs of a game have serials of their own, so neither the swap nor a new
 * serial means another game.
 */
class DiscSwapTest {
    private val colossus = Disc("/roms/sotc.chd", "SCUS-97472", "Shadow of the Colossus (USA).chd", "Shadow of the Colossus")
    private val godOfWar = Disc("/roms/gow2.chd", "SCUS-97481", "God of War II (USA).chd", "God of War II")

    // File names of the USA set as they are dumped: the chooser's file name rule does not group them.
    private val snake1 = Disc("/roms/mgs3-1.chd", "SLUS-21359",
        "Metal Gear Solid 3 - Subsistence (USA) (En,Es) (Disc 1) (Subsistence Disc).chd", "Metal Gear Solid 3 - Subsistence [Disc 1 of 3]")
    private val snake2 = Disc("/roms/mgs3-2.chd", "SLUS-21243",
        "Metal Gear Solid 3 - Subsistence (USA) (En,Es) (Disc 2) (Persistence Disc).chd", "Metal Gear Solid 3 - Subsistence [Disc 2 of 3]")

    @Before
    fun freshStore() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        DiscSwap.forget()
    }

    private fun store(disc: Disc, change: (Settings) -> Settings) {
        val before = ConfigStore.resolveForGame(disc.serial)
        ConfigStore.save(SettingsScope.Game, disc.serial, change(before), previous = before)
    }

    private fun Settings.withCycleRate(rate: Int) = copy(cpu = cpu.copy(eeCycleRate = rate))
    private fun Settings.withUpscale(scale: Float) = copy(output = output.copy(upscaleFloat = scale))
    private fun Settings.withCard(name: String) = copy(system = system.copy(memoryCardSlot1Filename = name))

    /** The settings in force once [swapped]'s own program has started in place of [running]'s. */
    private fun settingsAfterStart(running: Disc, swapped: Disc): Settings {
        DiscSwap.put(running, swapped)
        return ConfigStore.resolveForGame((DiscSwap.started(swapped.serial!!) ?: running).serial)
    }

    @Test
    fun anotherGameStartedByASwapRunsWithItsOwnSettings() {
        store(colossus) { it.withCycleRate(3) }
        store(godOfWar) { it.withUpscale(2.5f) }

        val settings = settingsAfterStart(colossus, godOfWar)

        assertEquals(0, settings.cpu.eeCycleRate)
        assertEquals(2.5f, settings.output.upscaleFloat)
        assertEquals(3, settingsAfterStart(godOfWar, colossus).cpu.eeCycleRate)
        assertEquals(0, ConfigStore.loadGlobal().cpu.eeCycleRate)
    }

    @Test
    fun nothingChangesUntilTheOtherGameStarts() {
        DiscSwap.put(colossus, godOfWar)
        assertTrue(DiscSwap.otherGameInDrive)
        assertNull(DiscSwap.started("SCUS-97472"))
        assertTrue(DiscSwap.otherGameInDrive)

        DiscSwap.put(colossus, colossus)
        assertFalse(DiscSwap.otherGameInDrive)
        assertNull(DiscSwap.started("SCUS-97472"))
    }

    @Test
    fun aGameStartsOnce() {
        DiscSwap.put(colossus, godOfWar)
        assertEquals(godOfWar, DiscSwap.started("SCUS-97481"))
        assertFalse(DiscSwap.otherGameInDrive)
        assertNull(DiscSwap.started("SCUS-97481"))
    }

    @Test
    fun theNextDiscOfTheSameGameKeepsThePlayersSettingsAndCards() {
        store(snake1) { it.withCycleRate(2).withCard("snake.ps2") }

        val settings = settingsAfterStart(snake1, snake2)

        assertEquals(2, settings.cpu.eeCycleRate)
        assertEquals("snake.ps2", settings.system.memoryCardSlot1Filename)
        assertFalse(DiscSwap.otherGameInDrive)
    }

    @Test
    fun theNextDiscKeepsThePlayersCardsEvenWithASettingOfItsOwn() {
        store(snake1) { it.withCard("snake.ps2") }
        store(snake2) { it.withUpscale(3f) }

        assertEquals("snake.ps2", settingsAfterStart(snake1, snake2).system.memoryCardSlot1Filename)
    }

    private fun sameGame(a: String, b: String) = !DiscSwap.isAnotherGame(
        Disc("/a.iso", "SLUS-00001", "a.iso", a), Disc("/b.iso", "SLUS-00002", "b.iso", b))

    @Test
    fun discsOfOneGameAreToldByTheDatabasesTitles() {
        assertTrue(sameGame("Growlanser Generations [Disc 1 of 2] - Growlanser II - The Sense of Justice",
            "Growlanser Generations [Disc 2 of 2] - Growlanser III - The Dual Darkness"))
        assertTrue(sameGame("Sakura Wars - So Long, My Love [English - Disc 1]", "Sakura Wars - So Long, My Love [Japanese - Disc 2]"))
        assertTrue(sameGame("Devil May Cry 2 [Dante Disc]", "Devil May Cry 2 [Lucia Disc]"))
        assertTrue(sameGame("真・三國無双5 Special [ディスク 1]", "真・三國無双5 Special [ディスク 2]"))
    }

    @Test
    fun theDiscsOfCyGirlsAreOneGame() {
        assertTrue(sameGame("Cy Girls [Ice] [Disc 1 of 2]", "Cy Girls [Aska] [Disc 2 of 2]"))
    }

    @Test
    fun theDiscsOfTheKoreanOnimushaAreOneGame() {
        assertTrue(sameGame("신 귀무자 - 다운 오브 드림즈 [Disc 1 of 2]", "신 귀무자: 다운 오브 드림즈 [Disc 2 of 2]"))
    }

    @Test
    fun gamesThatShareABoxOrASeriesStayApart() {
        assertFalse(sameGame("キングダム ハーツ Ⅱ - ファイナル ミックス＋ [通常版] [ディスク 1]", "キングダム ハーツ Ⅱ - Re:Chain of Memories [通常版] [ディスク 2]"))
        assertFalse(sameGame("METAL GEAR SOLID 3 SNAKE EATER [PlayStation2 the Best] [ディスク 1]", "METAL GEAR SOLID 2 SOLID SNAKE [PlayStation2 the Best] [ディスク 2]"))
        assertFalse(sameGame("Final Fantasy X", "Final Fantasy X-2"))
        assertFalse(sameGame("Xenosaga Episode I - Der Wille zur Macht", "Xenosaga Episode II - Jenseits von Gut und Böse [Disc 1 of 2]"))
    }

    @Test
    fun discsOfOneGameAreToldByTheirFileNamesAndPlaylist() {
        val first = Disc("/roms/a.iso", "XXXX-00001", "Some Mod (Disc 1).iso", null)
        assertFalse(DiscSwap.isAnotherGame(first, Disc("/roms/b.iso", "SLUS-00002", "Some Mod (Disc 2).iso", "Some Game")))
        assertFalse(DiscSwap.isAnotherGame(first.copy(playlist = listOf("/roms/a.iso", "/roms/c.iso")),
            Disc("/roms/c.iso", "SLUS-00003", "c.iso", "Some Game")))
    }

    @Test
    fun aDiscTheDatabaseDoesNotKnowKeepsThePlayersSettings() {
        assertFalse(DiscSwap.isAnotherGame(colossus, Disc("/roms/mod.iso", "XXXX-00001", "mod.iso", null)))
        assertFalse(DiscSwap.isAnotherGame(colossus, Disc("/roms/homebrew.iso", "", "homebrew.iso", "")))
    }

    /** A cheat disc hands over to the game swapped in for it; the BIOS has no game at all. */
    @Test
    fun aGameStartedFromACheatDiscOrTheBiosIsItself() {
        assertTrue(DiscSwap.isAnotherGame(Disc("/roms/codebreaker.iso", "", "codebreaker.iso", null), godOfWar))
        assertTrue(DiscSwap.isAnotherGame(Disc("null", null, null, null), godOfWar))
    }
}
