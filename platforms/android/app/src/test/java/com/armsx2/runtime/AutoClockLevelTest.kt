// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.EmuState
import com.armsx2.config.FakeSharedPreferences
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** Which clock level Auto is at as games start, pause and stop, and which one it remembers for a game. */
class AutoClockLevelTest {
    private val prefs = FakeSharedPreferences()
    private var serial: String? = null
    private val auto = AutoClockLevel(LIGHT, { prefs }, { serial })

    /** Starts [game] as the app does: the state changes first and the core knows the serial later. */
    private fun start(game: String, onTv: Boolean = false) {
        serial = null
        assertTrue(auto.onState(EmuState.RUNNING, onTv))
        assertEquals(if (onTv) 0 else LIGHT, auto.level)
        serial = game
        auto.learn(onTv)
    }

    private fun stop() {
        auto.onState(EmuState.STOPPED, onTv = false)
        serial = null
    }

    @Test
    fun aPauseKeepsTheLevel() {
        start("SLUS-20312")
        auto.step(5, late = false)
        assertFalse(auto.onState(EmuState.PAUSED, onTv = false))
        assertEquals(5, auto.level)
        assertFalse(auto.onState(EmuState.RUNNING, onTv = false))
        assertEquals(5, auto.level)
    }

    @Test
    fun aPauseOnATvKeepsTheLevel() {
        start("SLUS-20312", onTv = true)
        auto.stepOnTv(5)
        assertFalse(auto.onState(EmuState.PAUSED, onTv = true))
        assertFalse(auto.onState(EmuState.RUNNING, onTv = true))
        assertEquals(5, auto.level)
    }

    @Test
    fun theNextGameStartsOver() {
        start("SLUS-20312")
        auto.step(5, late = false)
        stop()
        start("SLUS-20001")
        assertEquals(LIGHT, auto.level)
        // The same when the game before was paused as it closed.
        auto.step(6, late = false)
        auto.onState(EmuState.PAUSED, onTv = false)
        stop()
        start("SLUS-20002")
        assertEquals(LIGHT, auto.level)
    }

    @Test
    fun theLevelRememberedForTheHandheldIsTakenUpOnceTheGameIsKnown() {
        start("SLUS-20312")
        auto.step(1, late = true)
        stop()
        serial = null
        auto.onState(EmuState.RUNNING, onTv = false)
        assertFalse(auto.learn(onTv = false))
        assertEquals(LIGHT, auto.level)
        serial = "SLUS-20312"
        assertTrue(auto.learn(onTv = false))
        assertEquals(1, auto.level)
        // Asked at every judge, it does not take back what Auto did since.
        auto.step(3, late = false)
        assertFalse(auto.learn(onTv = false))
        assertEquals(3, auto.level)
    }

    @Test
    fun aGameWithNothingRememberedStaysWhereItIs() {
        start("SLUS-20312")
        assertEquals(LIGHT, auto.level)
        assertEquals(-1, auto.tvLearned)
    }

    @Test
    fun onATvOnlyTheTvsLevelIsTakenUp() {
        start("SLUS-20312")
        auto.step(1, late = true)
        stop()
        start("SLUS-20312", onTv = true)
        assertEquals(0, auto.level)
        assertEquals(-1, auto.tvLearned)
        auto.stepOnTv(6)
        assertEquals("SLUS-20312", auto.rememberOnTv())
        stop()
        start("SLUS-20312", onTv = true)
        assertEquals(0, auto.level)
        assertEquals(6, auto.tvLearned)
        stop()
        start("SLUS-20312")
        assertEquals(1, auto.level)
    }

    @Test
    fun aStepDownForHeatIsNotRememberedAsFullSpeed() {
        start("SLUS-20312")
        auto.step(1, late = true)  // behind: speed back
        auto.step(2, late = true)  // too hot, and still behind
        assertEquals(2, auto.level)
        stop()
        start("SLUS-20312")
        assertEquals(1, auto.level)
    }

    @Test
    fun anotherGameWithNoStopSeenGetsItsOwnLevels() {
        start("SLUS-20312")
        auto.step(1, late = true)
        stop()
        start("SLUS-20001")
        auto.step(5, late = false)
        serial = "SLUS-20312"
        assertTrue(auto.learn(onTv = false))
        assertEquals(1, auto.level)
    }

    private companion object {
        const val LIGHT = 2
    }
}
