// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.bios

import androidx.core.content.edit
import com.armsx2.config.ConfigStore
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class GameBiosTest {
    private val game = "SLUS-20946"

    private fun storedBios() = ConfigStore.resolveForGame(game).system.biosFilename

    @Before
    fun freshStore() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
    }

    @Test
    fun aGameGetsItsOwnBiosAndGivesItUp() {
        assertTrue(saveGameBios(game, "scph39001.bin"))
        assertEquals("scph39001.bin", storedBios())
        assertTrue(saveGameBios(game, ""))
        assertEquals("", storedBios())
    }

    @Test
    fun settingsThatCannotBeReadAreLeftAloneAndReported() {
        // ConfigStore does not write over a game's settings it cannot read.
        val damaged = "{\"audioVolume\": 4"
        MainActivityRuntime.prefs.edit { putString("config.game.$game", damaged) }

        assertFalse(saveGameBios(game, "scph39001.bin"))
        assertFalse(saveGameBios(game, ""))

        assertEquals(damaged, MainActivityRuntime.prefs.getString("config.game.$game", null))
    }
}
