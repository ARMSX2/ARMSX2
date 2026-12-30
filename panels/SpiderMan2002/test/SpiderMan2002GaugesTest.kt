// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SpiderMan2002GaugesTest {
    private fun pictures(names: List<String>) = Pictures(names.associateWith { Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888) })

    private fun page(v: GamePanelFrame, height: Float = 800f, names: List<String> = ALL) = NotingPen(height, pictures(names)).also { it.page(SpiderMan2002Gauges(), v) }

    @Test fun theGameKeepsWhatHasNoPictures() {
        fun drawn(names: List<String>) = SpiderMan2002Gauges().draws(pictures(names))
        val all = setOf(Item.Foe, Item.Goal, Item.Health, Item.Ammunition, Item.Compass, Item.Altitude, Item.Clock)
        assertEquals(emptySet<Item>(), drawn(emptyList()))
        assertEquals(all, drawn(ALL))
        assertEquals("there are none in most levels", all, drawn(ALL - OF_THE_LEVEL))
        assertEquals(emptySet<Item>(), drawn(ALL - "frame"))
        for (name in listOf("hero", "hero dark")) assertEquals(name, all - Item.Health - Item.Ammunition, drawn(ALL - name))
        for (name in listOf("ring", "bubble", "arrow", "glow")) assertEquals(name, all - Item.Compass, drawn(ALL - name))
        for (name in listOf("altimeter", "altimeter low")) assertEquals(name, all - Item.Altitude, drawn(ALL - name))
        for (digit in 0..9) assertEquals(all - Item.Clock, drawn(ALL - "$digit"))
    }

    @Test fun keepsOnlyThePicturesThatEveryLevelHas() {
        val gauges = SpiderMan2002Gauges()
        for (name in OF_THE_LEVEL - "foe frame" + "hero" + "hero dark") assertFalse(name, gauges.stays(name))
        for (name in ALL - OF_THE_LEVEL + "foe frame" - "hero" - "hero dark") assertTrue(name, gauges.stays(name))
    }

    @Test fun theOldPicturesStandUntilTheNewOnesAreThere() {
        // Otherwise the game would have its own bars again for a moment, whenever a foe comes or goes.
        assertTrue(SpiderMan2002Gauges().beside(841848401, 7))
    }

    @Test fun theLettersAndWhatIsCountedAreThereTogether() {
        for (height in listOf(800f, 896f, 1048f)) {
            val pen = page(bombs(SpiderMan2002Offsets.KEYS to 0x3f, SpiderMan2002Offsets.COUNT to 7), height)
            assertEquals(listOf("HEALTH", "WEB", "7", "A", "B", "C", "D"), pen.texts.map { it.text })
            val row = pen.texts.takeLast(4)
            assertTrue("each letter has a place of its own", row.zipWithNext().all { (a, b) -> a.right <= b.left })
            assertEquals("each on a ground of its own", page(bombs(), height).shapes.size + 4, pen.shapes.size)
            val sign = pen.shapes.single { it.right == 1242f && it.right - it.left == 188f }
            assertTrue("and all below the sign", pen.shapes.takeLast(4).all { it.top >= sign.bottom })
        }
    }

    @Test fun theHealthTurnsYellowAsItWarns() {
        assertEquals(0xffc81414.toInt(), SpiderMan2002Gauges.healthOf(0))
        assertEquals(0xffc8b414.toInt(), SpiderMan2002Gauges.healthOf(1000))
    }

    @Test fun thePageHasOnlyWhatTheGameShows() {
        fun shapes(vararg other: Pair<Int, Int>) = page(start(*other)).shapes.size
        val parts = SpiderMan2002Offsets.PARTS
        val whole = shapes()
        assertEquals("the ground of the compass", whole - 1, shapes(parts to 0x11))
        assertEquals("his cell and that of the goal", whole - 2, shapes(parts to 5))
        assertEquals("the clock with its three dots", whole + 4, shapes(parts to 0x35))
        assertEquals("the ground of the sign", whole + 1, shapes(parts to 0x55))
        assertEquals("the letters", whole + 3, shapes(SpiderMan2002Offsets.KEYS to 0x17))
        assertEquals(listOf("HEALTH", "WEB"), page(start()).texts.map { it.text })
        assertEquals(emptyList<String>(), page(start(parts to 0x14)).texts.map { it.text })
        assertEquals("one of nothing is still a number", listOf("HEALTH", "WEB", "0"), page(start(SpiderMan2002Offsets.COUNT to 0)).texts.map { it.text })
    }

    @Test fun whatHasNoPictureYetIsStillThere() {
        val names = ALL - OF_THE_LEVEL
        assertEquals("a foe's bar", page(goblin()).shapes.size + 1, page(goblin(), names = names).shapes.size)
        val chase = start(SpiderMan2002Offsets.CHASE to 500)
        assertEquals("the bar he is on", page(chase).shapes.size + 1, page(chase, names = names).shapes.size)
        assertTrue(page(bombs(), names = names).texts.any { it.text == "1" })
    }

    @Test fun everythingFitsOnThePage() {
        val first = SpiderMan2002Offsets.FOES_FIRST
        val full = arrayOf(SpiderMan2002Offsets.COUNT to 999, SpiderMan2002Offsets.TIME to 5999, first to 1, first + 3 to 5, first + 6 to 3)
        for (height in listOf(800f, 896f, 1048f)) for (v in listOf(start(), goblin(), bombs(), bombs(*full), start(SpiderMan2002Offsets.PARTS to 0x61, *full), start(SpiderMan2002Offsets.CHASE to 1000), start(SpiderMan2002Offsets.KEYS to 0xff))) {
            val pen = page(v, height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
        }
    }

    internal companion object {
        /** What only some levels have. */
        private val OF_THE_LEVEL = listOf("foe frame", "foe 0", "foe 1", "foe 2", "count", "chase", "chased", "chaser").toSet()
        private val ALL = listOf("frame", "hero", "hero dark", "ring", "bubble", "arrow", "glow", "altimeter", "altimeter low") + List(10) { "$it" } + OF_THE_LEVEL

        private fun frame(values: List<Int>, other: Array<out Pair<Int, Int>>) = GamePanelFrame().also { v ->
            val points = Field.Points.ordinal
            for ((i, value) in values.withIndex()) v.values[points + i] = value
            for ((at, value) in other) v.values[points + at] = value
        }

        /** On the roofs at the start of the game. */
        internal fun start(vararg other: Pair<Int, Int>) = frame(listOf(21, 1000, 0, 1000, 3487, 19, 23, 0, 0, -1, -1), other)

        /** The Green Goblin on his glider. */
        internal fun goblin(vararg other: Pair<Int, Int>) = frame(listOf(21, 940, 0, 1000, 417, 15, 11, 0, 0, -1, -1, 0, 5, 1000, 1000), other)

        /** One bomb left, and little time. */
        internal fun bombs(vararg other: Pair<Int, Int>) = frame(listOf(117, 1000, 0, 1000, 21, 22, 18, 75, 65280, 1, -1), other)
    }
}

internal object SpiderMan2002Offsets {
    const val PARTS = 0
    const val TIME = 7
    const val COUNT = 9
    const val CHASE = 10
    const val KEYS = 11
    const val FOES_FIRST = 12
}
