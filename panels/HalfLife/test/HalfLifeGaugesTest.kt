// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class HalfLifeGaugesTest {
    private fun frame(vararg values: Pair<Field, Int>, points: Map<Int, Int> = emptyMap()) = GamePanelFrame().also {
        for ((f, v) in values) it.values[f.ordinal] = v
        for ((i, v) in points) it.values[Field.Points.ordinal + i] = v
    }

    private fun page(v: GamePanelFrame, height: Float = 800f) = NotingPen(height).also { it.page(HalfLifeGauges(), v) }

    /** The rounds in a weapon and those he has for it. */
    private fun rounds(loaded: Int, spare: Int) = loaded shl 16 or (spare and 0xffff)

    @Test fun theNumbersStayOnTheGamesScreenUntilThePicturesAreThere() {
        val names = listOf("digits", "cross", "suit", "nosuit") + ((1..4) + (6..15)).flatMap { listOf("weapon$it", "chosen$it") } +
            ((2..4) + (6..16)).map { "rounds$it" }
        assertEquals(46, names.size)
        val pictures = names.associateWith { Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888) }
        val gauges = HalfLifeGauges()
        assertEquals(setOf(Item.Health, Item.Energy, Item.Ammunition), gauges.draws(Pictures(pictures)))
        for (name in names) assertEquals(name, emptySet<Item>(), gauges.draws(Pictures(pictures - name)))
    }

    @Test fun showsTheRoundsOfTheWeaponInHisHand() {
        val gun = frame(
            Field.Health to 81, Field.Armour to 35, Field.Weapons to 0x12, Field.Selected to 4,
            points = mapOf(0 to 2, 1 to rounds(-1, -1), 4 to rounds(25, 67), 20 to 250),
        )
        val pen = page(gun)
        for (text in listOf("81", "35", "25", "67", "2", "92", "MP5", "CROWBAR")) assertTrue(text, pen.has(text))
        assertFalse(pen.has("9MM"))
    }

    @Test fun someWeaponsHaveNothingToLoadOrNoRounds() {
        val points = mapOf(0 to -1, 1 to rounds(-1, -1), 12 to rounds(-1, 5), 28 to 10)
        fun texts(selected: Int) = page(frame(Field.Health to 100, Field.Weapons to 0x1002, Field.Selected to selected, points = points)).texts.map { it.text }
        assertEquals(listOf("100", "0", "CROWBAR", "GRENADE", "5"), texts(1))
        assertEquals(listOf("100", "0", "5", "CROWBAR", "GRENADE", "5"), texts(12))
        assertEquals("with empty hands", texts(1), texts(0))
    }

    @Test fun everythingFitsOnThePage() {
        val v = frame(Field.Health to 100, Field.Armour to 100, Field.Weapons to 0xfffe, Field.Selected to 4, points = (0..31).associateWith { rounds(50, 250) })
        for (height in listOf(800f, 896f, 1048f)) {
            val pen = page(v, height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
        }
    }
}
