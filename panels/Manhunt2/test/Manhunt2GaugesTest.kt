// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class Manhunt2GaugesTest {
    private fun pictures(names: List<String>) = Pictures(names.associateWith { Bitmap.createBitmap(256, 256, Bitmap.Config.ARGB_8888) })

    /** Without the game's pictures, the page has letters and shapes that are noted. */
    private fun page(v: GamePanelFrame, height: Float = 800f) = NotingPen(height, pictures(emptyList())).also { it.page(Manhunt2Gauges(), v) }

    private fun texts(v: GamePanelFrame) = page(v).texts.map { it.text }

    @Test fun theGameKeepsWhatHasNoPictures() {
        fun drawn(names: List<String>) = Manhunt2Gauges().draws(pictures(names))
        assertEquals(setOf(Item.Health, Item.Map, Item.Weapon), drawn(Manhunt2Gauges.MARKS + "font2"))
        assertEquals(setOf(Item.Health, Item.Map), drawn(Manhunt2Gauges.MARKS))
        assertEquals(setOf(Item.Health), drawn(emptyList()))
        for (name in Manhunt2Gauges.MARKS) assertEquals(name, setOf(Item.Health), drawn(Manhunt2Gauges.MARKS - name))
    }

    @Test fun onlyTheWeaponIsLoadedAgain() {
        val gauges = Manhunt2Gauges()
        assertFalse(gauges.stays("weapon"))
        assertTrue(gauges.stays("mapdir"))
        assertEquals(listOf("weapon"), gauges.needed(ward()))
        assertEquals(emptyList<String>(), gauges.needed(ward(Manhunt2Offsets.SLOT to 0)))
    }

    @Test fun theDigitsStayWithAnotherWeapon() {
        val gauges = Manhunt2Gauges()
        assertEquals("the weapon is the first of the pictures", GamePanelNative.DISC_PART shl 1, gauges.ofScene)
        // What is left of the pictures until the other weapon's is there.
        val left = pictures((Manhunt2Gauges.MARKS + listOf("font2", "weapon", "radar")).filter(gauges::stays))
        assertEquals(setOf(Item.Health, Item.Map, Item.Weapon), gauges.draws(left))
        val texts = NotingPen(800f, left).also { it.page(gauges, ward()) }.texts.map { it.text }
        // A unit test of Android has no real pictures, and then the page writes its numbers itself.
        assertEquals(if (left.widthOf("font2") == null) listOf("7", "42") else emptyList(), texts)
    }

    @Test fun roundsAreThereForAGun() {
        assertEquals(listOf("7", "42"), texts(ward()))
        assertEquals(emptyList<String>(), texts(ward(Manhunt2Offsets.HAS_ROUNDS to 0)))
        assertEquals(emptyList<String>(), texts(ward(Manhunt2Offsets.SLOT to 0)))
        val (loaded, spare) = page(ward(Manhunt2Offsets.LOADED to 9999, Manhunt2Offsets.SPARE to 9999)).texts
        assertTrue(loaded.right < spare.left)
    }

    @Test fun thePageHasOnlyWhatTheGameShows() {
        val none = arrayOf(Manhunt2Offsets.SHOWS_BAR to 0, Manhunt2Offsets.SHOWS_RADAR to 0)
        assertEquals(0, page(ward(*none)).shapes.size)
        assertEquals("the bar with its edge", 3, page(ward(none[1])).shapes.size)
        assertEquals("the radar with him", 3, page(ward(none[0])).shapes.size)
    }

    @Test fun marksAreWhereTheReaderHasThem() {
        val middle = page(ward()).shapes[2]
        fun mark(right: Int, down: Int, shape: Int = 0, turn: Int = 0) =
            page(ward().also { mark(it, 0, right, down, shape, turn) }).shapes.let { if (shape == Manhunt2Gauges.NOISE) it[2] else it[3] }
        fun x(s: NotingPen.Shape) = (s.left + s.right) / 2 - (middle.left + middle.right) / 2
        fun y(s: NotingPen.Shape) = (s.top + s.bottom) / 2 - (middle.top + middle.bottom) / 2
        val edge = x(mark(10000, 0))
        assertTrue(edge > 300)
        assertEquals(-edge / 2, x(mark(-5000, 0)), .1f)
        assertEquals(edge, y(mark(0, 10000)), .1f)
        assertEquals(-edge * .6f, y(mark(8000, -6000)), .1f)
        // Fifteen metres of the twenty.
        val noise = mark(5000, 0, Manhunt2Gauges.NOISE, 150)
        assertEquals(edge * 1.5f, noise.right - noise.left, .1f)
        assertEquals(edge / 2, x(noise), .1f)
        assertEquals("a shape that cannot be", page(ward()).shapes.size, page(ward().also { mark(it, 0, 0, 0, 12) }).shapes.size)
    }

    @Test fun healthFillsTheBarFromBelow() {
        fun bar(health: Int) = page(ward(Manhunt2Offsets.HEALTH to health, Manhunt2Offsets.SLOT to 0)).shapes.takeLast(2)
        val (behind, half) = bar(470)
        assertEquals((behind.bottom - behind.top) / 2, half.bottom - half.top, .1f)
        assertEquals(behind.bottom, half.bottom, .1f)
        for (health in listOf(970, 1000)) assertEquals(behind.top, bar(health)[1].top, .1f)
    }

    @Test fun coloursAreTheGamesAtFullStrength() {
        assertEquals("the game counts to 128", 0xffd63a20.toInt(), Manhunt2Gauges.COLOURS[10])
        assertEquals(0xffffffff.toInt(), Manhunt2Gauges.BARS[0].second)
        assertEquals(26, Manhunt2Gauges.COLOURS.size)
        assertEquals(5, Manhunt2Gauges.SLOTS.size)
        assertEquals(0xff66b2ff.toInt(), Manhunt2Gauges.lighter(0xff007fff.toInt()))
    }

    @Test fun theShadowOfTheWeaponIsLeftOut() {
        assertEquals(0xffffffff.toInt(), Manhunt2Gauges.inkOf(0xffffffff.toInt()))
        assertEquals(0x00ffffff, Manhunt2Gauges.inkOf(0xff000000.toInt()))
        assertEquals(0x40ffffff, Manhunt2Gauges.inkOf(0x80808080.toInt()))
        val pixels = intArrayOf(0xff000000.toInt())
        Manhunt2Gauges().recolour("radar", pixels)
        assertEquals(0xff000000.toInt(), pixels[0])
        Manhunt2Gauges().recolour("weapon", pixels)
        assertEquals(0x00ffffff, pixels[0])
    }

    @Test fun everythingFitsOnThePage() {
        val full = arrayOf(Manhunt2Offsets.LOADED to 9999, Manhunt2Offsets.SPARE to 9999)
        for (height in listOf(800f, 896f, 1048f)) for (v in listOf(ward(), hunted(), ward(*full))) {
            val pen = page(v, height)
            assertTrue(pen.shapes.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
            assertTrue(pen.texts.all { it.left >= pen.left && it.right <= pen.right && it.top >= pen.top && it.bottom <= pen.bottom })
        }
    }

    internal companion object {
        private fun mark(v: GamePanelFrame, at: Int, right: Int, down: Int, shape: Int, turn: Int = 0, colour: Int = 10) {
            v.values[Manhunt2Offsets.CROWD + at * 2] = right shl 16 or (down and 0xffff)
            v.values[Manhunt2Offsets.CROWD + at * 2 + 1] = turn shl 17 or (255 shl 9) or (colour shl 4) or shape
            v.values[Field.Nearby.ordinal] = at + 1
        }

        /** Alone, with a gun. */
        internal fun ward(vararg other: Pair<Int, Int>) = GamePanelFrame().also { v ->
            for ((i, value) in listOf(1, 1, 1000, 0, 3, 1, 7, 42).withIndex()) v.values[Field.Points.ordinal + i] = value
            for ((at, value) in other) v.values[Field.Points.ordinal + at] = value
        }

        /** With everyone around him. */
        internal fun hunted() = ward(Manhunt2Offsets.HEALTH to 300, Manhunt2Offsets.LOOK to 1, Manhunt2Offsets.LOADED to 0).also { v ->
            for (i in 0..11) mark(v, i, if (i % 2 == 0) 9000 else -7000, 600 * (i - 6), i % 9, i * 30, 8 + i % 3)
            mark(v, 12, 0, 0, Manhunt2Gauges.NOISE, 150)
        }
    }
}

private object Manhunt2Offsets {
    val CROWD = Field.Points.ordinal + GamePanelFrame.POINT_COUNT
    const val SHOWS_BAR = 0
    const val SHOWS_RADAR = 1
    const val HEALTH = 2
    const val LOOK = 3
    const val SLOT = 4
    const val HAS_ROUNDS = 5
    const val LOADED = 6
    const val SPARE = 7
}
