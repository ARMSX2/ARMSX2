// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class TrueCrimeGaugesTest {
    private val gauges = PanelGame.TrueCrime.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also {
        for ((f, v) in listOf(Field.Health to 750, Field.Capacity to 1000, Field.East to 3000, Field.North to 15000, Field.Rank to 1) + values) it.values[f.ordinal] = v
    }

    /** Without a nought of its own among the texts. */
    private val COP = arrayOf(Field.TrueCrimeGood to 5, Field.TrueCrimeBad to 6)

    private fun GamePanelFrame.put(at: Int, text: String) = also {
        for ((i, letter) in text.withIndex()) it.values[Field.Points.ordinal + at + i / 4] = it.values[Field.Points.ordinal + at + i / 4] or (letter.code shl i % 4 * 8)
    }

    private fun texts(v: GamePanelFrame): List<String> {
        val pen = NotingPen(896f, Pictures(emptyMap()))
        pen.page(gauges, v)
        return pen.texts.map { it.text }
    }

    @Test fun aTapOnEitherMapShowsWhatIsNear() {
        assertTrue(gauges.tapped(frame(), 100f, 400f))
        assertTrue("and back", gauges.tapped(frame(), 500f, 400f))
        assertFalse("on his values", gauges.tapped(frame(), 1000f, 400f))
    }

    @Test fun theGameKeepsItsSmallMapWithoutThePanels() {
        val drawn = gauges.draws(Pictures(emptyMap()))
        assertEquals(setOf(Item.Weapon, Item.Health, Item.Money, Item.Stamina, Item.Rank, Item.Energy), drawn)
    }

    @Test fun itWritesTheMoneyAsTheGameDoes() {
        assertTrue("$179,149" in texts(frame(Field.Money to 179149)))
        assertTrue("$0" in texts(frame()))
        assertTrue("-$1,250" in texts(frame(Field.Money to -1250)))
    }

    @Test fun itHasTheRoundsOfBothHands() {
        val both = texts(frame(*COP, Field.Held to 8, Field.Clip to 9, Field.Magazine to 15, Field.TrueCrimeLeft to 8, Field.TrueCrimeLeftClip to 14, Field.TrueCrimeLeftRoom to 15))
        assertTrue("$both", "9" in both && "14" in both)
        val left = texts(frame(*COP, Field.TrueCrimeLeft to 8, Field.TrueCrimeLeftClip to 14, Field.TrueCrimeLeftRoom to 15))
        assertTrue("$left", "14" in left && "0" !in left)
        assertFalse("without any that takes rounds", "0" in texts(frame(*COP, Field.Held to 8)))
        assertFalse("with nothing drawn", "9" in texts(frame(*COP, Field.Clip to 9, Field.Magazine to 15)))
    }

    @Test fun itHasTheTaskAndTheWeaponsName() {
        val v = frame(Field.Held to 8, Field.Clip to 9, Field.Magazine to 10).put(TrueCrimeGauges.WEAPON, ".38 Auto")
        assertTrue(texts(v).let { ".38 Auto" in it && "OBJECTIVE" !in it })
        v.put(TrueCrimeGauges.TASK, "FOLLOW THE SUSPECT TO THE HIDEOUT")
        val now = texts(v)
        assertTrue("$now", "OBJECTIVE" in now && now.joinToString(" ").contains("FOLLOW THE SUSPECT TO THE HIDEOUT"))
    }

    @Test fun itHasThePointsOfAGoodAndABadCop() {
        val now = texts(frame(Field.TrueCrimeGood to 3105, Field.TrueCrimeBad to 1560))
        assertTrue("$now", "3105" in now && "1560" in now && "Good Cop" in now)
        texts(frame()) // no points at all, as at the start
    }

    @Test fun heFadesAsInTheGame() {
        assertEquals(0xff707070.toInt(), TrueCrimeGauges.healthColor(1f))
        assertEquals(0xff707070.toInt(), TrueCrimeGauges.strengthColor(1f))
        assertEquals(0xff870a0a.toInt(), TrueCrimeGauges.healthColor(0f))
        assertEquals(0xff2828d2.toInt(), TrueCrimeGauges.strengthColor(0f))
    }

    @Test fun thePartsOfPointsDoNotMeet() {
        assertTrue(TrueCrimeGauges.WEAPON + TrueCrimeGauges.WEAPON_SIZE <= GamePanelFrame.POINT_COUNT)
        assertEquals(19 * 5, TrueCrimeGauges.PRINTED.length)
        assertEquals(' ', TrueCrimeGauges.PRINTED.first())
        assertEquals('~', TrueCrimeGauges.PRINTED.last())
    }
}
