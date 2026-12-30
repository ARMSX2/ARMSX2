// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class DirgeGaugesTest {
    private val none = Pictures(emptyMap())

    /** He has the first of his guns in hand and stands on a map. */
    private fun playing(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Health to 536, Field.Capacity to 780, Field.Magic to 34, Field.MagicCap to 100, Field.Level to 12,
            Field.Money to 300, Field.Killchains to 14, Field.Accuracy to 66, Field.Criticals to 6, Field.Scene to 2051, Field.StoryStep to 2,
            Field.BagCap to 50, Field.Bagged to 7, *values,
        )) v.values[field.ordinal] = value
        gun(v, 0, 12, 18, 83)
        gun(v, 1, 5, 6, 40)
        gun(v, 2, 0, 150, 0)
        gun(v, 3, -1, -1, -1, 5)
    }

    private fun gun(v: GamePanelFrame, index: Int, rounds: Int, holds: Int, left: Int, form: Int = 0x21) {
        v.values[Field.Points.ordinal + index * 4 + 2] = rounds shl 16 or (holds and 0xffff)
        v.values[Field.Points.ordinal + index * 4 + 3] = left shl 16 or form
    }

    private fun drawn(v: GamePanelFrame, gauges: DirgeGauges = DirgeGauges()) = NotingPen(896f).also { it.page(gauges, v) }

    @Test fun aGunComesOutOfFourNumbers() {
        val v = playing()
        val at = Field.Points.ordinal + 4
        v.values[at] = 1 or (1023 shl 10) or (3 shl 20)
        v.values[at + 1] = 4 or (5 shl 10) or (600 shl 20)
        val gun = DirgeGauges.Gun(v, 1)
        assertEquals(listOf(1, 1023, 3, 4, 5, 600), List(6) { gun.slot(it) })
        assertEquals(listOf(5, 6, 40, 1, 2), listOf(gun.rounds, gun.holds, gun.left, gun.frame, gun.barrel))
        assertEquals("5/6", gun.load)
        val turret = DirgeGauges.Gun(v, 3)
        assertEquals(listOf(-1, -1, 5, 0), listOf(turret.rounds, turret.left, turret.frame, turret.barrel))
        assertEquals("nobody counts them", "--/--", turret.load)
    }

    @Test fun allOfHisGunsAreThere() {
        for (selected in 0..3) {
            val pen = drawn(playing(Field.Selected to selected))
            for (load in listOf("12/18", "5/6", "0/150")) assertTrue("$selected: $load", pen.has(load))
            assertEquals("the one of a turret only while he has it", selected == 3, pen.has("--/--"))
        }
        assertTrue(drawn(playing()).has("83"))
        assertFalse("its rounds never end", drawn(playing(Field.Selected to 3)).has("-1"))
    }

    @Test fun withoutAGunThereIsOnlyTheMap() {
        val pen = drawn(playing(Field.Selected to -1))
        assertTrue(pen.has("536/780"))
        assertTrue(pen.has("Map"))
        for (text in listOf("12/18", "LEVEL", "GIL", "Item", "Killchains")) assertFalse(text, pen.has(text))
        assertEquals(1, pen.places.size)
    }

    @Test fun aTapOnTheBagGivesItTheRoomOfTheMap() {
        val gauges = DirgeGauges()
        val v = playing()
        val pen = drawn(v, gauges)
        assertTrue(pen.has("Map") && pen.has("12/18"))
        assertTrue(pen.tapOn("Item"))
        pen.page(gauges, v)
        assertFalse(pen.has("Map") || pen.has("12/18"))
        assertTrue("what is above and below it stays", pen.has("536/780") && pen.has("Killchains"))
        assertTrue(pen.tapOn("Item"))
        pen.page(gauges, v)
        assertTrue(pen.has("Map") && pen.has("12/18"))

        // Where there is no map the bag has its room already, and a tap does nothing.
        val without = drawn(playing(Field.Scene to 0))
        assertFalse(without.has("Map"))
        assertTrue(without.has("Item") && without.has("12/18"))
        assertTrue(without.places.isEmpty())
    }

    @Test fun theLevelOfTheMateriaIsThereWithIt() {
        assertFalse(drawn(playing()).texts.any { it.text.startsWith("Lv.") })
        for (kind in 1..6) assertTrue("$kind", drawn(playing(Field.Materia to kind, Field.MateriaLevel to 3)).has("Lv.3"))
    }

    @Test fun theChainIsThereWhileItLasts() {
        assertFalse(drawn(playing()).has("CHAIN"))
        val pen = drawn(playing(Field.Chain to 4))
        assertTrue(pen.has("CHAIN") && pen.has("4"))
    }

    @Test fun theMapAndTheGoalComeAgainForAnotherStep() {
        val gauges = DirgeGauges()
        val now = gauges.painted(playing())
        assertNotEquals(0, now)
        assertNotEquals(now, gauges.painted(playing(Field.StoryStep to 3)))
        assertNotEquals(now, gauges.painted(playing(Field.Scene to 2050)))
        assertEquals("no map", 0, gauges.painted(playing(Field.Scene to 0)))
        assertEquals(listOf("map", "goal"), listOf("map", "goal", "items", "hud").filterNot(gauges::stays))
        assertEquals(setOf(Item.Health, Item.Magic, Item.Weapon, Item.Ammunition), gauges.draws(none))
    }
}
