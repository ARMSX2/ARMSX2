// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class SpiderManGaugesTest {
    private fun frameWith(goal: String) = GamePanelFrame().also { frame ->
        goal.forEachIndexed { i, ch ->
            val at = Field.Points.ordinal + SpiderManGauges.TEXT + i / 4
            frame.values[at] = frame.values[at] or (ch.code shl i % 4 * 8)
        }
    }

    // The reader and the page have to agree on where the parts are.
    @Test fun theMarkersAreWhereTheReaderPutsThem() {
        val name = "pcsx2/GamePanels/GamePanels.h"
        val header = generateSequence(File("").absoluteFile) { it.parentFile }.map { File(it, name) }.first { it.isFile }.readText()
        fun value(of: String) = header.substringAfter("$of = ").substringBefore(';')
        assertEquals("${SpiderManGauges.MARKERS}", value("WAYMARK_COUNT"))
        assertEquals("${SpiderManGauges.DISTANCES}", value("WAYMARK_DISTANCES"))
        assertEquals("${SpiderManGauges.TEXT}", value("WAYMARK_TEXT"))
        assertEquals(SpiderManGauges.DISTANCES, SpiderManGauges.MARKERS * Marker.SIZE)
        assertEquals(SpiderManGauges.TEXT, SpiderManGauges.DISTANCES + SpiderManGauges.MARKERS)
    }

    @Test fun theGoalEndsAtItsFirstZeroOrWithTheFrame() {
        assertEquals("", SpiderManGauges.goal(GamePanelFrame()))
        assertEquals("Hello", SpiderManGauges.goal(frameWith("Hello")))
        val longest = "x".repeat((GamePanelFrame.POINT_COUNT - SpiderManGauges.TEXT) * 4)
        assertEquals(76, longest.length)
        assertEquals(longest, SpiderManGauges.goal(frameWith(longest)))
    }

    @Test fun aGoalIsBrokenBetweenWordsAndKeepsAllOfThem() {
        assertEquals(listOf("one two", "three"), SpiderManGauges.wrap("one two three", 3, 8))
        assertEquals(listOf("one"), SpiderManGauges.wrap("one", 2, 8))
        // Longer lines rather than more of them.
        assertEquals(listOf("one two", "three four"), SpiderManGauges.wrap("one two three four", 2, 4))
        assertEquals(listOf("x".repeat(76)), SpiderManGauges.wrap("x".repeat(76), 3, 26))
    }

    @Test fun anIconIsTurnedOver() {
        val pixels = IntArray(64 * 64) { it }
        SpiderManGauges().recolour("icon11", pixels)
        assertArrayEquals(IntArray(64 * 64) { (63 - it / 64) * 64 + it % 64 }, pixels)
    }

    @Test fun theIconsOfTheMarkersThatShowAreNeeded() {
        val gauges = SpiderManGauges()
        val frame = GamePanelFrame()
        listOf(11, 28 or Marker.NEAR, 11, 60).forEachIndexed { i, look -> frame.values[Field.Points.ordinal + i * Marker.SIZE + 1] = look }
        assertEquals(emptyList<String>(), gauges.needed(frame))
        frame.values[Field.Nearby.ordinal] = 3
        assertEquals(setOf("icon11", "icon28"), gauges.needed(frame).toSet())
        frame.values[Field.Nearby.ordinal] = 40
        assertEquals("no more than there can be", SpiderManGauges.MARKERS, gauges.needed(frame).size)
    }

    // ---- The map turns ----

    private val map = TurningMap(1, 317f) { SpiderManGauges() }

    /** He is 100 metres east and 200 north of the middle of the city, and there may be a goal so many decimetres from him. */
    private fun turned(tenths: Int, goal: Pair<Int, Int>? = null) = GamePanelFrame().also { v ->
        v.values[Field.East.ordinal] = 1000
        v.values[Field.North.ordinal] = 2000
        v.values[Field.Turned.ordinal] = tenths
        if (goal == null) return@also
        v.values[Field.Nearby.ordinal] = 1
        v.values[Field.Points.ordinal] = (1000 + goal.first) shl 16 or (2000 + goal.second and 0xffff)
        v.values[Field.Points.ordinal + 1] = 0xffff00 shl 8 or 11
    }

    @Test fun northGoesAroundTheMapAsItTurns() = map.northGoesAround(294f) { turned(it) }

    @Test fun theStreetsAndHisArrowTurnWithTheMap() =
        map.streetsAndArrowTurn { tenths, facing -> turned(tenths).also { it.values[Field.Facing.ordinal] = facing } }

    @Test fun aGoalIsWhereTheGamesMapHasIt() {
        fun goal(tenths: Int, east: Int, north: Int) = map.marker(turned(tenths), turned(tenths, east to north))
        // 280 units are 320 metres.
        assertWay("in the east, north up", 87.5f, 0f, goal(0, 1000, 0))
        assertWay("in the east, looking east", 0f, -87.5f, goal(-900, 1000, 0))
        assertWay("in the north, looking east", -87.5f, 0f, goal(-900, 0, 1000))
        assertWay("in the south-west, looking south", 43.75f, -87.5f, goal(1800, -500, -1000))
        assertWay("on the rim, 30 degrees above the right", 250.3f, -144.5f, goal(-300, 20000, 0))
    }

    /** The number below a goal stays upright and below it. */
    @Test fun theDistanceStandsBelowItsGoal() {
        for (tenths in listOf(0, -900, 1800)) {
            val v = turned(tenths, 1000 to 0).also { it.values[Field.Points.ordinal + SpiderManGauges.DISTANCES] = 123 }
            val pen = map.drawn(v)
            val text = pen.texts.single { it.text == "123" }
            val goal = pen.shapes.first { it.toString() !in map.drawn(turned(tenths)).shapes.map { shape -> shape.toString() } }
            assertEquals((goal.left + goal.right) / 2, (text.left + text.right) / 2, 1f)
            assertTrue(text.y > goal.bottom)
        }
    }

    @Test fun onlyTheMapZooms() {
        val gauges = SpiderManGauges()
        val frame = GamePanelFrame()
        assertTrue(gauges.tapped(frame, 300f, 300f))
        assertFalse(gauges.tapped(frame, 800f, 300f))
        frame.values[Field.Indoors.ordinal] = 1
        assertFalse(gauges.tapped(frame, 300f, 300f))
    }
}
