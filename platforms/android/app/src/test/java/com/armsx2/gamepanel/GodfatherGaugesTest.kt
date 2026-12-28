// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder

class GodfatherGaugesTest {
    private val points = Field.Points.ordinal

    /** In Little Italy with a revolver in his hands. */
    private fun playing(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Shown to 3, Field.Health to 1200, Field.Capacity to 1500, Field.Healing to 1350, Field.Money to 12345, Field.Rank to 2,
            Field.Level to 5, Field.Progress to 250, Field.East to 1024 * 16, Field.North to 720 * 16, Field.Room to 0, Field.Heat to 2,
            Field.Chase to -1, Field.Held to 26, Field.Clip to 5, Field.Reserve to 80, Field.Selected to 0, Field.Words to 7, *values,
        )) v.values[field.ordinal] = value
        listOf(0, 0, 1, 4 or (1 shl 8), 0).forEachIndexed { i, value -> v.values[points + i] = value }
        v.values[points + 5] = 26 or (85 shl 8) or (3 shl 24)
        v.values[points + 13] = 44 or (3 shl 8) or (2 shl 24)
    }

    /** The lines as they come from the emulator: 120 characters each. */
    private fun texts(vararg lines: String) = FloatArray(lines.size * 30) { i ->
        val line = lines[i / 30].padEnd(120, '\u0000').toByteArray(Charsets.ISO_8859_1)
        ByteBuffer.wrap(line, i % 30 * 4, 4).order(ByteOrder.LITTLE_ENDIAN).float
    }

    private fun known(goals: List<String> = emptyList(), place: String = "", floor: String = ""): Map<String, FloatArray> = mapOf(
        "texts" to texts(place, floor, "Revolver (Lvl. 3)", "Monday, 10:45 p.m. ", "Revolver", "", "", "", "", "", "", "", "Bomb", "", "", *goals.toTypedArray()),
        "places" to floatArrayOf(0f, 0f, 0f, 0f, 1024f, 720f, Float.fromBits((69 shl 24) or (184 shl 16) or (20 shl 8) or 20), Float.fromBits(-1)),
    )

    private fun drawn(
        v: GamePanelFrame, known: Map<String, FloatArray> = known(), gauges: GodfatherGauges = GodfatherGauges(), height: Float = 896f,
    ) = NotingPen(height, Pictures(emptyMap(), known = known)).also { it.page(gauges, v) }

    @Test fun thePageHasWhatHeHas() {
        val pen = drawn(playing())
        for (text in listOf("$12,345", "5", "80", "Soldier", "Monday, 10:45 p.m.", "LITTLE ITALY", "Revolver (Lvl. 3)", "Revolver", "85", "Bomb", "3", "WEAPONS"))
            assertTrue(text, pen.has(text))
        assertFalse("nothing to do", pen.has("OBJECTIVES"))
        assertTrue(drawn(playing(Field.Selected to -1)).has("Unarmed"))
        assertTrue("no neighborhood", drawn(playing(Field.Room to -1)).has("NEW YORK"))
        assertTrue("before the texts are there", drawn(playing(), emptyMap()).has("80"))
    }

    @Test fun theBarsAreAsLongAsWhatThereIs() {
        fun bars(v: GamePanelFrame) = drawn(v).shapes.filter { it.left > 900f && it.left < 1010f && it.bottom < 300f && it.bottom - it.top in 30f..60f }.map { it.right - it.left }
        val full = bars(playing(Field.Health to 1500, Field.Healing to 1500, Field.Progress to 1000))
        val some = bars(playing())
        assertTrue("$full $some", some.any { bar -> full.any { it * .8f in bar - .1f..bar + .1f } } && some.any { bar -> full.any { it * .9f in bar - .1f..bar + .1f } })
    }

    @Test fun aMissionTakesItsGaugesAway() {
        val pen = drawn(playing(Field.Shown to 2))
        assertFalse(pen.has("Soldier"))
        assertFalse(pen.has("$12,345"))
        assertTrue("the map is in the menu at any time", pen.has("LITTLE ITALY"))
    }

    @Test fun eachFamilyHasALevel() {
        fun boxes(v: GamePanelFrame) = drawn(v).shapes.filter { it.right - it.left in 33.9f..34.1f && it.top > 600f && it.left < 790f }
        val pen = drawn(playing())
        for (name in listOf("Corleone", "Tattaglia", "Barzini", "Cuneo", "Stracci")) assertTrue(name, pen.has(name))
        assertEquals("five of each", 25, boxes(playing()).size)
        assertEquals("a level that there is not", 25, boxes(playing(Field.Points to 99)).size)
    }

    @Test fun hisRankIsAWord() {
        for ((rank, word) in listOf(0 to "Outsider", 1 to "Associate", 5 to "Don", 6 to "Don of NYC", -3 to "Outsider", 99 to "Don of NYC"))
            assertTrue(word, drawn(playing(Field.Rank to rank)).has(word))
    }

    @Test fun thereIsWhatToDoAndATapShowsTheWeapons() {
        val goals = known(listOf("+Follow him.", "-Win the fight and then go back to the one who has sent you there."))
        val gauges = GodfatherGauges()
        val pen = drawn(playing(), goals, gauges)
        assertTrue(pen.has("OBJECTIVES"))
        assertTrue(pen.has("Follow him."))
        assertFalse(pen.has("Bomb"))
        assertTrue(pen.tapOn("OBJECTIVES"))
        pen.page(gauges, playing())
        assertTrue(pen.has("Bomb"))
        assertTrue(pen.tapOn("WEAPONS"))
        pen.page(gauges, playing())
        assertTrue(pen.has("OBJECTIVES"))
    }

    @Test fun inABuildingTheGameKeepsItsSmallMap() {
        val gauges = GodfatherGauges()
        val city = Pictures(emptyMap(), hasStreets = true)
        val own = setOf(Item.Health, Item.Money, Item.Weapon, Item.Ammunition)
        gauges.sample(playing(), 1000)
        assertEquals(own + Item.Map, gauges.draws(city))
        assertEquals("before the city is there", own, gauges.draws(Pictures(emptyMap())))
        gauges.sample(playing(Field.Indoors to 1), 1100)
        assertEquals(own, gauges.draws(city))
        assertTrue(drawn(playing(Field.Indoors to 1), known(place = "A House", floor = "Floor: 2")).let { it.has("A House") && it.has("Floor: 2") })
    }

    @Test fun whatIsNearTurnsWithTheCameraAndTheCityStandsStill() {
        val gauges = GodfatherGauges()
        fun near(turned: Int, facing: Int = 70): NotingPen {
            val v = playing(Field.East to 1000 * 16, Field.North to 700 * 16, Field.Turned to turned, Field.Facing to facing)
            gauges.sample(v, 0)
            return drawn(v, gauges = gauges)
        }
        assertEquals("the place that he can go to", 1, movedAroundTheMiddle { near(it) })
        assertEquals(listOf(-30f, 40f), near(-300).turns)

        fun city(turned: Int) = NotingPen(896f, Pictures(mapOf("city" to Bitmap.createBitmap(512, 384, Bitmap.Config.ARGB_8888)), known = known())).also {
            val v = playing(Field.Turned to turned, Field.Facing to 70)
            gauges.sample(v, 0)
            it.page(gauges, v)
        }
        assertEquals("his arrow alone", listOf(70f), city(-900).turns)
        assertEquals(city(0).shapes.toString(), city(-900).shapes.toString())
        assertFalse(city(0).has("N"))
        assertTrue(city(0).tap(300f, 400f, false))
        assertTrue(city(0).has("N"))
    }

    @Test fun itsTextsAndPlacesAreLoadedAgainWhenTheyChange() {
        val gauges = GodfatherGauges()
        assertEquals("the two from memory, which come after the disc's", 6, gauges.changing)
        assertEquals(7, gauges.painted(playing()))
    }

    @Test fun linesAreCutBetweenWords() {
        val wide = { s: String -> s.length * 10f }
        assertEquals(listOf("one two", "three", "seventeen"), GodfatherGauges.wrapped("one two  three seventeen", 80f, wide))
        assertEquals(emptyList<String>(), GodfatherGauges.wrapped(" ", 80f, wide))
    }

    @Test fun nothingOutOfTheOrdinaryBreaksThePage() {
        for (height in listOf(800f, 896f, 1048f)) {
            for (value in listOf(0, -1, 1000, Int.MIN_VALUE, Int.MAX_VALUE)) {
                drawn(GamePanelFrame().also { it.values.fill(value) }, emptyMap(), height = height)
                drawn(GamePanelFrame().also { it.values.fill(value) }, known(listOf("+", "-a", "", "-" + "word ".repeat(23))), height = height)
            }
        }
        drawn(playing(), mapOf("texts" to FloatArray(7), "places" to FloatArray(6)))
    }
}
