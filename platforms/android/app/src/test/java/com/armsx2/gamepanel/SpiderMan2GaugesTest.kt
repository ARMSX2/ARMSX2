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

    @Test fun onlyMarkersOnTheMapShow() {
        fun shapes(east: Int): Int {
            val v = frame(Field.Nearby to 1)
            v.values[Field.Points.ordinal] = east shl 16
            v.values[Field.Points.ordinal + 1] = 0xd23b3b shl 8 or Marker.NEAR or Marker.PLAIN
            return NotingPen(800f).also { it.page(SpiderMan2Gauges(), v) }.shapes.size
        }
        assertEquals("120 metres to the rim", 2, shapes(1100) - shapes(1250))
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
