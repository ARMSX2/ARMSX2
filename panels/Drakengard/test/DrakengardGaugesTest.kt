// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.util.Locale

class DrakengardGaugesTest {
    private val sheet = DrakengardGauges.NEEDED.associateWith { Bitmap.createBitmap(160, 24, Bitmap.Config.ARGB_8888) }
    private val all = Pictures(sheet)

    private fun page(change: (GamePanelFrame) -> Unit = {}, height: Float = 800f) = NotingPen(height, all).also { pen ->
        pen.page(DrakengardGauges(), frame().also(change))
    }

    private fun NotingPen.words() = texts.map { it.text }

    @Test fun theGameKeepsItsDisplayUntilThePicturesAreThere() {
        val gauges = DrakengardGauges()
        assertEquals(setOf(Item.Map, Item.Health, Item.Magic, Item.Style, Item.Score), gauges.draws(all))
        for (name in sheet.keys - "field") assertEquals(name, emptySet<Item>(), gauges.draws(Pictures(sheet - name)))
        assertEquals("only the map is to come", setOf(Item.Health, Item.Magic, Item.Style, Item.Score), gauges.draws(Pictures(sheet - "field")))
    }

    @Test fun onlyTheMapIsLoadedAgainInAnotherMission() {
        val gauges = DrakengardGauges()
        assertEquals("the first of the pictures", GamePanelNative.DISC_PART shl 1, gauges.ofScene)
        for (name in sheet.keys) assertEquals(name, name != "field", gauges.stays(name))
    }

    @Test fun theTimeHasTheGamesDigitsInEveryLanguage() {
        val before = Locale.getDefault()
        try {
            for (language in listOf("en-US", "ar-EG", "fa-IR")) {
                Locale.setDefault(Locale.forLanguageTag(language))
                assertEquals("07", DrakengardGauges.twoDigits(7))
            }
        } finally {
            Locale.setDefault(before)
        }
    }

    @Test fun namesTheWeaponAndSaysWhatItNeeds() {
        assertEquals(listOf("88 / 100", "Caim's Sword", "Lv. 1", "2 / 200", "Level 1"), page().words())
        assertEquals(listOf("88 / 100", "Caim's Sword", "Lv. 4", "Level 1"), page({
            it.put(DrakengardOffsets.WEAPON_LEVEL, 4)
            it.put(DrakengardOffsets.WEAPON_NEEDS, 0)
        }).words())
        assertEquals("nothing in his hand", listOf("88 / 100", "Level 1"), page({ it.put(DrakengardOffsets.WEAPON_LEVEL, 0) }).words())
    }

    @Test fun aPlaceIsAPartOfTheMap() {
        fun decode(word: Int): DrakengardGauges.Spot {
            val v = GamePanelFrame()
            v.values[DrakengardOffsets.CROWD] = word
            return DrakengardGauges.Spot(DrakengardFrame(v), 0)
        }
        val spot = decode(8192 shl 16 or (16384 shl 1) or 1)
        assertEquals(.25f, spot.right, .001f)
        assertEquals(.5f, spot.down, .001f)
        assertTrue(spot.target)
        assertEquals(false, decode(8192 shl 16 or (16384 shl 1)).target)
    }

    @Test fun hasAMarkForEverySoldier() {
        fun marks(count: Int, target: Int) = page({ v ->
            v.values[Field.Nearby.ordinal] = count
            for (i in 0 until count) v.values[DrakengardOffsets.CROWD + i] = 9000 shl 16 or (9000 shl 1) or target
        }).shapes.size
        val none = marks(0, 0)
        // A unit test of Android has no real pictures, and then only the glow is to be seen.
        val drawn = if (all.widthOf("soldier") == null) 0 else 1
        assertEquals(none + 5 * drawn, marks(5, 0))
        assertEquals("with a glow", none + 5 * drawn + 5, marks(5, 1))
        assertEquals(none + GamePanelFrame.CROWD_COUNT * (drawn + 1), marks(GamePanelFrame.CROWD_COUNT, 1))
        assertEquals("he is beside the map", none - drawn, page({
            it.values[Field.Nearby.ordinal] = 0
            it.put(DrakengardOffsets.HERO, -1)
        }).shapes.size)
    }

    @Test fun beadsLightUpOneAfterAnother() {
        fun lit(health: Int, magic: Int) = page({
            it.put(DrakengardOffsets.HEALTH, health)
            it.put(DrakengardOffsets.MAGIC, magic)
        }).shapes.size
        val dark = lit(0, 0)
        assertEquals(listOf(1, 1, 2, 10), listOf(1, 10, 11, 100).map { lit(it, 0) - dark })
        assertEquals(listOf(1, 5, 10), listOf(1, 5, 10).map { lit(0, it) - dark })
    }

    @Test fun everythingFitsOnThePage() {
        for (height in listOf(800f, 896f, 1048f)) {
            val pen = page({
                it.put(DrakengardOffsets.KILLS, 99999)
                it.put(DrakengardOffsets.CHAIN, 999)
                it.put(DrakengardOffsets.HEALTH, 9999)
                it.put(DrakengardOffsets.MOST_HEALTH, 9999)
            }, height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right })
        }
    }

    companion object {
        private fun GamePanelFrame.put(at: Int, value: Int) {
            values[Field.Points.ordinal + at] = value
        }

        /** Early in the first mission, with a soldier and a target. */
        internal fun frame() = GamePanelFrame().also { v ->
            val values = intArrayOf(16384 shl 16 or (28000 shl 1), 3535, 88, 100, 4, 10, 8, 2, 1, 11, 1, 2, 200)
            for ((i, value) in values.withIndex()) v.put(i, value)
            for ((i, letter) in "Caim's Sword".withIndex())
                v.values[Field.Points.ordinal + DrakengardOffsets.WEAPON_NAME + i / 4] += letter.code shl i % 4 * 8
            v.values[Field.Nearby.ordinal] = 2
            v.values[DrakengardOffsets.CROWD] = 16000 shl 16 or (20000 shl 1)
            v.values[DrakengardOffsets.CROWD + 1] = 17000 shl 16 or (18000 shl 1) or 1
        }
    }
}

private object DrakengardOffsets {
    val CROWD = Field.Points.ordinal + GamePanelFrame.POINT_COUNT
    const val HERO = 0
    const val HEALTH = 2
    const val MOST_HEALTH = 3
    const val MAGIC = 4
    const val CHAIN = 6
    const val KILLS = 7
    const val WEAPON_LEVEL = 10
    const val WEAPON_NEEDS = 12
    const val WEAPON_NAME = 13
}
