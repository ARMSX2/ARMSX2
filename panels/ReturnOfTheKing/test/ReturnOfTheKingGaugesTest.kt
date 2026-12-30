// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ReturnOfTheKingGaugesTest {
    private fun page(vararg values: Int, height: Float = 800f) = NotingPen(height).also { pen ->
        pen.page(ReturnOfTheKingGauges(), GamePanelFrame().also { v ->
            for ((i, value) in values.withIndex()) v.values[Field.Points.ordinal + i] = value
        })
    }

    private fun texts(pen: NotingPen) = pen.texts.map { it.text }

    @Test fun theGameKeepsItsDisplayUntilThePicturesAreThere() {
        val pictures = ReturnOfTheKingGauges.NEEDED.associateWith { Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888) }
        assertEquals(24, pictures.size)
        assertEquals(setOf(Item.Health), ReturnOfTheKingGauges().draws(Pictures(pictures)))
        for (name in pictures.keys) assertEquals(name, emptySet<Item>(), ReturnOfTheKingGauges().draws(Pictures(pictures - name)))
    }

    @Test fun showsTheNumbersThereAre() {
        assertEquals(listOf("3775/10000", "30"), texts(page(1, 1, 571, 0, 111, 30, 3775, 10000)))
        assertEquals("nothing to shoot", listOf("360/1000"), texts(page(0, 0, 1000, 563, 360, -1, 360, 1000)))
        assertEquals("no points", listOf("0"), texts(page(0, 0, 1000, 563, 360, 0, -1, -1)))
    }

    @Test fun nothingLeavesThePage() {
        for (height in listOf(800f, 896f, 1048f)) {
            for (hero in 0..8) {
                val pen = page(hero, hero, 1000, 1000, 1000, 999, 9999999, 9999999, height = height)
                assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
                assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            }
        }
    }
}
