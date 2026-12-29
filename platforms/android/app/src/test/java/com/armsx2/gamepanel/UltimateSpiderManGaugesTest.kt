// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class UltimateSpiderManGaugesTest {
    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    private val portraits = UltimateSpiderManGauges.PORTRAITS.associateWith { Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888) }

    private val everybody = arrayOf(
        Field.Face to 2, Field.Health to 1000, Field.Capacity to 1000, Field.Partner to 6, Field.PartnerHealth to 1000,
        Field.PartnerCapacity to 1000, Field.Foe to 3, Field.FoeHealth to 1000, Field.FoeCapacity to 1000,
    )

    @Test fun eachPartStaysOnTheGamesScreenUntilItsPicturesAreThere() {
        val gauges = UltimateSpiderManGauges()
        val people = setOf(Item.Health, Item.Foe, Item.Party)
        assertEquals(emptySet<Item>(), gauges.draws(Pictures(emptyMap())))
        assertEquals(emptySet<Item>(), gauges.draws(Pictures(portraits - "electro")))
        assertEquals(people, gauges.draws(Pictures(portraits)))
        assertEquals(setOf(Item.Map), gauges.draws(Pictures(emptyMap(), hasStreets = true)))
        assertEquals(people + Item.Map, gauges.draws(Pictures(portraits, hasStreets = true)))
    }

    @Test fun aTapOnTheMapShowsMoreOfTheCity() {
        for (height in listOf(800f, 1048f)) {
            val gauges = UltimateSpiderManGauges()
            val pen = NotingPen(height)
            val seen = List(4) {
                pen.page(gauges, frame())
                assertTrue(pen.tapOn("N"))
                pen.texts.single { it.text.endsWith(" m") }.text
            }
            assertEquals(listOf("80 m", "240 m", "30 m", "80 m"), seen)
        }
    }

    @Test fun everybodyFitsOnThePage() {
        for (height in listOf(800f, 896f, 1048f)) for (indoors in 0..1) {
            val pen = NotingPen(height)
            pen.page(UltimateSpiderManGauges(), frame(Field.Indoors to indoors, *everybody))
            assertEquals(indoors != 0, pen.texts.isEmpty() && pen.places.isEmpty())
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
        }
    }

    @Test fun onlyThoseWithAGaugeShow() {
        fun shapes(vararg values: Pair<Field, Int>) =
            NotingPen(800f).also { it.page(UltimateSpiderManGauges(), frame(Field.Indoors to 1, *values)) }.shapes.size
        val alone = shapes(*everybody.copyOf(3).requireNoNulls())
        assertEquals(3 * alone, shapes(*everybody))
        assertEquals("three boxes fewer without health", alone - 3, shapes(Field.Face to 2, Field.Capacity to 1000))
    }

    @Test fun theMapTurnsWithTheCamera() {
        fun page(turned: Int): NotingPen {
            val v = frame(Field.East to 1000, Field.North to 2000, Field.Turned to turned, Field.Facing to 70, Field.Nearby to 1)
            v.values[Field.Points.ordinal] = 1800 shl 16 or 2300
            v.values[Field.Points.ordinal + 1] = 0xd23b3b shl 8 or Marker.PLAIN
            val gauges = UltimateSpiderManGauges()
            gauges.sample(v, 0)
            return NotingPen(896f).also { it.page(gauges, v) }
        }
        assertEquals("the city and his arrow", listOf(-30f, 40f), page(-300).turns)
        assertEquals("the two discs of the mark", 2, movedAroundTheMiddle(::page))
        val n = page(0).texts.single { it.text == "N" }
        assertEquals("on the frame", UltimateSpiderManGauges.CY - UltimateSpiderManGauges.SIDE - 4, n.y - n.size * .35f, 1f)
    }

    @Test fun markersBeyondTheEdgeWaitOnIt() {
        for (height in listOf(800f, 1048f)) {
            // The map's half width and height with room for a mark, and its middle, before it is enlarged.
            val side = UltimateSpiderManGauges.SIDE - 14
            fun mark(east: Int, north: Int): Pair<Float, Float> {
                val v = frame(Field.Nearby to 1)
                v.values[Field.Points.ordinal] = east shl 16 or (north and 0xffff)
                v.values[Field.Points.ordinal + 1] = 0xd23b3b shl 8 or Marker.PLAIN
                val pen = NotingPen(height).also { it.page(UltimateSpiderManGauges(), v) }
                val k = if (pen.high) 1.12f else 1f
                val at = pen.shapes.last { it.right - it.left in 20.5f * k..21.5f * k }
                val x = if (pen.high) 398f else UltimateSpiderManGauges.CX
                val y = if (pen.high) 392f else UltimateSpiderManGauges.CY
                return ((at.left + at.right) / 2 - x) / k to ((at.top + at.bottom) / 2 - y) / k
            }
            val high = if (height > 1000) 372f - 14 else side
            for ((mark, place) in listOf(
                mark(1000, 500) to (93.75f to -46.875f), // 320 metres to the side
                mark(3250, 0) to (side to 0f), mark(-30000, 0) to (-side to 0f), mark(0, 30000) to (0f to -high), mark(0, -30000) to (0f to high),
                mark(30000, 15000) to (side to -side / 2), mark(-10000, -20000) to (-high / 2 to high),
            )) {
                assertEquals(place.first, mark.first, .5f)
                assertEquals(place.second, mark.second, .5f)
            }
        }
    }
}
