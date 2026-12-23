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

    @Test fun onlyTheMapZooms() {
        val gauges = SpiderManGauges()
        val frame = GamePanelFrame()
        assertTrue(gauges.tap(frame, 300f, 300f, false))
        assertFalse(gauges.tap(frame, 800f, 300f, false))
        frame.values[Field.Indoors.ordinal] = 1
        assertFalse(gauges.tap(frame, 300f, 300f, false))
    }
}
