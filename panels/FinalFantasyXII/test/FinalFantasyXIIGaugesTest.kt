// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class FinalFantasyXIIGaugesTest {
    @Test fun showsTheRosterWhileWaitingForTheCurrentRoom() {
        val p = NotingPen(800f)
        val gauges = FinalFantasyXIIGauges()
        val field = FinalFantasyXIIFrames.party(4, 2)
        field.values[Field.Points.ordinal + 22] = 0x00800100
        assertEquals(listOf("map"), gauges.needed(field))
        p.page(gauges, field)
        assertEquals(3, p.texts.count { it.text == "G" })
        assertTrue(p.has("99999"))
        assertTrue(p.has("9999"))
        assertTrue(p.has("Vossler"))
        assertFalse(p.has("N"))
        assertFalse(p.has("ON"))
        assertFalse(gauges.stays("map"))
        assertTrue(gauges.stays("digits"))
        field.values[Field.Points.ordinal + 20] = 1 shl 23
        p.page(gauges, field)
        assertEquals(setOf(Item.Party), gauges.draws(p.pictures))
    }

    @Test fun theLeaderHasGambitsInOrderAndTwoIndependentSwitches() {
        val v = FinalFantasyXIIFrames.battle()
        val p = NotingPen(800f)
        val gauges = FinalFantasyXIIGauges()
        p.page(gauges, v)
        val text = p.texts.map { it.text }
        assertTrue(p.has("Penelo"))
        assertFalse(p.has("Vossler"))
        assertTrue(p.has("ON"))
        assertTrue(p.has("OFF"))
        assertTrue(p.has("Go"))
        assertTrue(gauges.draws(p.pictures).isEmpty())
        v.values[Field.Points.ordinal + 20] = 3 or (1 shl 22)
        p.page(gauges, v)
        assertEquals(setOf(Item.Goal), gauges.draws(p.pictures))
        assertTrue(text.indexOf("Foe") in 0 until text.indexOf("Ally"))
        assertTrue(text.indexOf("Hit") in 0 until text.indexOf("Cure"))
        v.values[Field.Points.ordinal + 4] = 5
        p.page(gauges, v)
        assertFalse(p.has("ON"))
        assertTrue(p.has("Cure"))
        v.values[Field.Points.ordinal + 20] = 0
        p.page(gauges, v)
        assertFalse(p.has("Cure"))
        assertFalse(p.has("Go"))
    }
}
