// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class SonicRidersGaugesTest {
    private fun pictures(names: List<String>) = Pictures(names.associateWith { Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888) })

    private fun page(v: GamePanelFrame, height: Float = 800f) = NotingPen(height, pictures(ALL)).also { it.page(SonicRidersGauges(), v) }

    @Test fun theGameKeepsWhatHasNoPictures() {
        fun drawn(names: List<String>) = SonicRidersGauges().draws(pictures(names))
        val all = setOf(Item.Clock, Item.Speed, Item.Energy, Item.Money, Item.Weapon, Item.Rank, Item.Lap, Item.Map)
        assertEquals(emptySet<Item>(), drawn(emptyList()))
        assertEquals(all, drawn(ALL))
        assertEquals(emptySet<Item>(), drawn(ALL - "display"))
        for (name in listOf("gear", "names", "names 2")) assertEquals(name, all - Item.Money - Item.Weapon, drawn(ALL - name))
        assertEquals(all - Item.Rank - Item.Lap, drawn(ALL - "places"))
        for (name in listOf("course", "heads")) assertEquals(name, all - Item.Map, drawn(ALL - name))
    }

    @Test fun writesTheTimeAsTheGameDoes() {
        assertEquals("00'50\"68", SonicRidersGauges.timeOf(5068))
        assertEquals("12'03\"09", SonicRidersGauges.timeOf(72309))
        assertEquals("99'59\"99", SonicRidersGauges.timeOf(599999))
    }

    @Test fun theGroundGoesOnFromTheBarToThePage() {
        // One line from the top of the highest bar to the end of the lowest page.
        for (i in 0..3) for (y in listOf(-190f, -124f, -48f, 0f, 800f, 924f)) assertEquals(-200f + i * 400 + (848 - y) * .3f, SonicRidersGauges.band(i, y), .01f)
        assertEquals("as wide apart everywhere", 400f, SonicRidersGauges.band(3, -48f) - SonicRidersGauges.band(2, -48f), .01f)
    }

    @Test fun theGaugeGoesByItsValues() {
        val parts = SonicRidersZeroGravityOffsets.PARTS
        val whole = page(race()).shapes.size
        val none = page(race(SonicRidersZeroGravityOffsets.GRAVITY to 0, SonicRidersZeroGravityOffsets.GRAVITY_BEFORE to 0)).shapes.size
        assertEquals("what is left, and the light in the lamp", none + 2, whole)
        assertEquals("what has just gone", whole + 1, page(race(SonicRidersZeroGravityOffsets.GRAVITY to 400)).shapes.size)
        assertEquals("the game shows no speed", emptyList<String>(), page(race(parts to 2)).texts.map { it.text })
    }

    @Test fun thePartsOfTheGearShowWhetherTheyCanBeHad() {
        val gear = SonicRidersZeroGravityOffsets.GEAR
        val whole = page(race()).shapes.size
        // In race() the second is ready and the others are used up.
        assertEquals("one shade for one that is too dear", whole + 1, page(race(gear to 10)).shapes.size)
        assertEquals("no light", whole, page(race(gear + 1 to 7)).shapes.size)
        assertEquals("no link to one that is not there", whole - 1, page(race(gear + 2 to 0)).shapes.size)
    }

    @Test fun thereIsNoMapBeforeTheStart() {
        assertEquals("the round one with its rim", page(race(SonicRidersZeroGravityOffsets.PARTS to 1)).shapes.size + 2, page(race()).shapes.size)
    }

    @Test fun everythingFitsOnThePage() {
        for (height in listOf(800f, 896f, 1048f)) for (v in listOf(race(), lesson(), race(SonicRidersZeroGravityOffsets.LAPS to 99, SonicRidersZeroGravityOffsets.LAP to 88, SonicRidersZeroGravityOffsets.GEAR to 0x118))) {
            val pen = page(v, height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
        }
    }

    internal companion object {
        private val ALL = listOf("display", "heads", "places", "gear", "names", "names 2", "course")

        private fun frame(values: List<Int>, other: Array<out Pair<Int, Int>>) = GamePanelFrame().also { v ->
            val points = Field.Points.ordinal
            for ((i, value) in values.withIndex()) v.values[points + i] = value
            for ((at, value) in other) v.values[points + at] = value
        }

        /** The first lap of a race, with rings for the second part of the gear. */
        internal fun race(vararg other: Pair<Int, Int>) = frame(
            listOf(3, 5068, 167, 758, 758, 64, 100, 8, 1, 3, 522, 263, 521, 24901528, 307431410, 293099632, 292784268, 290731977, 290785242, 292190307, 291915852), other,
        )

        /** Alone on the course, still on foot. */
        internal fun lesson(vararg other: Pair<Int, Int>) = frame(listOf(3, 301, 0, 0, 0, 0, 100, 0, 0, 0, 10, 7, 9, 22758956), other)
    }
}

private object SonicRidersZeroGravityOffsets {
    const val PARTS = 0
    const val GRAVITY = 3
    const val GRAVITY_BEFORE = 4
    const val LAP = 8
    const val LAPS = 9
    const val GEAR = 10
}
