// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class BatmanBeginsGaugesTest {
    private val sheet = BatmanBeginsGauges.NEEDED.associateWith { Bitmap.createBitmap(128, 128, Bitmap.Config.ARGB_8888) }
    private val all = Pictures(sheet)

    private fun page(v: GamePanelFrame, height: Float = 800f) = NotingPen(height, all).also { it.page(BatmanBeginsGauges(), v) }

    private fun texts(vararg other: Pair<Int, Int>) = page(frame(*other)).texts.map { it.text }

    @Test fun theGameKeepsItsDisplayUntilThePicturesAreThere() {
        val gauges = BatmanBeginsGauges()
        assertEquals(setOf(Item.Health, Item.Foe, Item.HeroPoints, Item.Camouflage, Item.Rage), gauges.draws(all))
        assertEquals(11, sheet.size)
        for (name in sheet.keys) assertEquals(name, emptySet<Item>(), gauges.draws(Pictures(sheet - name)))
    }

    @Test fun shadesTheSegmentsAsTheGameDoes() {
        fun shades(full: Int, part: Int) = (0 until 7).map { BatmanBeginsGauges.shadeOf(it, full, part) }
        assertEquals(List(7) { 3 }, shades(7, 0))
        assertEquals(listOf(3, 3, 3, 3, 3, 2, 0), shades(5, 2))
        assertEquals(listOf(1, 0, 0, 0, 0, 0, 0), shades(0, 1))
        assertEquals(List(7) { 0 }, shades(0, 0))
    }

    @Test fun showsOnlyTheBarsThatTheGameShows() {
        assertEquals(listOf("CRANE THUG", "102", "REPUTATION"), texts())
        assertEquals(listOf("CRANE THUG", "102", "REPUTATION", "AREA FEAR"), texts(BatmanBeginsOffsets.FEAR to 0))
        assertEquals(listOf("CRANE THUG", "102", "REPUTATION", "VULNERABILITY"), texts(BatmanBeginsOffsets.WEAKNESS to 500))
    }

    @Test fun aDoorHasNoHeart() {
        assertEquals(listOf("CRANE THUG", "REPUTATION"), texts(BatmanBeginsOffsets.HEART to -1, BatmanBeginsOffsets.WEAPON to 0, BatmanBeginsOffsets.FOE_HEALTH to -1))
    }

    @Test fun hasAnEmptyCardWithoutAnEnemy() {
        assertEquals(listOf("REPUTATION"), texts(BatmanBeginsOffsets.FOE to 0))
    }

    @Test fun everythingFitsOnThePage() {
        for (height in listOf(800f, 896f, 1048f)) {
            for (v in listOf(frame(), frame(BatmanBeginsOffsets.FEAR to 1000, BatmanBeginsOffsets.WEAKNESS to 1000, BatmanBeginsOffsets.FOE_HEALTH to 1000))) {
                val pen = page(v, height)
                assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            }
        }
    }

    internal companion object {
        /** In a fight, just hit. */
        internal fun frame(vararg other: Pair<Int, Int>) = GamePanelFrame().also { v ->
            val points = Field.Points.ordinal
            val values = listOf(6, 1, 667, 1, 1, 102, 0xff00ff00.toInt(), 667, 300, -1, 2, -1)
            for ((i, value) in values.withIndex()) v.values[points + i] = value
            for ((i, letter) in "Crane Thug".withIndex()) {
                val at = points + BatmanBeginsOffsets.NAME + i / 4
                v.values[at] = v.values[at] or (letter.code shl i % 4 * 8)
            }
            for ((at, value) in other) v.values[points + at] = value
        }
    }
}

private object BatmanBeginsOffsets {
    const val FOE = 3
    const val WEAPON = 4
    const val HEART = 5
    const val FOE_HEALTH = 7
    const val FEAR = 9
    const val WEAKNESS = 11
    const val NAME = 12
}
