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

    @Test fun onlyMarkersOnTheMapShow() {
        fun shapes(east: Int): Int {
            val v = frame(Field.Nearby to 1)
            v.values[Field.Points.ordinal] = east shl 16
            v.values[Field.Points.ordinal + 1] = 0xd23b3b shl 8 or Marker.NEAR or Marker.PLAIN
            return NotingPen(800f).also { it.page(UltimateSpiderManGauges(), v) }.shapes.size
        }
        assertEquals("320 metres to the rim", 2, shapes(3000) - shapes(3250))
    }
}
