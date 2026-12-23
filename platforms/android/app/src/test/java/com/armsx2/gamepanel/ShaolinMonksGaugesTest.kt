// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ShaolinMonksGaugesTest {
    @Test fun thePageWaitsForTheNamesOfTheMoves() {
        val gauges = ShaolinMonksGauges()
        val v = GamePanelFrame()
        val none = Pictures(emptyMap())
        assertFalse("before any reading", gauges.ready(false))
        assertFalse(gauges.sample(v, 1000))
        assertFalse("not the page without them, which would jump", gauges.ready(false))
        assertEquals("until then the game shows its own", emptySet<Item>(), gauges.draws(none))
        assertTrue("as soon as they are there", gauges.ready(true))

        assertFalse(gauges.sample(v, 1000 + ShaolinMonksGauges.WAIT_MS - 1))
        assertTrue("the page does without them", gauges.sample(v, 1000 + ShaolinMonksGauges.WAIT_MS))
        assertTrue(gauges.ready(false))
        assertEquals(setOf(Item.Health, Item.Energy, Item.Rage, Item.HeroPoints), gauges.draws(none))

        gauges.reset()
        assertFalse("another start", gauges.ready(false))
    }

    @Test fun onlyTheMapGoesWithTheRoom() {
        val gauges = ShaolinMonksGauges()
        assertFalse(gauges.stays("room"))
        for (name in listOf("moves", "letters", "small", "gauges", "frames")) assertTrue(name, gauges.stays(name))
        assertEquals(2, gauges.ofScene)
        assertTrue(gauges.beside(850, 870))
    }

    @Test fun thePlayersAreUnpacked() {
        val v = GamePanelFrame()
        val second = Field.Points.ordinal + MonksFighter.SIZE
        intArrayOf(3, 0x90321, 0x801, 60, 700, 2, 8110, 67, 1, -1250, 640, 270).copyInto(v.values, second)
        val fighter = MonksFighter(v, 1)
        assertEquals("Scorpion", fighter.name)
        assertEquals(listOf(1, 2, 3, 0), List(4) { fighter.level(it) })
        assertEquals(listOf(true, false, false, true, false), List(5) { fighter.hasCombo(it) })
        assertEquals(listOf(0, 11), (0 until 12).filter { fighter.found(it) })
        assertEquals(listOf(60, 700, 2, 8110, 67, 270), listOf(fighter.energy, fighter.rage, fighter.parts, fighter.experience, fighter.bestCombo, fighter.facing))
        assertTrue(fighter.onMap)
        assertEquals(listOf(-12.5f, 6.4f), listOf(fighter.east, fighter.north))
        assertEquals("Liu Kang", MonksFighter(v, 0).name)
    }

    @Test fun anIconOfTheMapIsUnpacked() {
        val v = GamePanelFrame()
        v.values[Field.Points.ordinal + 2 * MonksFighter.SIZE + 1] = 3 shl 28 or (-6400 and 0x3fff shl 14) or 6399
        val mark = MonksMark(v, 1)
        assertEquals(3, mark.kind)
        assertEquals(listOf(-64f, 63.99f), listOf(mark.east, mark.north))
    }

    @Test fun aMoveIsReadBackFromItsNumbers() {
        val row = IntArray(MonksMove.SIZE)
        fun put(text: String, at: Int) = text.forEachIndexed { i, ch -> row[at + i / 4] = row[at + i / 4] or (ch.code shl i % 4 * 8) }
        row[0] = 2 or (MonksMove.FATALITY shl 4) or (3 shl 8) or (11 shl 12) or (10000 shl 16)
        put("Blizzard Ring", 1)
        put("\$ + | (Hold 3 sec)", 7)
        val move = MonksMove(row)
        assertEquals(listOf(2, MonksMove.FATALITY, 3, 11, 10000), listOf(move.who, move.kind, move.button, move.number, move.cost))
        assertEquals("Blizzard Ring", move.name)
        assertEquals("\$ + | (Hold 3 sec)", move.buttons)
    }

    @Test fun itTellsNoMoreThanTheGamesMenu() {
        val gauges = ShaolinMonksGauges()
        val v = GamePanelFrame()
        val fighter = Field.Points.ordinal
        v.values[fighter + 1] = 2 or (0b01000 shl 16) // two levels of the first kind, and the fourth combo
        v.values[fighter + 6] = 5000
        fun sale(kind: Int, number: Int, cost: Int): ShaolinMonksGauges.Sale {
            val row = IntArray(MonksMove.SIZE)
            row[0] = (kind shl 4) or (number shl 12) or (cost shl 16)
            return gauges.sale(MonksFighter(v, 0), MonksMove(row))
        }
        assertEquals(ShaolinMonksGauges.Sale.Has, sale(MonksMove.SPECIAL, 1, 3000))
        assertEquals("the next one", ShaolinMonksGauges.Sale.CanBuy, sale(MonksMove.SPECIAL, 2, 5000))
        assertEquals(ShaolinMonksGauges.Sale.TooDear, sale(MonksMove.SPECIAL, 2, 5001))
        assertEquals("the one after it", ShaolinMonksGauges.Sale.Later, sale(MonksMove.SPECIAL, 3, 0))
        assertEquals(ShaolinMonksGauges.Sale.Has, sale(MonksMove.COMBO, 3, 9000))
        assertEquals("in any order", ShaolinMonksGauges.Sale.CanBuy, sale(MonksMove.COMBO, 4, 5000))
        assertEquals(ShaolinMonksGauges.Sale.TooDear, sale(MonksMove.COMBO, 0, 5001))
    }

    @Test fun eachTapTurnsThePage() {
        val gauges = ShaolinMonksGauges()
        val v = GamePanelFrame()
        assertFalse("while it waits for its pictures there is nothing", gauges.tapped(v, 640f, 400f))
        gauges.sample(v, 0)
        gauges.sample(v, 5000)
        assertEquals(0, gauges.page(1))
        assertTrue(gauges.tapped(v, 640f, 400f))
        assertEquals(1, gauges.page(1))
        gauges.tapped(v, 640f, 400f)
        assertEquals("one player has two pages", 0, gauges.page(1))
        assertEquals("and two have three", 2, gauges.page(2))
    }
}
