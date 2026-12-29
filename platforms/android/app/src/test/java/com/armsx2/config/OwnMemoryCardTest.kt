// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import com.armsx2.EmuState
import com.armsx2.MemoryCardBackup
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.gameWithSerial
import com.armsx2.ui.memorycards.cardInSlot
import com.armsx2.ui.memorycards.gamesWithCard
import com.armsx2.ui.memorycards.ownCardStays
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/** The card in slot 1 for players who once turned on a memory card for each game. */
class OwnMemoryCardTest {
    private val game = "SCUS-97472"

    @Before
    fun aGameRuns() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        ConfigStore.loadGlobal() // The one-time changes to an older install's settings.
        MainActivityRuntime.cardSerial = game
        cardForEachGame(true)
    }

    @After
    fun stopped() {
        MainActivityRuntime.currentGame.value = null
        MainActivityRuntime.cardSerial = null
        MainActivityRuntime.eState.value = EmuState.STOPPED
    }

    private fun cardForEachGame(on: Boolean) =
        MainActivityRuntime.prefs.edit().putBoolean("memcard.perGame", on).apply()

    private fun Settings.withCard(name: String, enabled: Boolean = true) =
        copy(system = system.copy(memoryCardSlot1Filename = name, memoryCardSlot1Enabled = enabled))

    private fun Settings.withResolution(scale: Float) = copy(output = output.copy(upscaleFloat = scale))

    /** What the core is told about slot 1 when [settings] are sent to it. */
    private fun sent(key: String, settings: Settings = ConfigStore.resolveForGame(game)): String? {
        var value: String? = null
        Settings.emitSink = { section, name, _, v -> if (section == "MemoryCards" && name == key) value = v }
        try {
            settings.applyTo()
        } finally {
            Settings.emitSink = null
        }
        return value
    }

    private fun card(settings: Settings = ConfigStore.resolveForGame(game)) = sent("Slot1_Filename", settings)

    private fun store(scope: SettingsScope, change: (Settings) -> Settings) {
        val key = game.takeIf { scope == SettingsScope.Game }
        val before = if (key == null) ConfigStore.loadGlobal() else ConfigStore.resolveForGame(key)
        ConfigStore.save(scope, key, change(before), previous = before)
    }

    @Test
    fun aChangeOfAnotherSettingKeepsTheGamesOwnCard() {
        assertEquals("$game.ps2", card())
        store(SettingsScope.Game) { it.withResolution(2f) }
        assertEquals("$game.ps2", card())
        store(SettingsScope.Global) { it.withResolution(3f) }
        assertEquals("$game.ps2", card(ConfigStore.loadGlobal()))
    }

    @Test
    fun aCardAssignedByHandComesFirst() {
        store(SettingsScope.Global) { it.withCard("all.ps2") }
        assertEquals("all.ps2", card())
        store(SettingsScope.Game) { it.withCard("one.ps2") }
        assertEquals("one.ps2", card())
    }

    @Test
    fun theOwnCardIsInTheSlotAlsoWhenTheSharedOneWasTakenOut() {
        store(SettingsScope.Global) { it.withCard("mcd001.ps2", enabled = false) }
        assertEquals("true", sent("Slot1_Enable"))
    }

    @Test
    fun withoutTheOldSwitchNothingChanges() {
        cardForEachGame(false)
        val settings = ConfigStore.resolveForGame(game)
        assertEquals(settings, settings.withOwnCard())
    }

    @Test
    fun aStartWithoutASerialUsesTheSharedCard() {
        for (serial in listOf(null, "")) {
            MainActivityRuntime.cardSerial = serial
            assertEquals("mcd001.ps2", card())
        }
    }

    /** Another app started it, and the core named it once it ran. The shared card is in the slot and stays. */
    @Test
    fun aGameThatBecomesKnownWhileItRunsKeepsTheSharedCard() {
        MainActivityRuntime.cardSerial = null
        MainActivityRuntime.currentGame.value = gameWithSerial(game)
        assertEquals("mcd001.ps2", card())
    }

    // ---- the backup and the check for unreadable cards, before the game starts

    /** Slot 1 still has the card of the game before it, or of none. */
    @Test
    fun theCardsBackedUpAreTheOnesTheStartPutsIn() {
        for (before in listOf(null, "SLUS-20946")) {
            MainActivityRuntime.cardSerial = before
            assertEquals(listOf("$game.ps2", "mcd002.ps2"), MemoryCardBackup.cardsFor(gameWithSerial(game)))
        }
        store(SettingsScope.Game) { it.withCard("one.ps2") }
        assertEquals(listOf("one.ps2", "mcd002.ps2"), MemoryCardBackup.cardsFor(gameWithSerial(game)))
    }

    @Test
    fun theBiosStartsOnTheSharedCard() {
        assertEquals(listOf("mcd001.ps2", "mcd002.ps2"), MemoryCardBackup.cardsFor(null))
    }

    // ---- the Memory Cards screen

    @Test
    fun theScreenShowsTheGamesOwnCard() {
        MainActivityRuntime.cardSerial = null
        assertEquals("$game.ps2", cardInSlot(gameWithSerial(game), 1))
        assertEquals("mcd002.ps2", cardInSlot(gameWithSerial(game), 2))
        cardForEachGame(false)
        assertEquals("mcd001.ps2", cardInSlot(gameWithSerial(game), 1))
    }

    /** [aGameThatBecomesKnownWhileItRunsKeepsTheSharedCard], and the screen says so. */
    @Test
    fun theScreenShowsTheCardTheRunningGameStartedWith() {
        MainActivityRuntime.currentGame.value = gameWithSerial(game)
        MainActivityRuntime.eState.value = EmuState.RUNNING
        assertEquals("$game.ps2", cardInSlot(gameWithSerial(game), 1))
        MainActivityRuntime.cardSerial = null
        assertEquals("mcd001.ps2", cardInSlot(gameWithSerial(game), 1))
        assertEquals("SLUS-20946.ps2", cardInSlot(gameWithSerial("SLUS-20946"), 1))
    }

    /** Neither the factory-default card nor "Use global" takes the game's own card out, and the screen has to say so. */
    @Test
    fun aChoiceThatLeavesTheOwnCardInIsTold() {
        val chosen = gameWithSerial(game)
        assertTrue("$game.ps2" in ownCardStays(chosen, 1).orEmpty())
        assertNull(ownCardStays(chosen, 2))
        store(SettingsScope.Game) { it.withCard("one.ps2") }
        assertNull(ownCardStays(chosen, 1))
        store(SettingsScope.Game) { it.withCard("mcd001.ps2") }
        assertTrue("$game.ps2" in ownCardStays(chosen, 1).orEmpty())
        cardForEachGame(false)
        assertNull(ownCardStays(chosen, 1))
    }

    /** [theScreenShowsTheCardTheRunningGameStartedWith]: what the screen says names the card it shows. */
    @Test
    fun aRunningGameOnTheSharedCardIsNotToldOfItsOwn() {
        val running = gameWithSerial(game)
        MainActivityRuntime.currentGame.value = running
        MainActivityRuntime.eState.value = EmuState.RUNNING
        assertTrue("$game.ps2" in ownCardStays(running, 1).orEmpty())
        MainActivityRuntime.cardSerial = null
        assertNull(ownCardStays(running, 1))
        MainActivityRuntime.eState.value = EmuState.STOPPED
        assertTrue("$game.ps2" in ownCardStays(running, 1).orEmpty())
    }

    // ---- deleting a card

    @Test
    fun aGamesOwnCardIsInUse() {
        MainActivityRuntime.cardSerial = null
        assertEquals(listOf(game), gamesWithCard("$game.ps2"))
        assertEquals(listOf(game), gamesWithCard("$game.ps2".lowercase()))
        store(SettingsScope.Game) { it.withResolution(2f) }
        assertEquals(listOf(game), gamesWithCard("$game.ps2"))
    }

    @Test
    fun aCardNoGameUsesIsNot() {
        for (name in listOf("MemoryCard.ps2", "$game-2.ps2", "$game.bin", game, "one.ps2"))
            assertEquals(name, emptyList<String>(), gamesWithCard(name))
        store(SettingsScope.Game) { it.withCard("one.ps2") }
        assertEquals(emptyList<String>(), gamesWithCard("$game.ps2"))
        assertEquals(listOf(game), gamesWithCard("one.ps2"))
    }

    @Test
    fun withoutTheOldSwitchACardNamedForAGameIsNotInUse() {
        cardForEachGame(false)
        assertEquals(emptyList<String>(), gamesWithCard("$game.ps2"))
    }

    /** The core reads that file for every start of the disc, also one that does not know the game. */
    @Test
    fun theGamesSettingsFileDoesNotNameTheCard() {
        assertFalse("$game.ps2" in ConfigStore.resolveForGame(game).emittedKeys().values)
    }
}
