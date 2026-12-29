// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class CrashTwinsanityGaugesTest {
    /** Wumpa fruit, lives, who is played, the title, crystals, gems, and percent. */
    private fun page(vararg values: Int, height: Float = 800f) = NotingPen(height).also { pen ->
        pen.page(CrashTwinsanityGauges(), GamePanelFrame().also { v ->
            for ((i, value) in values.withIndex()) v.values[Field.Points.ordinal + i] = value
        })
    }

    @Test fun theGameKeepsItsCountersUntilThePicturesAreThere() {
        val names = listOf("digits", "wumpa", "crystal", "nogem") + (0..5).map { "gem$it" } + (0..5).map { "head$it" } + (0..16).map { "title$it" }
        val pictures = names.associateWith { Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888) }
        val gauges = CrashTwinsanityGauges()
        assertEquals(setOf(Item.Score), gauges.draws(Pictures(pictures)))
        for (name in names) assertEquals(name, emptySet<Item>(), gauges.draws(Pictures(pictures - name)))
    }

    @Test fun showsEveryNumber() {
        assertEquals(setOf("87", "24", "4", "41%"), page(87, 24, 1, 13, 4, 43, 41).texts.map { it.text }.toSet())
    }

    @Test fun whereTheGameHasNoCountersThePageHasNoneEither() {
        assertEquals(setOf("4", "41%"), page(-1, -1, 1, 13, 4, 43, 41).texts.map { it.text }.toSet())
    }

    @Test fun theGemsGoByTheOrderOfTheGamesMenu() {
        assertEquals(listOf(5, 4, 3, 2, 1, 0), CrashTwinsanityGauges.GEM_ORDER)
    }

    @Test fun everythingFitsOnThePage() {
        for (height in listOf(800f, 896f, 1048f)) {
            val pen = page(100, 126, 6, 16, 16, 63, 100, height = height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right })
        }
    }
}
