// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Locale

class SamuraiChamplooGaugesTest {
    private val sheet = SamuraiChamplooGauges.NEEDED.associateWith { Bitmap.createBitmap(80, 48, Bitmap.Config.ARGB_8888) }
    private val all = Pictures(sheet)

    private fun page(v: GamePanelFrame, height: Float = 800f) = NotingPen(height, all).also { it.page(SamuraiChamplooGauges(), v) }

    @Test fun theGameKeepsItsDisplayUntilThePicturesAreThere() {
        val gauges = SamuraiChamplooGauges()
        assertEquals(
            setOf(Item.Map, Item.Health, Item.Weapon, Item.Money, Item.Score, Item.Clock, Item.Style, Item.Energy), gauges.draws(all),
        )
        assertEquals(10, sheet.size)
        for (name in sheet.keys) assertEquals(name, emptySet<Item>(), gauges.draws(Pictures(sheet - name)))
    }

    @Test fun onlyTheMapIsLoadedAgainInAnotherArea() {
        val gauges = SamuraiChamplooGauges()
        assertEquals("the eleventh of the pictures", GamePanelNative.DISC_PART shl 11, gauges.ofScene)
        for (name in SamuraiChamplooGauges.NEEDED) assertTrue(name, gauges.stays(name))
        assertTrue(!gauges.stays("area"))
    }

    @Test fun numbersHaveTheGamesDigitsInEveryLanguage() {
        val before = Locale.getDefault()
        try {
            for (language in listOf("en-US", "ar-EG", "fa-IR")) {
                Locale.setDefault(Locale.forLanguageTag(language))
                assertEquals("000123", SamuraiChamplooGauges.padded(123, 6))
                assertEquals("07", SamuraiChamplooGauges.padded(7, 2))
            }
        } finally {
            Locale.setDefault(before)
        }
    }

    @Test fun lightsAsManyLampsAsTheGame() {
        val seen = mapOf(0 to 0, 49 to 0, 50 to 1, 805 to 8, 850 to 9, 950 to 10, 1000 to 10)
        for ((share, lamps) in seen) assertEquals("$share", lamps, SamuraiChamplooGauges.lampsLit(share))
        fun shapes(health: Int) = page(frame(SamuraiChamplooOffsets.HEALTH to health)).shapes.size
        assertEquals(30, shapes(1000) - shapes(0))
    }

    @Test fun takesAStepApart() {
        fun decode(word: Int) = SamuraiChamplooGauges.Step(SamuraiChamplooFrame(frame(13 to word)), 0)
        val step = decode(4 or (32 shl 3) or (145 shl 9) or (80 shl 18) or (1 shl 27))
        assertEquals(listOf(3, 31, 145, 80), listOf(step.button, step.before, step.right, step.down))
        assertTrue(step.now)
        val start = decode(0)
        assertEquals(listOf(-1, -1, 0, 0), listOf(start.button, start.before, start.right, start.down))
        assertTrue(!start.now)
    }

    @Test fun marksOnlyTheFoesInItsWindow() {
        fun shapes(vararg foes: Pair<Int, Int>) = page(frame().also { v ->
            v.values[Field.Nearby.ordinal] = foes.size
            for ((i, foe) in foes.withIndex()) {
                v.values[Field.Points.ordinal + SamuraiChamplooOffsets.FOES + i] = foe.first * 16 shl 16 or (foe.second * 16 and 0xffff)
            }
        }).shapes.size
        val none = shapes()
        assertEquals(none + 1, shapes(-20 to 10))
        assertEquals(none + 2, shapes(-20 to 10, 30 to -40))
        assertEquals(none, shapes(80 to 0, -80 to 0, 0 to 90, 0 to -90))
    }

    @Test fun hasNoMarksWithoutAMap() {
        val with = page(frame()).shapes.size
        assertEquals(with - 2, page(frame(SamuraiChamplooOffsets.MAP to 0)).shapes.size)
    }

    @Test fun everythingFitsOnThePage() {
        for (height in listOf(800f, 896f, 1048f)) {
            val wide = frame().also { v ->
                v.values[Field.Points.ordinal + SamuraiChamplooOffsets.STEPS] = 32
                for (i in 0 until 32) v.values[Field.Points.ordinal + SamuraiChamplooOffsets.STEP + i] = 1 or (i shl 3) or (i * 16 shl 9) or (i * 15 shl 18)
            }
            for (v in listOf(frame(), wide)) {
                val pen = page(v, height)
                assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
                assertEquals(listOf("COMBO", "MAP"), pen.texts.map { it.text })
            }
        }
    }

    internal companion object {
        /** Jin in a fight with two around him, on the second square. */
        internal fun frame(vararg other: Pair<Int, Int>) = GamePanelFrame().also { v ->
            val points = Field.Points.ordinal
            val steps = listOf(0, 1 or (1 shl 3) or (14 shl 9), 1 or (2 shl 3) or (28 shl 9) or (1 shl 27), 2 or (1 shl 3) or (13 shl 9) or (45 shl 18))
            val values = listOf(0, 850, 1000, 400, 12, 83, 52, 131, 1, 4096, 4096, 64, steps.size) + steps
            for ((i, value) in values.withIndex()) v.values[points + i] = value
            v.values[Field.Nearby.ordinal] = 2
            v.values[points + SamuraiChamplooOffsets.FOES] = 20 * 16 shl 16 or 160
            v.values[points + SamuraiChamplooOffsets.FOES + 1] = -20 * 16 shl 16 or (-160 and 0xffff)
            for ((at, value) in other) v.values[points + at] = value
        }
    }
}

private object SamuraiChamplooOffsets {
    const val HEALTH = 1
    const val MAP = 8
    const val STEPS = 12
    const val STEP = 13
    const val MOST_STEPS = 32
    const val FOES = STEP + MOST_STEPS
}
