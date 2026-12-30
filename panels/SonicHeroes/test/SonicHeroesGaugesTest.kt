// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class SonicHeroesGaugesTest {
    private val sheet = SonicHeroesGauges.NEEDED.associateWith { Bitmap.createBitmap(128, 128, Bitmap.Config.ARGB_8888) }
    private val all = Pictures(sheet)

    private fun page(v: GamePanelFrame, height: Float = 800f) = NotingPen(height, all).also { it.page(SonicHeroesGauges(), v) }

    @Test fun theGameKeepsItsDisplayUntilThePicturesAreThere() {
        val gauges = SonicHeroesGauges()
        assertEquals(setOf(Item.Score, Item.Clock, Item.Money, Item.Energy, Item.Party), gauges.draws(all))
        assertEquals(18, sheet.size)
        for (name in sheet.keys) assertEquals(name, emptySet<Item>(), gauges.draws(Pictures(sheet - name)))
    }

    @Test fun writesTheTimeAsTheGameDoes() {
        assertEquals("00:11:29", SonicHeroesGauges.timeOf(1129))
        assertEquals("99:59:99", SonicHeroesGauges.timeOf(99 * 6000 + 5999))
    }

    /** The bar above the page shows the part of the ground that comes next there. */
    @Test fun theGroundGoesOnFromTheBarToThePage() {
        val whole = SonicHeroesGauges.teeth(-190f, 924f)
        assertTrue(whole.first().first <= -190f && whole.last().first >= 924f)
        for ((top, bottom) in listOf(0f to 800f, -48f to 848f, -124f to 924f, -112f to -48f, -190f to -124f)) {
            val part = SonicHeroesGauges.teeth(top, bottom)
            assertTrue(part.first().first <= top && part.last().first >= bottom)
            assertEquals("$top to $bottom", emptyList<Pair<Float, Boolean>>(), part - whole.toSet())
        }
        assertTrue("a tip after each notch", whole.zipWithNext().all { (a, b) -> a.second != b.second && b.first - a.first == 64f })
    }

    @Test fun hasTheHeroesWhereTheirButtonsAre() {
        // Speed, power and flight in the lead.
        assertEquals(listOf(2, 0, 1), (0..2).map { SonicHeroesGauges.nextOf(it) })
        assertEquals(listOf(1, 2, 0), (0..2).map { SonicHeroesGauges.previousOf(it) })
    }

    @Test fun theRingOfTheFlightEmptiesAsInTheGame() {
        assertEquals(listOf(-15f, 47f, 58.5f, 155f), listOf(0, 500, 550, 1000).map { SonicHeroesGauges.endOf(it) })
        val ends = (0..1000).map { SonicHeroesGauges.endOf(it) }
        assertEquals(ends.sorted(), ends)
    }

    @Test fun everythingFitsOnThePage() {
        for (height in listOf(800f, 896f, 1048f)) {
            for (blast in 0..2) for (share in listOf(0, 1000)) {
                val v = frame(SonicHeroesOffsets.BLAST to blast, SonicHeroesOffsets.CHARGE to share, SonicHeroesOffsets.FLIGHT to share, SonicHeroesOffsets.LEADER to blast)
                val pen = page(v, height)
                assertEquals(listOf("SCORE", "TIME", "RINGS"), pen.texts.map { it.text })
                assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            }
        }
    }

    internal companion object {
        /** In flight, with the gauge half full. */
        internal fun frame(vararg other: Pair<Int, Int>) = GamePanelFrame().also { v ->
            val points = Field.Points.ordinal
            for ((i, value) in listOf(12340, 1129, 57, 0, 550, 2, 3, 1, 2, 0, 870).withIndex()) v.values[points + i] = value
            for ((at, value) in other) v.values[points + at] = value
        }
    }
}

private object SonicHeroesOffsets {
    const val BLAST = 3
    const val CHARGE = 4
    const val LEADER = 5
    const val FLIGHT = 10
}
