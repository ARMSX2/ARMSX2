// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class FinalFantasyXIIGaugesTest {
    @Test fun leadershipAndGambitsFollowTheIndividualRows() {
        val p = NotingPen(800f)
        val gauges = FinalFantasyXIIGauges()
        val battle = FinalFantasyXIIFrames.party(4, 1)
        p.page(gauges, battle)
        val texts = p.texts.map { it.text }
        assertEquals(3, texts.count { it == "G" })
        assertEquals(1, texts.count { it == "LEADER" })
        assertTrue(texts.indexOf("LEADER") in texts.indexOf("Penelo") until texts.indexOf("Vaan"))
        assertTrue(p.has("99999"))
        assertTrue(p.has("9999"))
        assertTrue(p.has("Vossler"))
        assertTrue(p.has("GUEST"))
        assertEquals(listOf("guest"), gauges.needed(battle))
        val field = FinalFantasyXIIFrames.party(3, 0)
        p.page(gauges, field)
        assertFalse(p.has("GUEST"))
        assertFalse(p.has("Vossler"))
        assertTrue(gauges.needed(field).isEmpty())
    }

    @Test fun marksFullChargeAndLeavesIdleActionsBlank() {
        val v = FinalFantasyXIIFrames.party(3, 1)
        val data = FinalFantasyXIIFrame(v)
        assertEquals(1000, data.charge(0))
        assertEquals(440, data.charge(1))
        assertEquals(-1, data.charge(2))
        val p = NotingPen(800f)
        p.page(FinalFantasyXIIGauges(), v)
        val tracks = p.shapes.filter { it.left == 58f }
        assertEquals(4, tracks.size)
        assertEquals(tracks[0].right, tracks[1].right, .01f)
        assertEquals(456f * .44f, tracks[3].right - tracks[3].left, .01f)
    }
}
