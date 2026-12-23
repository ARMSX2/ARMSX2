// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DevilMayCryGaugesTest {
    private val none = Pictures(emptyMap())

    @Test fun thePageWaitsForTheGamesPictures() {
        val gauges = DevilMayCryGauges()
        val v = GamePanelFrame()
        assertTrue("before any reading", gauges.empty(none))
        assertFalse(gauges.sample(v, 1000))
        assertTrue(gauges.empty(none))
        assertEquals("until then the game shows its own", emptySet<Item>(), gauges.draws(none))

        assertFalse(gauges.sample(v, 1000 + DevilMayCryGauges.WAIT_MS - 1))
        assertTrue("the page does without them", gauges.sample(v, 1000 + DevilMayCryGauges.WAIT_MS))
        assertFalse(gauges.empty(none))
        assertEquals(setOf(Item.Health, Item.Magic, Item.Style, Item.Money), gauges.draws(none))

        gauges.reset()
        assertTrue("another mission", gauges.empty(none))
    }

    /** The frame as the reader leaves it: the moves after the weapons and the things he can use. */
    private fun frame(moves: List<Int>, ofStyle: List<Int>) = GamePanelFrame().apply {
        values[Field.Moves.ordinal] = moves.size
        values[Field.StyleMoves.ordinal] = ofStyle.size
        (moves + ofStyle).forEachIndexed { i, move -> values[Field.Points.ordinal + DevilMove.FIRST + i] = move }
    }

    @Test fun movesHaveANameAndButtons() {
        val moves = DevilMove.all(frame(listOf(20162 or (22 shl 16) or (2 shl 24), 20209), listOf(20311)))
        assertEquals(listOf(20162, 20209, 20311), moves.map { it.number })
        assertEquals(22, moves[0].sheet)
        assertEquals(2, moves[0].cell)
        assertEquals("Rebellion Combo I", moves[0].name)
        assertEquals("TTT", moves[0].input)
        assertEquals("T-T-mT", moves[1].input)
        assertEquals("DO", moves[2].input)
        assertEquals("one that the page does not know", "", DevilMove(20999).name)
    }

    @Test fun aBetterVersionTakesThePlaceOfAMove() {
        val stinger = DevilMove(20165)
        val better = DevilMove(20166)
        assertTrue(better.replaces(stinger))
        assertFalse(stinger.replaces(better))
        assertFalse(better.replaces(better))
        assertFalse(DevilMove(20162).replaces(stinger))
        // One of the three levels of the same move is left.
        val streams = listOf(20205, 20206, 20207).map(::DevilMove)
        assertEquals(listOf(20207), streams.filter { move -> streams.none { it.replaces(move) } }.map { it.number })
        // Revolver and Straight have them too.
        assertTrue(DevilMove(20185).replaces(DevilMove(20184)))
        assertTrue(DevilMove(20245).replaces(DevilMove(20244)))
    }

    @Test fun buttonsAreTheOnesThePlayerChose() {
        val v = GamePanelFrame()
        v.values[Field.Controls.ordinal] = 0x10237654
        assertEquals(listOf(4, 5, 6, 7, 3, 2, 0, 1), DevilControl.entries.map { it.bit(v) })
        v.values[Field.Controls.ordinal] = 0xF0237654.toInt()
        assertEquals(15, DevilControl.OtherMelee.bit(v))
    }

    @Test fun weaponsSayWhetherTheyAreInHand() {
        val v = GamePanelFrame()
        intArrayOf(1 shl 16, -1, 6 or (2 shl 8) or (1 shl 16), 9).forEachIndexed { i, bits -> v.values[Field.Points.ordinal + i] = bits }
        val arms = List(DevilArm.COUNT) { DevilArm(v, it) }
        assertEquals(listOf(0, -1, 6, 9), arms.map { it.number })
        assertEquals(listOf(true, false, true, false), arms.map { it.inHand })
        assertEquals(listOf(0, 0, 2, 0), arms.map { it.level })
    }
}
