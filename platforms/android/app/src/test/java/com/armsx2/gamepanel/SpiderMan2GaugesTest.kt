// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SpiderMan2GaugesTest {
    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    @Test fun theMapStaysOnTheGamesScreenUntilTheCityIsThere() {
        val gauges = SpiderMan2Gauges()
        assertEquals(setOf(Item.Health, Item.Energy), gauges.draws(Pictures(emptyMap())))
        assertEquals(setOf(Item.Health, Item.Energy, Item.Map), gauges.draws(Pictures(emptyMap(), hasStreets = true)))
    }

    @Test fun aTapOnTheMapShowsMoreOfTheCity() {
        for (height in listOf(800f, 1048f)) {
            val gauges = SpiderMan2Gauges()
            val pen = NotingPen(height)
            val seen = List(4) {
                pen.page(gauges, frame())
                assertTrue(pen.tapOn("N"))
                pen.texts.single { it.text.endsWith(" m") }.text
            }
            assertEquals(listOf("30 m", "90 m", "10 m", "30 m"), seen)
        }
    }

    @Test fun whereThereIsNoMapTheGaugeHasThePage() {
        for (height in listOf(800f, 896f, 1048f)) {
            val pen = NotingPen(height)
            pen.page(SpiderMan2Gauges(), frame(Field.Indoors to 1, Field.Health to 1000, Field.SlowMotion to 1000, Field.Charging to 1000))
            assertTrue(pen.texts.isEmpty() && pen.places.isEmpty())
            assertFalse(pen.shapes.isEmpty())
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
        }
    }

    /** Where a mark is on the map in drawing units from its middle, or null when it is not there. */
    private fun mark(east: Int, north: Int, near: Boolean): Pair<Float, Float>? {
        val v = frame(Field.Nearby to 1)
        fun draw() = NotingPen(800f).also { it.page(SpiderMan2Gauges(), v) }.shapes
        v.values[Field.Points.ordinal + 1] = 0xd23b3b shl 8 or Marker.PLAIN or if (near) Marker.NEAR else 0
        val without = frame().let { NotingPen(800f).also { pen -> pen.page(SpiderMan2Gauges(), it) }.shapes.size }
        v.values[Field.Points.ordinal] = east shl 16 or (north and 0xffff)
        val shapes = draw()
        if (shapes.size == without) return null
        val at = shapes.last { it.right - it.left in 20.5f..21.5f }
        return (at.left + at.right) / 2 - SpiderMan2Gauges.CX to (at.top + at.bottom) / 2 - SpiderMan2Gauges.CY
    }

    @Test fun markersBeyondTheRimWaitOnIt() {
        // 120 metres to the rim.
        val k = 28.9f / 120
        fun at(x: Float, y: Float, mark: Pair<Float, Float>?) {
            assertEquals(x, mark!!.first, .5f)
            assertEquals(y, mark.second, .5f)
        }
        at(1000 * k, 0f, mark(1000, 0, near = false))
        val rim = SpiderMan2Gauges.RIM - 12
        at(rim, 0f, mark(1250, 0, near = false))
        at(-rim, 0f, mark(-30000, 0, near = false))
        at(0f, -rim, mark(0, 30000, near = false))
        at(rim * .6f, rim * .8f, mark(6000, -8000, near = false))
    }

    // ---- The map turns ----

    private val map = TurningMap(1, SpiderMan2Gauges.RIM + 11) { SpiderMan2Gauges() }

    /** He is 100 metres east and 200 north of the middle of the city. There may be a mark so many decimetres from him. */
    private fun turned(tenths: Int, facing: Int = 0, mark: Pair<Int, Int>? = null) =
        frame(Field.East to 1000, Field.North to 2000, Field.Turned to tenths, Field.Facing to facing, Field.Nearby to if (mark == null) 0 else 1).also { v ->
            if (mark != null) v.values[Field.Points.ordinal] = (1000 + mark.first) shl 16 or (2000 + mark.second and 0xffff)
            v.values[Field.Points.ordinal + 1] = 0xd23b3b shl 8 or Marker.PLAIN
        }

    @Test fun northGoesAroundTheMapAsItTurns() = map.northGoesAround(SpiderMan2Gauges.RIM + 5) { turned(it - (SpiderMan2Gauges.NORTH * 10).toInt()) }

    @Test fun theStreetsAndHisArrowTurnWithTheMap() = map.streetsAndArrowTurn { turned, facing -> turned(turned, facing) }

    @Test fun aMarkGoesAroundHimWithTheMap() {
        val k = 28.9f / 120
        for ((degrees, way) in mapOf(0 to (800 to -300), -900 to (-300 to -800), 900 to (300 to 800))) {
            assertWay("$degrees", way.first * k, way.second * k, map.marker(turned(degrees), turned(degrees, mark = 800 to 300)))
        }
    }

    @Test fun someShowOnlyWhereTheMapHasThem() {
        assertTrue(mark(1100, 0, near = true) != null)
        assertEquals(null, mark(1250, 0, near = true))
    }

    @Test fun thePartsAreCutOutOfTheSheetAndTheBlueOneIsTinted() {
        // Each pixel says where it is.
        val sheet = IntArray(256 * 256) { 0xff000000.toInt() or it }
        for (part in SpiderMan2Gauges.Part.entries) {
            if (part == SpiderMan2Gauges.Part.Reflexes) continue
            val expected = List(part.w * part.h) { 0xff000000.toInt() or ((part.y + it / part.w) * 256 + part.x + it % part.w) }
            assertEquals(part.name, expected, part.cut(sheet, 256).toList())
        }
        val white = SpiderMan2Gauges.Part.Reflexes.cut(IntArray(256 * 256) { -1 }, 256)
        assertEquals(setOf(SpiderMan2Gauges.BLUE), white.toSet())
        assertEquals(emptyMap<String, Bitmap>(), SpiderMan2Gauges().pictures(emptyMap()))
    }
}
