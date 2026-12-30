// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class NocturneGaugesTest : FrameValues {
    @Test fun twoMembersInBattleOrder() {
        val v = frame(Field.Members to 2, Field.Selected to 1, Field.TurnIcons to 0x112)
            .put(0, 120 shl 16 or 76, 65 shl 16 or 14)
            .put(5, 108 shl 16 or 10, 48 shl 16).put(7, "Second")
        val data = NocturneFrame(v)
        assertEquals(2, data.full)
        assertEquals(1, data.flashing)
        assertEquals(NocturneFrame.PLAYER, data.side)
        assertEquals(76, data.health(0))
        assertEquals(120, data.maxHealth(0))
        assertEquals(0, data.magic(1))
        assertEquals(48, data.maxMagic(1))
        assertEquals('d'.code, data.letter(1, 5))
        val pen = NotingPen(896f)
        pen.page(NocturneGauges(), v)
        assertTrue(pen.has("PLAYER TURN"))
        assertEquals(2, pen.texts.count { it.text == "◆" })
        assertTrue(pen.has("½"))
        assertTrue(pen.texts.first { it.text == "Demi-fiend" }.y < pen.texts.first { it.text == "Second" }.y)
        assertTrue(pen.has("10") && pen.has("/ 108") && pen.has("0") && pen.has("/ 48"))
    }

    @Test fun soloAndHiddenTurnCounter() {
        val v = frame(Field.Members to 1, Field.Selected to -1, Field.TurnIcons to 0x202)
            .put(0, 30 shl 16 or 26, 12 shl 16 or 12)
        val pen = NotingPen(1049f)
        val gauges = NocturneGauges()
        pen.page(gauges, v)
        assertTrue(pen.has("ENEMY TURN"))
        assertTrue(pen.has("26") && pen.has("/ 30"))
        assertEquals(1, pen.texts.count { it.text == "HP" })
        assertFalse(pen.has("Demon"))
        v.values[Field.TurnIcons.ordinal] = 0
        pen.page(gauges, v)
        assertTrue(pen.has("PARTY"))
        assertFalse(pen.has("ENEMY TURN") || pen.has("PLAYER TURN") || pen.has("◆"))
    }
}
