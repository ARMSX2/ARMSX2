// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class JakGaugesTest {
    private val second = PanelGame.Jak2.gauges!!()
    private val third = PanelGame.Jak3.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    @Test fun aTapOnTheMapChangesHowMuchOfItShows() {
        val withMap = frame(Field.Scene to 21)
        for (gauges in listOf(second, third)) {
            assertTrue(gauges.tap(withMap, 300f, 500f, false))
            assertFalse("a hold", gauges.tap(withMap, 300f, 500f, true))
            assertFalse("on the guns", gauges.tap(withMap, 1000f, 500f, false))
            assertFalse("where there is no map", gauges.tap(frame(), 300f, 500f, false))
        }
    }

    @Test fun theGameKeepsItsOwnMapWhereThePageHasNone() {
        val always = setOf(Item.Health, Item.Magic, Item.Weapon, Item.Ammunition, Item.Money)
        for (gauges in listOf(second, third)) {
            assertEquals(always, gauges.draws(Pictures(emptyMap())))
            assertEquals(always + Item.Map, gauges.draws(Pictures(emptyMap(), hasStreets = true)))
        }
    }

    // The emulator's side has what he has seen of a level as the first of the pictures of Jak II, and a test there says so too.
    @Test fun aLevelOfJak2IsLoadedAgainAsHeExploresIt() {
        assertEquals(2, second.changing)
        assertEquals("with the map", 3, second.ofScene)
        assertEquals(78, second.painted(frame(Field.Unexplored to 77)))
        assertEquals("all of it seen, or the city", 1, second.painted(frame(Field.Unexplored to 0)))
        assertEquals("no map", 0, second.painted(frame(Field.Unexplored to -1)))
        assertEquals(0, third.changing)
        assertEquals(1, third.ofScene)
        assertEquals(0, third.painted(frame(Field.Unexplored to 77)))
        for (name in listOf("gun0", "gun11", "head", "darkhead", "marks")) assertTrue(name, second.stays(name) && third.stays(name))
        for (name in listOf("map", "ground", "seen", "level")) assertFalse(name, second.stays(name) || third.stays(name))
    }

    /** The map has several pixels to each step of his way. */
    @Test fun theMapShowsOnlyWhereHeHasBeen() {
        fun image(w: Int, h: Int, color: (Int) -> Int) = Bitmap.createBitmap(IntArray(w * h, color), w, h, Bitmap.Config.ARGB_8888)
        val plate = image(4, 4) { 5 }
        val ground = image(4, 4) { 0xff000000.toInt() or it }
        fun level(textures: Map<String, Bitmap>): List<Int> {
            val made = second.pictures(textures)
            assertEquals(setOf("map", "level"), made.keys)
            return IntArray(16).also { made.getValue("level").getPixels(it, 0, 4, 0, 0, 4, 4) }.map { it and 0xff }
        }
        val seen = image(2, 2) { if (it == 1 || it == 2) -1 else 0 }
        assertEquals(listOf(0, 0, 2, 3, 0, 0, 6, 7, 8, 9, 0, 0, 12, 13, 0, 0), level(mapOf("map" to plate, "ground" to ground, "seen" to seen)))
        assertEquals("not known yet", List(16) { 0 }, level(mapOf("map" to plate, "ground" to ground)))
        val city = mapOf("map" to plate)
        assertEquals("the city is there as it is", city, second.pictures(city))
    }

    @Test fun marksAreReadAsTheReaderWritesThem() {
        val v = GamePanelFrame()
        val at = Field.Points.ordinal + JakMark.AT + JakMark.SIZE
        v.values[at] = (-160 shl 16) or (24 and 0xffff)
        v.values[at + 1] = 0x12345640 or 26
        val sign = JakMark(v, 1)
        assertEquals(-10f, sign.x, 0f)
        assertEquals(1.5f, sign.y, 0f)
        assertEquals(26, sign.sign)
        assertEquals(0xff123456.toInt(), sign.color)
        assertTrue(sign.beyond && !sign.cone)

        v.values[at + 1] = (0x8f1 shl 20) or (359 shl 8) or 0x80 or 64
        val cone = JakMark(v, 1)
        assertTrue(cone.cone && !cone.beyond)
        assertEquals(359, cone.facing)
        assertEquals(64, cone.length)
        assertEquals(0x88ff11, cone.color)
    }
}
