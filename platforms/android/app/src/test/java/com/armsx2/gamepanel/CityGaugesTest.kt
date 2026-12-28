// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class CityGaugesTest {
    private val cities = listOf(PanelGame.LibertyCity, PanelGame.ViceCity, PanelGame.SanAndreas, PanelGame.SanAndreas3, PanelGame.LibertyStories)

    /** The player is 100 metres east and 200 north of the middle of the city. */
    private fun frame(turned: Int, vararg markers: Pair<Int, Int>) = GamePanelFrame().also { v ->
        v.values[Field.East.ordinal] = 1000
        v.values[Field.North.ordinal] = 2000
        v.values[Field.Turned.ordinal] = turned
        v.values[Field.Nearby.ordinal] = markers.size
        markers.forEachIndexed { i, (east, north) ->
            v.values[Field.Points.ordinal + 2 * i] = (1000 + east) shl 16 or (2000 + north and 0xffff)
            v.values[Field.Points.ordinal + 2 * i + 1] = 0xffff00 shl 8 or 5
        }
    }

    private fun drawn(gauges: CityGauges, v: GamePanelFrame, height: Float = 896f) = NotingPen(height).also {
        gauges.sample(v, 0)
        it.page(gauges, v)
    }

    /** The way from the middle of the map to a place on the page, to the right and down, where the map is drawn 324 units large. */
    private fun way(pen: NotingPen, x: Float, y: Float): Pair<Float, Float> {
        val rim = pen.shapes[1] // on the shadow
        val k = 317 * 2 / (rim.right - rim.left)
        return (x - (rim.left + rim.right) / 2) * k to (y - (rim.top + rim.bottom) / 2) * k
    }

    private fun assertWay(what: String, right: Float, down: Float, way: Pair<Float, Float>) {
        assertEquals("$what, to the right", right, way.first, 1f)
        assertEquals("$what, down", down, way.second, 1f)
    }

    @Test fun northGoesAroundTheMapAsItTurns() {
        for (height in listOf(896f, 1048f)) for (city in cities) {
            for ((turned, way) in mapOf(0 to (0 to -1), -900 to (-1 to 0), 900 to (1 to 0), 1800 to (0 to 1))) {
                val pen = drawn(CityGauges(city), frame(turned), height)
                val n = pen.texts.single { it.text == "N" }
                // The letter stands on a line a little below the middle of the sign.
                assertWay("$city at $turned", 294f * way.first, 294f * way.second, way(pen, (n.left + n.right) / 2, n.y - n.size * 14 / 40))
            }
        }
    }

    @Test fun aMarkerIsWhereTheRadarHasIt() {
        fun marker(turned: Int, east: Int, north: Int): Pair<Float, Float> {
            val without = drawn(CityGauges(PanelGame.ViceCity), frame(turned)).shapes.map { it.toString() }
            val pen = drawn(CityGauges(PanelGame.ViceCity), frame(turned, east to north))
            val at = pen.shapes.first { it.toString() !in without }
            return way(pen, (at.left + at.right) / 2, (at.top + at.bottom) / 2)
        }
        // 280 units are 320 metres.
        assertWay("in the east, north up", 87.5f, 0f, marker(0, 1000, 0))
        assertWay("in the north, north up", 0f, -87.5f, marker(0, 0, 1000))
        assertWay("in the east, looking east", 0f, -87.5f, marker(-900, 1000, 0))
        assertWay("in the north, looking east", -87.5f, 0f, marker(-900, 0, 1000))
        assertWay("in the south-west, looking south", 43.75f, -87.5f, marker(1800, -500, -1000))
        assertWay("on the rim, 30 degrees above the right", 250.3f, -144.5f, marker(-300, 20000, 0))
    }

    @Test fun theMapStaysAsItIsWhileTheGameDoesNotSay() {
        val gauges = CityGauges(PanelGame.SanAndreas)
        gauges.sample(frame(-900), 0)
        gauges.sample(frame(CityGauges.KEEPS_TURN), 50)
        assertEquals(-90f, gauges.turned, 0f)
        gauges.reset()
        assertEquals("after a loading screen", -90f, gauges.turned, 0f)
        gauges.sample(frame(5), 100)
        assertEquals(.5f, gauges.turned, 0f)
    }

    /** It filled the map in the end, and the games have nothing like it. */
    @Test fun theWayTakenIsNotDrawn() {
        val gauges = CityGauges(PanelGame.ViceCity)
        assertTrue("a page changes only with its reading", (0 until 50).none { gauges.sample(frame(0).also { v -> v.values[Field.East.ordinal] = 20 * it }, 50L * it) })
        assertTrue(drawn(gauges, frame(0)).texts.none { "TRAIL" in it.text || "NORTH UP" in it.text })
    }
}
