// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class JakGaugesTest {
    private companion object {
        const val MARKS_AT = 4 + 24
        const val MARK_SIZE = 2
    }

    private val second = PanelGame.Jak2.gauges!!()
    private val third = PanelGame.Jak3.gauges!!()

    private fun frame(vararg values: Pair<Field, Int>) = GamePanelFrame().also { for ((f, v) in values) it.values[f.ordinal] = v }

    @Test fun aTapOnTheMapChangesHowMuchOfItShows() {
        val withMap = frame(Field.Scene to 21)
        for (gauges in listOf(second, third)) {
            assertTrue(gauges.tapped(withMap, 300f, 500f))
            assertFalse("a hold", gauges.tapped(withMap, 300f, 500f, true))
            assertFalse("on the guns", gauges.tapped(withMap, 1000f, 500f))
            assertFalse("where there is no map", gauges.tapped(frame(), 300f, 500f))
        }
    }

    /** What he has around him turns, first and after a tap, and with it where a guard looks. All of the map stands still, and he turns and moves on it. */
    @Test fun whatIsAroundHimTurnsWithTheCamera() {
        fun view(gauges: GameGauges, turned: Int, east: Int = 0) = NotingPen(896f).also { pen ->
            val v = frame(Field.Scene to if (gauges === second) 21 else 1, Field.East to east, Field.Turned to turned, Field.Facing to 70, Field.Nearby to 2)
            val mark = Field.Points.ordinal + MARKS_AT
            v.values[mark] = (640 shl 16) or 320 // 40 pixels to the right of the middle and 20 below it
            v.values[mark + 1] = 38
            v.values[mark + MARK_SIZE + 1] = (200 shl 8) or 0x80 or 30 // a guard who looks to 200 degrees
            gauges.sample(v, 0)
            pen.page(gauges, v)
        }
        for (gauges in listOf(second, third)) {
            for (zoom in listOf("around", "close")) {
                assertTrue(zoom, movedAroundTheMiddle { view(gauges, it) } > 0)
                assertEquals(listOf(-30f, 170f, 40f), view(gauges, -300).turns)
                assertEquals("he stays in the middle at the edge of the map", listOf(-30f, 170f, 40f), view(gauges, -300, 25600).turns)
                assertTrue(gauges.tapped(frame(Field.Scene to 21), 300f, 500f))
            }
            assertEquals("all of it", listOf(0f, 200f, 70f), view(gauges, -300).turns)
            assertEquals(view(gauges, 0).shapes.toString(), view(gauges, -900).shapes.toString())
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
        assertEquals("all of it seen", 1, second.painted(frame(Field.Unexplored to 0, Field.Scene to 20)))
        assertEquals("the city", 0, second.painted(frame(Field.Unexplored to 0, Field.Scene to 21)))
        assertEquals("no map", 0, second.painted(frame(Field.Unexplored to -1)))
        assertEquals(0, third.changing)
        assertEquals(1, third.ofScene)
        assertEquals(0, third.painted(frame(Field.Unexplored to 77)))
        for (name in listOf("gun0", "gun11", "head", "darkhead", "marks")) assertTrue(name, second.stays(name) && third.stays(name))
        for (name in listOf("map", "ground", "seen", "level")) assertFalse(name, second.stays(name) || third.stays(name))
    }

    /** The map has several pixels to each step of his way. */
    @Test fun theMapShowsOnlyWhereHeHasBeen() {
        val level = IntArray(16) { it }
        JakGauges(third = false).cover(level, 4, intArrayOf(0, -1, -1, 0), 2)
        assertEquals(listOf(0, 0, 2, 3, 0, 0, 6, 7, 8, 9, 0, 0, 12, 13, 0, 0), level.toList())
        val city = mapOf("map" to Bitmap.createBitmap(4, 4, Bitmap.Config.ARGB_8888))
        assertEquals("the city is there as it is", city, second.pictures(city))
    }

    @Test fun marksAreReadAsTheReaderWritesThem() {
        val v = GamePanelFrame()
        val at = Field.Points.ordinal + MARKS_AT + MARK_SIZE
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
