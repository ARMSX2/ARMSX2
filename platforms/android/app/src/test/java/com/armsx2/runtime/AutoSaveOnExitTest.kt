// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.config.FakeSharedPreferences
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class AutoSaveOnExitTest {
    @Before fun freshSettings() { MainActivityRuntime.prefs = FakeSharedPreferences() }

    @Test fun theSwitchOfAnOlderVersionStillCounts() {
        assertFalse(AutoSaveOnExit.appliesTo("SLUS-20001"))
        MainActivityRuntime.prefs.edit().putBoolean("autoSaveOnExit", true).apply()
        assertTrue(AutoSaveOnExit.appliesTo("SLUS-20001"))
        assertTrue(AutoSaveOnExit.appliesTo(null))
    }

    @Test fun aGamesOwnChoiceWinsEitherWayAndIsItsOwn() {
        AutoSaveOnExit.setOfGame("SLUS-20001", true)
        assertTrue(AutoSaveOnExit.appliesTo("SLUS-20001"))
        assertFalse(AutoSaveOnExit.appliesTo("SLUS-20002"))
        AutoSaveOnExit.setGlobal(true)
        AutoSaveOnExit.setOfGame("SLUS-20001", false)
        assertFalse(AutoSaveOnExit.appliesTo("SLUS-20001"))
        assertTrue(AutoSaveOnExit.appliesTo("SLUS-20002"))
        AutoSaveOnExit.setOfGame("SLUS-20001", null)
        assertTrue(AutoSaveOnExit.appliesTo("SLUS-20001"))
    }

    @Test fun savingAndLoadingAreChosenApart() {
        AutoSaveOnExit.setOfGame("SLUS-20001", true)
        assertEquals(null, AutoLoadOnBoot.ofGame("SLUS-20001"))
        assertFalse(AutoLoadOnBoot.mayApply())
        AutoLoadOnBoot.setGlobal(true)
        assertFalse(AutoSaveOnExit.global())
    }
}
