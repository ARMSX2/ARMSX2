// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.config

import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.gameWithSerial
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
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

    /** The core reads that file for every start of the disc, also one that does not know the game. */
    @Test
    fun theGamesSettingsFileDoesNotNameTheCard() {
        assertFalse("$game.ps2" in ConfigStore.resolveForGame(game).emittedKeys().values)
    }
}
