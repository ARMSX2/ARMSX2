// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.bugreport.SavestateAttempt.Result
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** The autosave every so many minutes, asked every fifteen seconds whether it is due. */
class IntervalAutosaveTest {
    private val autosave = IntervalAutosave()
    private var clock = 1_000_000L

    /** Plays on until an autosave is due, and returns how long that took. */
    private fun playUntilDue(minutes: Int = 5): Long {
        val from = clock
        while (!autosave.due(clock, minutes, playing = true)) {
            clock += POLL_MS
            assertTrue("no autosave in an hour", clock - from < 3_600_000L)
        }
        return clock - from
    }

    @Test
    fun anAutosaveIsDueOncePerInterval() {
        assertEquals(300_000L, playUntilDue())
        clock += 2_000 // the write
        assertEquals(emptyList<String>(), autosave.done(Result.SAVED, clock))
        assertEquals(300_000L, playUntilDue())
    }

    @Test
    fun timeInAMenuDoesNotCount() {
        assertFalse(autosave.due(clock, 5, playing = true))
        clock += 290_000
        assertFalse(autosave.due(clock, 5, playing = false))
        clock += 290_000
        assertEquals(300_000L, playUntilDue())
    }

    @Test
    fun switchedOffItIsNeverDue() {
        assertFalse(autosave.due(clock, 0, playing = true))
        clock += 3_600_000
        assertFalse(autosave.due(clock, 0, playing = true))
    }

    @Test
    fun aFailedAutosaveIsReported() {
        playUntilDue()
        assertEquals(listOf("autosave.failed"), autosave.done(Result.FAILED, clock))
        assertEquals("and tried again an interval later", 300_000L, playUntilDue())
    }

    @Test
    fun anAutosaveRefusedForTheMemoryCardIsTriedAgainAtTheNextCheck() {
        playUntilDue()
        assertEquals(emptyList<String>(), autosave.done(Result.MEMCARD_BUSY, clock))
        clock += POLL_MS
        assertTrue(autosave.due(clock, 5, playing = true))
        assertEquals(emptyList<String>(), autosave.done(Result.SAVED, clock))
        assertEquals(300_000L, playUntilDue())
    }

    @Test
    fun aCardThatStaysBusyForAMinuteIsReportedOnce() {
        playUntilDue()
        val from = clock
        var texts = autosave.done(Result.MEMCARD_BUSY, clock)
        while (texts.isEmpty()) {
            clock += POLL_MS
            assertTrue("nothing was said", clock - from <= 60_000L && autosave.due(clock, 5, playing = true))
            texts = autosave.done(Result.MEMCARD_BUSY, clock)
        }
        assertEquals(listOf("exitsave.failed.card", "autosave.failed"), texts)
        assertEquals(60_000L, clock - from)
        assertEquals("then the interval starts anew", 300_000L, playUntilDue())
        assertEquals("and so does the minute", emptyList<String>(), autosave.done(Result.MEMCARD_BUSY, clock))
    }

    private companion object {
        const val POLL_MS = 15_000L
    }
}
