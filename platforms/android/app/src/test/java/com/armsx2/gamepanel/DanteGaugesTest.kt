// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import kotlin.math.abs

class DanteGaugesTest {
    private val garden = 25 or (2 shl 8) or (10 shl 16)
    private val items = setOf(Item.Health, Item.Magic, Item.Money, Item.Style, Item.Clock, Item.Foe)

    /** The ninth mission, in a room of the garden. */
    private fun playing(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Health to 1500, Field.Capacity to 2000, Field.Magic to 500, Field.MagicCap to 720, Field.Money to 35803, Field.Held to 1,
            Field.Equipped to 3, Field.Weapons to 0b1101011, Field.TimeLeft to -1, Field.Tally to -1, Field.Scene to garden, Field.Room to 0x204,
            Field.Storey to 0, Field.East to 11000, Field.North to 4500, Field.Facing to 90, *values,
        )) v.values[field.ordinal] = value
        v.points(3, 95, 0, 151, 26, 1, 1300, 500, 0, 1 shl 31, 0, 2 shl 8 or 16)
    }

    private fun GamePanelFrame.points(vararg values: Int) = also { values.copyInto(it.values, Field.Points.ordinal) }

    /** Two rooms on his floor, one above it, and one far away of an earlier mission. */
    private val map = mapOf(
        "rooms" to floatArrayOf(
            0x204.toFloat(), 0f, 1f, 1f, 0f, 0f, 200f, 80f, 1000f, 400f, 1500f, 600f,
            0x205.toFloat(), 0f, 2f, 1f, 0f, 0f, 40f, 40f, 1500f, 400f, 1600f, 500f,
            0x205.toFloat(), 1f, 2f, 1f, 0f, 0f, 40f, 40f, 1500f, 400f, 1600f, 500f,
            0x206.toFloat(), -1f, 0f, 1f, 0f, 0f, 40f, 40f, 0f, 1300f, 100f, 1400f,
        ),
        "doors" to floatArrayOf(
            0f, 1500f, 450f, 0f, 6.25f, 0f, 0f,
            0f, 1200f, 400f, 6.25f, 0f, 3f, 0f,
            0f, 1300f, 600f, 6.25f, 0f, 1f, 33f,
            1f, 1600f, 450f, 0f, 6.25f, 0f, 0f,
        ),
    )

    /** Notes the lines too, with their colours. */
    private fun drawn(v: GamePanelFrame, known: Map<String, FloatArray> = map, gauges: DanteGauges = DanteGauges(), height: Float = 896f): NotingPen {
        for (now in listOf(1000L, 1000L + DanteGauges.WAIT_MS)) gauges.sample(v, now)
        return NotingPen(height, Pictures(emptyMap(), known = known)).also { it.page(gauges, v) }
    }

    /** The figures are drawn one by one. */
    private fun NotingPen.figures() = texts.filter { it.text.length == 1 }.joinToString("") { it.text }

    // They cross from C++ as bare numbers.
    @Test fun theEmulatorPutsItsValuesWhereThePageLooks() {
        val path = "pcsx2/GamePanels/GamePanels.h"
        val header = File(generateSequence(File("").absoluteFile) { it.parentFile }.first { File(it, path).isFile }, path).readText()
        fun value(name: String) = header.substringAfter(" $name = ").substringBefore(';').substringBefore(',')
        assertEquals(
            listOf("6", "DANTE_ITEMS", "DANTE_GOAL + 3", "2", "DANTE_LOCKS + DANTE_LOCK_WORDS", "16", "-100", "8", "16"),
            listOf(
                "DANTE_ITEMS", "DANTE_GOAL", "DANTE_LOCKS", "DANTE_LOCK_WORDS", "DANTE_KEYS", "DANTE_KEYS_MOST", "DANTE_NO_GOAL", "DANTE_STAGE_SHIFT", "DANTE_MISSION_SHIFT",
            ).map(::value),
        )
    }

    @Test fun thePageWaitsForTheGamesPictures() {
        val gauges = DanteGauges()
        val none = Pictures(emptyMap())
        val v = playing()
        assertFalse(gauges.sample(v, 1000))
        assertEquals("until then the game shows its own", emptySet<Item>(), gauges.draws(none))
        assertTrue("and the page nothing", NotingPen(896f).also { it.page(gauges, v) }.let { it.texts.isEmpty() && it.shapes.isEmpty() })
        assertEquals("they are there", items, gauges.draws(Pictures(emptyMap(), known = mapOf("bar" to FloatArray(0)))))
        assertFalse(gauges.sample(v, 1000 + DanteGauges.WAIT_MS - 1))
        assertTrue("the page does without them", gauges.sample(v, 1000 + DanteGauges.WAIT_MS))
        assertEquals(items, gauges.draws(none))
        gauges.reset()
        assertEquals(emptySet<Item>(), gauges.draws(none))
    }

    @Test fun theGamesMenuKeepsItsOwnGauges() {
        val gauges = DanteGauges()
        drawn(playing(), gauges = gauges)
        assertEquals(items, gauges.draws(Pictures(emptyMap())))
        gauges.sample(playing(Field.InMenu to 1), 9000)
        assertEquals(emptySet<Item>(), gauges.draws(Pictures(emptyMap())))
        gauges.sample(playing(), 9100)
        assertEquals(items, gauges.draws(Pictures(emptyMap())))
    }

    @Test fun theBarIsAsLongAsWhatIsLeft() {
        fun bars(v: GamePanelFrame) = drawn(v).shapes.filter { it.bottom - it.top < 25 && it.right - it.left > 100 }.map { it.right - it.left }
        fun bar(health: Int) = bars(playing(Field.Health to health))
        val full = bar(2000)
        assertEquals("the ground and the bar", 2, full.size)
        assertEquals(full[0], full[1], .01f)
        assertEquals(full[0] / 4, bar(500)[1], .01f)
        assertEquals("more than the most", full[0], bar(3000)[1], .01f)
        assertEquals("nothing is left", 1, bar(0).size)
        assertEquals("nothing at all", 1, bars(playing(Field.Capacity to 0, Field.Health to 0)).size)
    }

    @Test fun numbersAreThoseOfTheGame() {
        for (height in listOf(800f, 896f, 1049f)) {
            val pen = drawn(playing(), height = height)
            val figures = pen.figures()
            for (text in listOf("35803", "3", "95", "151", "26", "1/4")) assertTrue("$height: $text in $figures", text in figures)
            assertTrue("none of these is left", pen.texts.any { it.text == "0" })
            assertTrue(pen.has("MISSION 9") && pen.has("Garden") && pen.has("Alastor") && pen.has("Grenadegun"))
            assertTrue("what else he has", pen.has("Force Edge") && pen.has("Handgun") && pen.has("Shotgun"))
            assertFalse("what he does not have", pen.has("Ifrit") || pen.has("Needlegun"))
        }
    }

    @Test fun theMissionHasItsNumber() {
        fun name(card: Int) = drawn(playing(Field.Scene to (garden and 0xff.inv() or card))).texts.first { "MISSION" in it.text }.text
        assertEquals("MISSION 1", name(16))
        assertEquals("MISSION 5", name(20))
        assertEquals("tried again", "MISSION 5", name(21))
        assertEquals("MISSION 6", name(22))
        assertEquals("MISSION 23", name(39))
        assertEquals("MISSION 23", name(40))
        assertEquals("SECRET MISSION", name(43))
    }

    @Test fun whatIsShortComesAndGoes() {
        val none = drawn(playing())
        assertFalse(":" in none.figures() || none.has("Stylish"))
        val pen = drawn(playing(Field.TimeLeft to 9050, Field.Tally to 17, Field.Style to 5))
        assertTrue(pen.figures(), "01:30" in pen.figures() && "17" in pen.figures())
        assertTrue(pen.has("Stylish"))
        assertTrue(drawn(playing(Field.Style to 1)).has("Dull"))
        assertFalse("a word that is none", drawn(playing(Field.Style to 6)).has("Stylish"))
    }

    @Test fun aGreatFoeTakesThePlaceOfTheMission() {
        val pen = drawn(playing(Field.FoeHealth to 250, Field.FoeCapacity to 1000, Field.Foe to 11))
        assertTrue(pen.has("Nelo Angelo"))
        assertFalse(pen.has("MISSION 9"))
        val bars = pen.shapes.filter { it.bottom - it.top < 30 && it.right - it.left > 200 }.map { it.right - it.left }.takeLast(2)
        assertEquals("the ground and a quarter", 4f, bars[0] / bars[1], .001f)
        for (foe in listOf(0, 1, 99)) assertFalse(drawn(playing(Field.FoeCapacity to 1000, Field.Foe to foe)).texts.any { "Nelo" in it.text || "MISSION" in it.text })
    }

    @Test fun theMapHasTheFloorsAndATapBringsItNear() {
        val gauges = DanteGauges()
        val pen = drawn(playing(), gauges = gauges)
        assertEquals("from the top", listOf("2F", "1F", "B1"), pen.texts.filter { it.text in setOf("1F", "2F", "3F", "B1", "B2") }.sortedBy { it.y }.map { it.text })
        fun goal() = pen.shapes.filter { abs(it.right - it.left - 18f) < .01f && abs(it.bottom - it.top - 18f) < .01f }.map { (it.left + it.right) / 2 }
        val whole = goal().single()
        pen.tap(400f, 450f, held = false)
        pen.page(gauges, playing())
        val near = goal().single()
        assertTrue("$whole and $near", near > whole)
        pen.tap(400f, 450f, held = false)
        pen.page(gauges, playing())
        assertEquals(whole, goal().single(), .01f)
        assertEquals("another floor's is a ring", 0, drawn(playing().also { it.values[Field.Points.ordinal + 8] = 1 }).shapes.count { abs(it.right - it.left - 18f) < .01f })
    }

    @Test fun withoutAMapThereIsNone() {
        val pen = drawn(playing(Field.Room to -1).also { it.values[Field.Points.ordinal + 8] = -100 })
        assertTrue(pen.has("Unknown"))
        assertFalse(pen.has("1F") || pen.has("Garden"))
        assertTrue("before the map is there", drawn(playing(), emptyMap()).has("Garden"))
        assertTrue("a part of it is missing", drawn(playing(), mapOf("rooms" to map["rooms"]!!.copyOf(20), "doors" to FloatArray(3))).has("1F"))
        for ((stage, name) in listOf(1 to "Castle", 3 to "Castle", 4 to "Underworld", 5 to "Ship", 13 to "Ship", 7 to "Unknown"))
            assertTrue(name, drawn(playing(Field.Scene to (25 or (stage shl 8) or (10 shl 16))), emptyMap()).has(name))
    }

    @Test fun doorsAreLockedUntilTheirFlagIsSet() {
        val v = GamePanelFrame().points(0, 0, 0, 0, 0, 0, 0, 0, 0, 1 shl 31 or 1, 1 shl 30)
        assertEquals(listOf(0, 31, 33), (0 until 80).filter { DanteGauges.isOpen(v, it) })
    }

    @Test fun aTapOnTheArmShowsItsMoves() {
        val gauges = DanteGauges()
        val v = playing(Field.Powers to (0b1101 shl 26))
        val pen = drawn(v, gauges = gauges)
        assertFalse(pen.has("Stinger"))
        assertTrue(pen.tapOn("Alastor"))
        pen.page(gauges, v)
        assertTrue(pen.has("Stinger") && pen.has("Round Trip") && pen.has("Vortex") && pen.has("Devil Trigger"))
        assertFalse("he has not learned it", pen.has("Air Hike") || pen.has("Stinger 2") || pen.has("Air Raid"))
        assertFalse("with the other arm", pen.has("Kick 13") || pen.has("Inferno"))
        pen.tapOn("Stinger")
        pen.page(gauges, v)
        assertFalse(pen.has("Stinger"))

        pen.tapOn("Alastor")
        val all = playing(Field.Powers to 0x7fffffff, Field.Held to 2)
        pen.page(gauges, all)
        assertTrue(pen.has("Kick 13 2") && pen.has("Meteor 2") && pen.has("Rolling Blaze") && pen.has("Magma Drive"))
        assertFalse("the better one takes its place", pen.has("Kick 13") || pen.has("Meteor") || pen.has("Stinger 2"))
        gauges.reset()
        for (now in listOf(1000L, 9000L)) gauges.sample(all, now)
        pen.page(gauges, all)
        assertFalse(pen.has("Meteor 2"))
    }

    @Test fun numbersThatAreNoneDoNoHarm() {
        for (field in Field.entries) for (value in listOf(Int.MIN_VALUE, -1, 200, Int.MAX_VALUE)) {
            val v = playing(field to value)
            for (tapped in listOf(false, true)) {
                val gauges = DanteGauges()
                val pen = drawn(v, gauges = gauges)
                if (tapped) for (place in pen.places.toList()) pen.tap(place.left + 5, place.top + 5, held = false)
                pen.page(gauges, v)
            }
        }
        drawn(playing().also { it.values.fill(-7) })
        drawn(playing().also { it.values.fill(Int.MAX_VALUE) })
    }
}
