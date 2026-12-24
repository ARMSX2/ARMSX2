// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class NorrathGaugesTest {
    private val none = Pictures(emptyMap())

    private fun playing(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Health to 41, Field.Capacity to 80, Field.Magic to 12, Field.MagicCap to 25, Field.Level to 7, Field.Experience to 300,
            Field.ExperienceCap to 12300, Field.Money to 1234567, Field.Burden to 603, Field.BurdenCap to 95, Field.HealthPotions to 11,
            Field.ManaPotions to 3, Field.Reserve to 77, Field.Uncovered to 5, Field.Area to 99, *values,
        )) v.values[field.ordinal] = value
    }

    private fun drawn(v: GamePanelFrame, gauges: NorrathGauges = NorrathGauges()) = NotingPen(896f).also { it.page(gauges, v) }

    @Test fun whatHeHasIsThere() {
        val pen = drawn(playing())
        for (text in listOf("41/80", "12/25", "7", "12,000 to next level", "1,234,567", "60.3/95", "11", "3", "77")) assertTrue(text, pen.has(text))
        val without = drawn(playing(Field.Reserve to -1, Field.ExperienceCap to 0))
        assertFalse("he has no quiver", without.has("77") || without.has("-1"))
        assertFalse("the last level", without.texts.any { "level" in it.text })
        assertTrue("an empty one", drawn(playing(Field.Reserve to 0)).has("0"))
    }

    @Test fun aTapOnTheMapComesCloser() {
        val gauges = NorrathGauges()
        val pen = drawn(playing(), gauges)
        assertEquals(1, pen.places.size)
        assertTrue(pen.tap(400f, 300f, false))
        assertFalse("beside it", pen.tap(1100f, 300f, false))
        assertTrue("where there is no map", drawn(playing(Field.Uncovered to 0)).places.isEmpty())
    }

    /** On the whole map north is up, and the near one is turned like the game's own, with what is ahead on the screen above. */
    @Test fun theMapTurnsWithTheCamera() {
        val whole = SnowblindGauges.View(100f, 200f, 10f, 20f, 5f, 0f)
        assertEquals(listOf(100f, 200f), listOf(whole.across(10f, 20f), whole.down(10f, 20f)))
        assertEquals(listOf(110f, 185f), listOf(whole.across(12f, 23f), whole.down(12f, 23f)))
        // The camera looks to the east.
        val near = SnowblindGauges.View(100f, 200f, 10f, 20f, 5f, -90f)
        assertEquals(100f, near.across(12f, 20f), .01f)
        assertEquals("ahead is above", 190f, near.down(12f, 20f), .01f)
        assertEquals("the north is to the left", 85f, near.across(10f, 23f), .01f)
        assertEquals(200f, near.down(10f, 23f), .01f)
    }

    @Test fun aMarkComesOutOfOneNumber() {
        val gauges = NorrathGauges()
        val v = playing(Field.Nearby to 1)
        v.values[Field.Points.ordinal + 4] = (7 shl 28) or (15 shl 24) or (484 shl 12) or 328
        val mark = gauges.marks(v).single()
        assertEquals(listOf(7f, 1f, 30.25f, 20.5f), listOf(mark.kind.toFloat(), mark.clear, mark.east, mark.north))
        assertEquals("more than there is room for", 60, gauges.marks(playing(Field.Nearby to 1000)).size)
    }

    @Test fun aLongTextEndsWithDots() {
        fun wrap(text: String, most: Int) = SnowblindGauges.wrap(text, most) { it.length <= 12 }
        assertEquals(emptyList<String>(), wrap("", 3))
        assertEquals(listOf("one two", "threefourfive"), wrap("one two threefourfive", 3))
        assertEquals(listOf("one two", "three four"), wrap("one two\nthree four", 2))
        assertEquals(listOf("one two", "three..."), wrap("one two three four five", 2))
    }

    @Test fun theMapAndTheWordsComeAgain() {
        val gauges = NorrathGauges()
        val now = gauges.painted(playing())
        assertNotEquals(0, now)
        for (field in listOf(Field.Uncovered, Field.Words, Field.Area)) assertNotEquals(now, gauges.painted(playing(field to 77)))
        assertEquals(now, gauges.painted(playing(Field.Money to 5, Field.East to 5)))
        assertEquals("the two first ones", 6, gauges.changing)
        assertEquals(listOf("weapon", "other"), listOf("map", "words", "weapon", "other", "frame").filterNot(gauges::stays))
        assertEquals("the game keeps its map until there is one", setOf(Item.Health, Item.Magic, Item.Rank), gauges.draws(none))
    }
}
