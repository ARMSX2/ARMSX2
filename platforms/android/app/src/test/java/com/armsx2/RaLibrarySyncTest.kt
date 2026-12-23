// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import com.armsx2.config.FakeSharedPreferences
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * The library's achievement sync when RetroAchievements does not answer in full. A game missing from the player's list
 * counts as nothing earned, so a list that is cut short must not pass for a whole one.
 */
class RaLibrarySyncTest {
    private fun page(ids: IntRange, total: Int) = ids.joinToString(",", """{"Count":${ids.count()},"Total":$total,"Results":[""", "]}") {
        """{"GameID":$it,"ConsoleID":21,"NumAwarded":${it * 10},"NumAwardedHardcore":$it}"""
    }

    /** The list as read from [pages], by the offset each one starts at. */
    private fun read(vararg pages: Pair<Int, String?>) = RaLibrary.readUserProgress { offset ->
        val known = pages.toMap()
        assertTrue("asked for offset $offset", offset in known)
        known[offset]
    }

    @Test
    fun everyPageIsRead() {
        val games = read(0 to page(1..2, 3), 2 to page(3..3, 3))
        assertEquals(mapOf(1 to (10 to 1), 2 to (20 to 2), 3 to (30 to 3)), games)
    }

    @Test
    fun aPlayerWithNothingEarnedHasAnEmptyList() {
        assertEquals(emptyMap<Int, Any>(), read(0 to """{"Count":0,"Total":0,"Results":[]}"""))
    }

    @Test
    fun aLaterPageThatFailsGivesNoList() {
        assertNull(read(0 to page(1..2, 3), 2 to null))
    }

    @Test
    fun aPageThatIsNotRetroAchievementsAnswerGivesNoList() {
        val signIn = "<html><body>Sign in to this network</body></html>"
        assertNull(read(0 to signIn))
        assertNull(read(0 to page(1..2, 3), 2 to signIn))
        assertNull(read(0 to """{"message":"Unauthenticated."}"""))
        assertNull(read(0 to null))
    }

    @Test
    fun onlyASyncThatFinishedCountsAsTodays() {
        val failed = FakeSharedPreferences()
        assertEquals("no answer", RaLibrary.finishSync(failed) { error("no answer") })
        assertEquals(emptyMap<String, Any>(), failed.all)

        val finished = FakeSharedPreferences()
        assertEquals("2 of 3 games matched", RaLibrary.finishSync(finished) { "2 of 3 games matched" })
        assertEquals(setOf("ra.lastLibrarySync"), finished.all.keys)
    }
}
