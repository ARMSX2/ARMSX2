// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class DarkAllianceGaugesTest {
    private val both = listOf(false, true)

    private fun playing(vararg values: Pair<Field, Int>) = GamePanelFrame().also { v ->
        for ((field, value) in listOf(
            Field.Health to 41, Field.Capacity to 80, Field.Magic to 12, Field.MagicCap to 25, Field.Level to 7, Field.Experience to 300,
            Field.ExperienceCap to 12300, Field.Money to 1234567, Field.Burden to 603, Field.BurdenCap to 95, Field.HealthPotions to 11,
            Field.ManaPotions to 3, Field.Reserve to 77, Field.Uncovered to 5, Field.Area to 99, *values,
        )) v.values[field.ordinal] = value
    }

    private fun drawn(v: GamePanelFrame, gauges: DarkAllianceGauges) = NotingPen(896f).also { it.page(gauges, v) }

    @Test fun whatHeHasIsThere() {
        for (second in both) {
            val gauges = DarkAllianceGauges(second)
            val pen = drawn(playing(), gauges)
            for (text in listOf("41/80", "12/25", "7", "12,000 to next level", "1,234,567", "60.3/95", "11", "3", "77")) assertTrue(text, pen.has(text))
            val without = drawn(playing(Field.Reserve to -1, Field.ExperienceCap to 0), gauges)
            assertFalse("he has no quiver", without.has("77") || without.has("-1"))
            assertFalse("the last level", without.texts.any { "level" in it.text })
        }
    }

    @Test fun aTapOnTheMapComesCloser() {
        for (second in both) {
            val pen = drawn(playing(), DarkAllianceGauges(second))
            assertEquals("only the map", 1, pen.places.size)
            assertTrue(pen.tap(400f, 300f, false))
            assertTrue("where there is no map", drawn(playing(Field.Uncovered to 0), DarkAllianceGauges(second)).places.isEmpty())
        }
    }

    @Test fun theMapAndTheWordsComeAgain() {
        for (second in both) {
            val gauges = DarkAllianceGauges(second)
            val now = gauges.painted(playing())
            for (field in listOf(Field.Uncovered, Field.Words, Field.Area)) assertNotEquals(now, gauges.painted(playing(field to 77)))
            assertEquals(now, gauges.painted(playing(Field.Money to 5, Field.East to 5)))
            assertEquals("the two first ones", 6, gauges.changing)
            assertTrue("nothing comes from the disc", listOf("map", "words", "sword", "frame0").all(gauges::stays))
            assertEquals("the game keeps its map until there is one", setOf(Item.Health, Item.Magic, Item.Rank), gauges.draws(Pictures(emptyMap())))
        }
    }
}
