// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class LegoBatmanGaugesTest {
    /** The values of the two heroes: there, picture, played, vehicle, hearts, full ones, studs, and their kind. */
    private fun frame(first: List<Int>, second: List<Int>, factor: Int = 1) = GamePanelFrame().also { v ->
        for ((i, value) in (first + second + factor).withIndex()) v.values[Field.Points.ordinal + i] = value
    }

    private fun page(v: GamePanelFrame, height: Float = 800f) = NotingPen(height).also { it.page(LegoBatmanGauges(), v) }

    private val nobody = listOf(0, -1, 0, 0, 0, 0, 0, 0)

    @Test fun theGameKeepsItsDisplayUntilThePicturesAreThere() {
        val names = listOf("digits", "bat", "ring0", "ring1", "heart", "silverheart", "stud0", "stud1", "stud2", "stud3") + (0..115).map { "hero$it" }
        val pictures = names.associateWith { Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888) }
        val gauges = LegoBatmanGauges()
        assertEquals(setOf(Item.Health), gauges.draws(Pictures(pictures)))
        for (name in names) assertEquals(name, emptySet<Item>(), gauges.draws(Pictures(pictures - name)))
    }

    @Test fun showsTheStudsOfBothOnTheirOwnSides() {
        val pen = page(frame(listOf(1, 0, 1, 0, 4, 3, 23630, 1), listOf(1, 1, 0, 0, 0, 0, 7, 2)))
        assertEquals(listOf("23,630", "7"), pen.texts.map { it.text })
        assertTrue(pen.texts[0].left < 640 && pen.texts[1].right > 640)
    }

    @Test fun whatMultipliesTheStudsIsWithThoseWhoArePlayed() {
        val played = listOf(1, 0, 1, 0, 4, 3, 5, 1)
        val other = listOf(1, 1, 0, 0, 0, 0, 7, 2)
        fun factors(v: GamePanelFrame) = page(v).texts.filter { it.text.startsWith("x") }
        assertEquals(listOf("x8"), factors(frame(played, other, 8)).map { it.text })
        assertEquals("nothing is on", 0, factors(frame(played, other)).size)
        val both = factors(frame(played, played, 3840))
        assertEquals(listOf("x3840", "x3840"), both.map { it.text })
        assertTrue("each on the side of the hearts", both[0].left > 1000 && both[1].right < 280)
    }

    @Test fun someoneWhoIsNotThereHasNoPlace() {
        val hero = listOf(1, 0, 1, 0, 4, 3, 5, 1)
        assertEquals(listOf("5"), page(frame(nobody, hero)).texts.map { it.text })
        assertEquals("no studs", emptyList<String>(), page(frame(hero.toMutableList().also { it[6] = -1 }, nobody)).texts.map { it.text })
    }

    @Test fun drawsAsManyHeartsAsHeHas() {
        val none = page(frame(listOf(1, 0, 1, 0, 0, 0, 5, 1), nobody)).shapes.size
        for (hearts in listOf(1, 4, 6, 7, 12)) {
            assertEquals(none + hearts, page(frame(listOf(1, 0, 1, 0, hearts, 1, 5, 1), nobody)).shapes.size)
        }
    }

    @Test fun everythingFitsOnThePage() {
        for (hearts in listOf(4, 5, 6, 12)) for (height in listOf(800f, 896f, 1048f)) {
            val hero = listOf(1, 0, 1, 0, hearts, hearts, 999999999, 1)
            val pen = page(frame(hero, hero, 3840), height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right })
        }
    }
}
