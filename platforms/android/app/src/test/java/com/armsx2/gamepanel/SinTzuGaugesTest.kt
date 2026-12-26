// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class SinTzuGaugesTest {
    private val nothing = listOf(-1, -1, -1)
    private val nobody = List(6) { 0 }
    private val batman = listOf(1, 0, 485, 9, 3, 0)
    private val nightwing = listOf(1, 1, 700, 100, 2, 6)

    /** Two goals with their icon, what is done and all of it; the seconds; and for each player: there, sign, health, power, number, gadget. */
    private fun page(goal: List<Int> = nothing, other: List<Int> = nothing, seconds: Int = -1, first: List<Int> = batman, second: List<Int> = nobody, height: Float = 800f) =
        NotingPen(height).also { pen ->
            pen.page(SinTzuGauges(), GamePanelFrame().also { v ->
                for ((i, value) in (goal + other + seconds + first + second).withIndex()) v.values[Field.Points.ordinal + i] = value
            })
        }

    private fun texts(pen: NotingPen) = pen.texts.map { it.text }

    @Test fun theGameKeepsItsDisplayUntilThePicturesAreThere() {
        val pictures = SinTzuGauges.NEEDED.associateWith { Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888) }
        assertEquals(27, pictures.size)
        assertEquals(setOf(Item.Health), SinTzuGauges().draws(Pictures(pictures)))
        for (name in pictures.keys) assertEquals(name, emptySet<Item>(), SinTzuGauges().draws(Pictures(pictures - name)))
    }

    @Test fun showsTheGoalsAndTheTime() {
        assertEquals(listOf("4/8", "01:07", "3"), texts(page(listOf(2, 4, 8), seconds = 67)))
        assertEquals(listOf("4/8", "11/14", "00:09", "3"), texts(page(listOf(2, 4, 8), listOf(1, 11, 14), 9)))
        assertEquals(listOf("4/8", "3"), texts(page(listOf(2, 4, 8))))
        assertEquals(listOf("00:00", "3"), texts(page(seconds = 0)))
        assertEquals(listOf("3"), texts(page()))
    }

    @Test fun thePlayersAreOnTheirOwnSides() {
        val both = page(second = nightwing)
        assertEquals(listOf("3", "2"), texts(both))
        assertTrue(both.texts[0].top < both.texts[1].top)
        assertTrue("the numbers are at the inner ends", both.texts[0].left > 640 && both.texts[1].right < 640)
        assertEquals("one player alone", listOf("2"), texts(page(first = nobody, second = nightwing)))
    }

    @Test fun nothingLeavesThePageOrMeetsAnother() {
        for (height in listOf(800f, 896f, 1048f)) for (second in listOf(nobody, listOf(1, 1, 1000, 100, 99, 6))) {
            for (other in listOf(nothing, listOf(1, 999, 999))) for (seconds in listOf(-1, 5999)) {
                val pen = page(listOf(2, 999, 999), other, seconds, listOf(1, 0, 1000, 100, 99, 0), second, height)
                assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
                val top = pen.texts.filter { '/' in it.text || ':' in it.text }.sortedBy { it.left }
                assertTrue(top.all { it.left >= pen.left && it.right <= pen.right })
                assertTrue(top.zipWithNext().all { (a, b) -> a.right < b.left })
            }
        }
    }
}
