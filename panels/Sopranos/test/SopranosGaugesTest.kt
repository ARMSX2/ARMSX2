// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class SopranosGaugesTest {
    private fun pictures(names: List<String>) = Pictures(names.associateWith { Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888) })

    /** Without the game's pictures, the page has letters and shapes that are noted. */
    private fun page(v: GamePanelFrame, height: Float = 800f) = NotingPen(height, pictures(emptyList())).also { it.page(SopranosGauges(), v) }

    private fun shapes(vararg other: Pair<Int, Int>) = page(gym(*other)).shapes

    @Test fun theGameKeepsWhatHasNoPictures() {
        fun drawn(names: List<String>) = SopranosGauges().draws(pictures(names))
        assertEquals(setOf(Item.Health, Item.Foe), drawn(SopranosGauges.NEEDED))
        for (name in SopranosGauges.NEEDED) assertEquals(name, emptySet<Item>(), drawn(SopranosGauges.NEEDED - name))
    }

    @Test fun theNumbersReadAsInTheGame() {
        assertEquals(listOf("x 16", "$ 5066"), page(gym()).texts.map { it.text })
        assertEquals(listOf("x 0", "$ 5066"), page(gym(SopranosOffsets.ROUNDS to 0)).texts.map { it.text })
        assertEquals(listOf("$ 50"), page(street()).texts.map { it.text })
    }

    @Test fun thePageHasOnlyWhatTheGameShows() {
        val all = shapes().size
        assertEquals("a star each", all - 2, shapes(SopranosOffsets.STARS to 0).size)
        assertEquals(all + 1, shapes(SopranosOffsets.STARS to 3).size)
        assertEquals("no more than there are", all + 1, shapes(SopranosOffsets.STARS to 9).size)
        assertEquals("the gun", all - 1, shapes(SopranosOffsets.HAS_GUN to 0).size)
        assertEquals("his glass and both parts of the bar", all - 3, shapes(SopranosOffsets.FOE to -1).size)
        assertEquals("he has nothing left", all - 1, shapes(SopranosOffsets.FOE to 0).size)
        for (flashes in listOf(SopranosOffsets.HEALTH_FLASHES, SopranosOffsets.RESPECT_FLASHES, SopranosOffsets.FOE_FLASHES)) {
            assertEquals("light on the bar", all + 1, shapes(flashes to 1).size)
        }
    }

    @Test fun theBarsAreAsFullAsInTheGame() {
        val v = shapes(SopranosOffsets.HEALTH to 500, SopranosOffsets.RESPECT to 250, SopranosOffsets.FOE to 750, SopranosOffsets.STARS to 0, SopranosOffsets.HAS_GUN to 0)
        fun share(at: Int) = (v[at + 1].right - v[at + 1].left) / (v[at].right - v[at].left)
        assertEquals(.5f, share(1), .001f)
        assertEquals(.25f, share(3), .001f)
        assertEquals(v[1].left, v[2].left, .01f)
        assertEquals(.75f, share(6), .001f)
        assertEquals("his empties the other way", v[6].right, v[7].right, .01f)
    }

    @Test fun everythingFitsOnThePage() {
        val full = arrayOf(SopranosOffsets.STARS to 3, SopranosOffsets.ROUNDS to 999, SopranosOffsets.MONEY to 9999999)
        for (height in listOf(800f, 896f, 1048f)) for (v in listOf(gym(), street(), gym(*full))) {
            val pen = page(v, height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
        }
    }

    internal companion object {
        private fun frame(values: List<Int>, other: Array<out Pair<Int, Int>>) = GamePanelFrame().also { v ->
            for ((i, value) in values.withIndex()) v.values[Field.Points.ordinal + i] = value
            for ((at, value) in other) v.values[Field.Points.ordinal + at] = value
        }

        /** In a fight, with two stars and a gun. */
        internal fun gym(vararg other: Pair<Int, Int>) = frame(listOf(608, 0, 910, 0, 2, 1, 16, 933, 0, 5066), other)

        /** At the start of the game, with nobody around. */
        internal fun street(vararg other: Pair<Int, Int>) = frame(listOf(1000, 0, 1000, 0, 0, 0, -1, -1, 0, 50), other)
    }
}

private object SopranosOffsets {
    const val HEALTH = 0
    const val HEALTH_FLASHES = 1
    const val RESPECT = 2
    const val RESPECT_FLASHES = 3
    const val STARS = 4
    const val HAS_GUN = 5
    const val ROUNDS = 6
    const val FOE = 7
    const val FOE_FLASHES = 8
    const val MONEY = 9
}
