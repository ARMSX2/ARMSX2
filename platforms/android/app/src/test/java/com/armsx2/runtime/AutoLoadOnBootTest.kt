// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.config.FakeSharedPreferences
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class AutoLoadOnBootTest {
    @Before fun freshSettings() { MainActivityRuntime.prefs = FakeSharedPreferences() }

    @Test fun aGameFollowsTheSwitchForAllGames() {
        assertFalse(AutoLoadOnBoot.appliesTo("SLUS-20001"))
        AutoLoadOnBoot.setGlobal(true)
        assertTrue(AutoLoadOnBoot.appliesTo("SLUS-20001"))
        assertNull(AutoLoadOnBoot.ofGame("SLUS-20001"))
    }

    @Test fun theSwitchOfAnOlderVersionStillCounts() {
        MainActivityRuntime.prefs.edit().putBoolean("autoLoadOnBoot", true).apply()
        assertTrue(AutoLoadOnBoot.appliesTo("SLUS-20001"))
    }

    @Test fun aGamesOwnChoiceWinsEitherWayAndIsItsOwn() {
        AutoLoadOnBoot.setOfGame("SLUS-20001", true)
        assertTrue(AutoLoadOnBoot.appliesTo("SLUS-20001"))
        assertFalse(AutoLoadOnBoot.appliesTo("SLUS-20002"))
        AutoLoadOnBoot.setGlobal(true)
        AutoLoadOnBoot.setOfGame("SLUS-20001", false)
        assertFalse(AutoLoadOnBoot.appliesTo("SLUS-20001"))
        assertTrue(AutoLoadOnBoot.appliesTo("SLUS-20002"))
    }

    @Test fun aGameCanGoBackToTheSwitchForAllGames() {
        AutoLoadOnBoot.setGlobal(true)
        AutoLoadOnBoot.setOfGame("SLUS-20001", false)
        AutoLoadOnBoot.setOfGame("SLUS-20001", null)
        assertNull(AutoLoadOnBoot.ofGame("SLUS-20001"))
        assertTrue(AutoLoadOnBoot.appliesTo("SLUS-20001"))
    }

    @Test fun aGameNotIdentifiedYetWaitsOnlyWhenOneMayLoad() {
        assertFalse(AutoLoadOnBoot.mayApply())
        AutoLoadOnBoot.setOfGame("SLUS-20001", false)
        assertFalse(AutoLoadOnBoot.mayApply())
        AutoLoadOnBoot.setOfGame("SLUS-20002", true)
        assertTrue(AutoLoadOnBoot.mayApply())
        AutoLoadOnBoot.setOfGame("SLUS-20002", null)
        AutoLoadOnBoot.setGlobal(true)
        assertTrue(AutoLoadOnBoot.mayApply())
    }

    @Test fun theMenuStepsThroughEveryChoiceBothWays() {
        assertEquals(listOf(true, false, null), generateSequence(AutoLoadOnBoot.step(null, 1) to 1) { AutoLoadOnBoot.step(it.first, 1) to 1 }.take(3).map { it.first }.toList())
        assertEquals(false, AutoLoadOnBoot.step(null, -1))
    }

    @Test fun aGameWithoutAnIdentityHasNoChoiceOfItsOwn() {
        AutoLoadOnBoot.setOfGame(null, true)
        AutoLoadOnBoot.setOfGame(" ", true)
        assertEquals(false, AutoLoadOnBoot.appliesTo(null))
        assertEquals(false, AutoLoadOnBoot.appliesTo(" "))
    }
}
