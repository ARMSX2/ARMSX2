// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.GodHandGauges.Content
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class GodHandGaugesTest {
    private companion object {
        const val MARKS_AT = 21
        const val WHEEL = 11
    }

    @Test fun thePageWaitsForTheNamesOfTheMoves() {
        val gauges = GodHandGauges()
        val v = GamePanelFrame()
        assertEquals("before any reading", Content.Nothing, gauges.content(false))
        assertFalse(gauges.sample(v, 1000))
        assertEquals("not the page without them, which would jump", Content.Nothing, gauges.content(false))
        assertEquals("until then the game shows its own", emptySet<Item>(), gauges.draws(Pictures(emptyMap())))
        assertEquals("as soon as they are there", Content.All, gauges.content(true))

        assertFalse(gauges.sample(v, 1000 + GodHandGauges.WAIT_MS - 1))
        assertTrue("the page does without them", gauges.sample(v, 1000 + GodHandGauges.WAIT_MS))
        assertEquals(Content.Gauges, gauges.content(false))
        assertEquals(
            setOf(Item.Health, Item.Adrenaline, Item.Rank, Item.Magic, Item.Money, Item.Map), gauges.draws(Pictures(emptyMap())),
        )
        assertEquals("they can still come", Content.All, gauges.content(true))

        gauges.reset()
        assertEquals("another start", Content.Nothing, gauges.content(false))
        assertFalse(gauges.sample(v, 90000))
        assertEquals(Content.Nothing, gauges.content(false))
    }

    @Test fun aMarkOfTheRadarIsUnpacked() {
        val v = GamePanelFrame()
        fun mark(right: Int, ahead: Int, strength: Int, kind: Int): List<Any> {
            v.values[Field.Points.ordinal + MARKS_AT + 1] = (right shl 21) or (ahead and 0x7ff shl 10) or (strength shl 4) or kind
            return HandMark(v, 1).let { listOf(it.right, it.ahead, it.strength, it.kind) }
        }
        assertEquals(listOf(1f, -1f, 63, 9), mark(1000, -1000, HandMark.FULL, 9))
        assertEquals(listOf(-.5f, .25f, 11, HandMark.STAR), mark(-500, 250, 11, 1))
        assertEquals(MARKS_AT, WHEEL + GodHandGauges.PLACES)
    }

    @Test fun aNameIsReadBackFromItsNumbers() {
        val names = FloatArray(12)
        for ((i, ch) in "Left Jab 1".withIndex()) {
            val at = 6 + i / 4
            names[at] = Float.fromBits(names[at].toRawBits() or (ch.code shl i % 4 * 8))
        }
        assertEquals("", GodHandGauges.name(names, 0))
        assertEquals("Left Jab 1", GodHandGauges.name(names, 1))
        assertEquals("not in the list", "", GodHandGauges.name(names, 2))
    }
}
