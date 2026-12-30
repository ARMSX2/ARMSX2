// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ApeEscape2GaugesTest {
    private fun pictures(names: List<String>) = Pictures(names.associateWith { Bitmap.createBitmap(512, 256, Bitmap.Config.ARGB_8888) })

    /** Without the game's pictures, the page has letters and shapes that are noted. */
    private fun page(v: GamePanelFrame, height: Float = 800f, names: List<String> = emptyList()) =
        NotingPen(height, pictures(names)).also { it.page(ApeEscape2Gauges(), v) }

    private fun texts(v: GamePanelFrame) = page(v).texts.map { it.text }

    @Test fun theGameKeepsWhatHasNoPictures() {
        fun drawn(names: List<String>) = ApeEscape2Gauges().draws(pictures(names))
        val all = setOf(Item.Health, Item.Weapon, Item.Party, Item.Money, Item.Goal)
        assertEquals(all, drawn(ALL))
        val needed = mapOf(
            Item.Health to listOf("biscuit", "bisc_paint"), Item.Weapon to listOf("mecha1", "mecha7", "button"), Item.Party to listOf("life"),
            Item.Money to listOf("medal2"), Item.Goal to listOf("face_saru", "face_col", "pause_remain"),
        )
        for ((item, names) in needed) for (name in names) assertEquals(name, all - item, drawn(ALL - name))
        assertEquals(setOf(Item.Health, Item.Weapon), drawn(ALL - "number_m"))
    }

    @Test fun theNumbersReadAsInTheGame() {
        assertEquals(listOf("x3", "x", "00", "0"), texts(park()))
        assertEquals(listOf("x12", "x", "0", "47", "x17"), texts(city()))
        assertEquals("three digits have no dark ones", listOf("x12", "x", "100", "x17"), texts(city(ApeEscape2Offsets.COINS to 100)))
        assertEquals(listOf("x12", "x", "0", "47", "x5"), texts(city(ApeEscape2Offsets.LEFT to 5)))
    }

    /** Discs stand for the pictures that are missing here. */
    private fun discs(v: GamePanelFrame) = page(v).shapes.count { kotlin.math.abs((it.right - it.left) - (it.bottom - it.top)) < 0.01f }

    @Test fun thePageHasOnlyWhatTheGameShows() {
        val full = discs(park())
        for ((whole, broken) in listOf(4 to 1, 3 to 1, 5 to 0)) assertEquals(full, discs(park(ApeEscape2Offsets.COOKIES_WHOLE to whole, ApeEscape2Offsets.COOKIE_BROKEN to broken)) + 5 - whole - broken)
        assertEquals("nothing is left", full - 5, discs(park(ApeEscape2Offsets.COOKIES_WHOLE to 0)))
        assertEquals("the training has no cookies", full - 5, discs(park(ApeEscape2Offsets.HAS_COOKIES to 0)))
        assertEquals("nothing in hand", full - 2, discs(park(ApeEscape2Offsets.HAND to 1)))
        assertEquals("a face each", full + 1, discs(park(ApeEscape2Offsets.LEFT to 4)))
        assertEquals("one with a number", full - 2, discs(park(ApeEscape2Offsets.LEFT to 5)))
        assertEquals("no monkeys here", full - 3, discs(park(ApeEscape2Offsets.LEFT to 0)))
        assertEquals("and no box for them", page(park()).shapes.size - 4, page(park(ApeEscape2Offsets.LEFT to 0)).shapes.size)
    }

    @Test fun everyMonkeyHasAFace() {
        assertEquals(15, ApeEscape2Gauges.FACES.size)
        assertEquals(15, ApeEscape2Gauges.FACES.toSet().size)
        assertEquals("a grey one is the usual", 6, ApeEscape2Gauges.FACES.first())
        assertTrue(ApeEscape2Gauges.FACES.all { it in 0 until 20 })
        assertEquals("a number that cannot be", page(park()).shapes.size, page(park(ApeEscape2Offsets.FACE to 99)).shapes.size)
    }

    @Test fun everythingFitsOnThePage() {
        val full = arrayOf(ApeEscape2Offsets.LIVES to 99, ApeEscape2Offsets.COINS to 999, ApeEscape2Offsets.LEFT to 99)
        for (height in listOf(800f, 896f, 1048f)) for (v in listOf(park(), city(), trainer(), city(*full), park(ApeEscape2Offsets.LEFT to 4))) {
            val pen = page(v, height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
        }
    }

    internal companion object {
        private val ALL = listOf("biscuit", "bisc_paint", "life", "number_m", "button", "pause_remain", "mecha1", "mecha7", "face_saru", "face_col", "medal2")

        private fun frame(values: List<Int>, other: Array<out Pair<Int, Int>>) = GamePanelFrame().also { v ->
            val points = Field.Points.ordinal
            for ((i, value) in values.withIndex()) v.values[points + i] = value
            for ((at, value) in other) v.values[points + at] = value
        }

        /** The first level, with the net in hand. */
        internal fun park(vararg other: Pair<Int, Int>) = frame(listOf(1, 5, 0, 1, 0, 2, 0, 2, 0, 3, 0, 3, 0), other)

        /** Later, after a fall. */
        internal fun city(vararg other: Pair<Int, Int>) = frame(listOf(1, 2, 1, 11, 5, 2, 9, 0, 1, 12, 47, 17, 0), other)

        /** Without cookies and monkeys. */
        internal fun trainer(vararg other: Pair<Int, Int>) = frame(listOf(0, 0, 0, 0, 0, 1, 0, 2, 0, 3, 0, 0, 0), other)
    }
}

private object ApeEscape2Offsets {
    const val HAS_COOKIES = 0
    const val COOKIES_WHOLE = 1
    const val COOKIE_BROKEN = 2
    const val HAND = 7
    const val LIVES = 9
    const val COINS = 10
    const val LEFT = 11
    const val FACE = 12
}
