// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CombatGaugesTest {
    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Health to 1000, Field.Capacity to 1000, Field.Kit to 1, Field.Played to 137, Field.Score to 12500, Field.Radar to 180, Field.East to 2000,
            Field.North to 2000, Field.Held to -1, Field.Weapons to 3, Field.Selected to 1, *values,
        )) v.values[field.ordinal] = value
        for ((i, weapon) in listOf(weapon(3, 30, 150), weapon(4, 7, 14), weapon(5, 3, 0x3fff)).withIndex()) v.values[Field.Points.ordinal + i] = weapon
    }

    private fun weapon(picture: Int, loaded: Int, spare: Int) = picture or (loaded shl 6) or (spare shl 16)

    /** Numbers as the emulator's side sends them, a row for each record. */
    private fun numbers(rows: List<List<Int>>) = rows.flatten().map { Float.fromBits(it) }.toFloatArray()

    private fun lines(vararg texts: String) = numbers(texts.map { text -> List(16) { i -> (0 until 4).sumOf { (text.getOrNull(i * 4 + it)?.code ?: 0) shl it * 8 } } })

    private fun pictures(vararg goals: String) = Pictures(
        emptyMap(), known = mapOf(
            "map" to FloatArray(0), "lines" to lines("CORPORAL", "SOMEBODY", *goals),
            "ground" to numbers(listOf(listOf(10f, 20f, 200f, 220f).map { it.toRawBits() })),
        ),
    )

    private fun drawn(v: GamePanelFrame, pictures: Pictures, gauges: CombatGauges = CombatGauges()) = NotingPen(896f, pictures).also { it.page(gauges, v) }

    @Test fun onFootItHasTheWeapons() {
        val pen = drawn(frame(), pictures("Reach the bridge"))
        for (text in listOf("CORPORAL", "SOMEBODY", "02:17", "012500", "7", "14", "30|150", "3", "Reach the bridge")) assertTrue(text, pen.has(text))
        assertFalse(pen.has("184"))
    }

    @Test fun inAVehicleItHasThatOnesWeapon() {
        val pen = drawn(frame(Field.Vehicle to 5, Field.Condition to 500, Field.Held to 8, Field.Clip to 184), pictures())
        assertTrue(pen.has("184"))
        assertFalse("his own are away", pen.has("30|150"))
        assertFalse("a seat without one", drawn(frame(Field.Vehicle to 5, Field.Clip to 184), pictures()).has("184"))
    }

    @Test fun atAFixedGunItHasThatOnesRounds() {
        val pen = drawn(frame(Field.Held to 28, Field.Clip to 1500, Field.Weapons to 0, Field.Selected to -1), pictures())
        assertTrue(pen.has("1500"))
        assertFalse("his own are away", pen.has("30|150"))
    }

    @Test fun whatIsCountedDownStandsAboveTheClock() {
        val pen = drawn(frame(Field.TimeLeft to 6150), pictures())
        assertTrue(pen.has("01:01") && pen.has("02:17"))
    }

    @Test fun thePointsCountMoreThanOnce() {
        assertTrue(drawn(frame(Field.Factor to 3), pictures()).has("x3"))
        assertFalse(drawn(frame(), pictures()).has("x0"))
    }

    @Test fun aTapListsAllGoals() {
        val names = List(7) { "Goal $it" }
        val pictures = pictures(*names.toTypedArray())
        val gauges = CombatGauges()
        val v = frame(Field.PrimaryDone to 0b0000011)
        val pen = drawn(v, pictures, gauges)
        assertFalse("what is done can wait", pen.has("Goal 0") || pen.has("Goal 1"))
        assertTrue(pen.has("Goal 2") && pen.has("2/7"))
        assertTrue(pen.tapOn("Goal 2"))
        val list = drawn(v, pictures, gauges)
        for (name in names) assertTrue(name, list.has(name))
        assertTrue(list.tapOn("Goal 6"))
        assertFalse(drawn(v, pictures, gauges).has("Goal 6"))
        assertTrue("a few need no list", drawn(v, pictures("Goal 0"), gauges).places.size == 1)
    }

    @Test fun aTapOnTheMapShowsTheRadar() {
        val gauges = CombatGauges()
        val v = frame()
        val pen = drawn(v, pictures(), gauges)
        val map = pen.places.single()
        assertTrue(pen.tap(map.left + 50f, map.top + 50f, false))
        val radar = drawn(v, pictures(), gauges)
        assertTrue("larger than on the map", radar.shapes.size > 5 && radar.places.size == 1)
        assertTrue("without a map there is only the radar", drawn(v, Pictures(emptyMap())).places.isEmpty())
        assertTrue("the game has none now", drawn(frame(Field.Radar to 0), pictures()).places.isEmpty())
    }

    @Test fun theGameKeepsItsRadarUntilTheMapIsThere() {
        val gauges = CombatGauges()
        assertFalse(Item.Map in gauges.draws(Pictures(emptyMap())))
        assertTrue(Item.Map in gauges.draws(pictures()))
        assertTrue(Item.Clock in gauges.draws(Pictures(emptyMap())))
    }

    @Test fun theTextsComeAgainWithOtherGoals() {
        val gauges = CombatGauges()
        assertEquals(4, gauges.changing)
        assertEquals(77, gauges.painted(frame(Field.Goals to 77)))
    }
}
