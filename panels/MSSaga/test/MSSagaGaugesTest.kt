// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class MSSagaGaugesTest : FrameValues {
    @Test fun nameEndsBeforeLevelAndEnergy() {
        val v = MSSagaFrames.usual().last().second
        val data = MSSagaFrame(v)
        assertEquals("Test Mobile Suit X", data.suit(5))
        assertEquals(99, data.level(5))
        assertEquals(9, data.energy(0))
        val pen = NotingPen(896f)
        pen.page(MSSagaGauges(), v)
        assertTrue(pen.has("Twelve Pilot") && pen.has("Test Mobile Suit X"))
        assertEquals(9, data.energy(5))
        assertEquals(6, pen.texts.count { it.text == "EN" })
        assertEquals(6, pen.texts.count { it.text == "9" })
        assertEquals(6, pen.texts.count { it.text == "Lv" })
        assertEquals(6, pen.texts.count { it.text == "99" })
    }

    @Test fun reserveEnergyUsesBothWordsWithoutChangingPortraits() {
        val v = frame(Field.Members to 6, Field.Face to 0x542130)
            .put(62, 0x02030404, 0x0203)
        val data = MSSagaFrame(v)
        assertEquals(listOf(0, 3, 1, 2, 4, 5), (0..5).map { data.portrait(it) })
        assertEquals(listOf(4, 4, 3, 2, 3, 2), (0..5).map { data.energy(it) })
        val pen = NotingPen(896f)
        pen.page(MSSagaGauges(), v)
        val energy = pen.texts.zipWithNext().filter { it.first.text == "EN" }.map { it.second.text }
        assertEquals(listOf("4", "4", "3", "2", "3", "2"), energy)
    }

    @Test fun onePilotNoHealth() {
        val v = frame(Field.Members to 1, Field.Money to 5721)
            .put(0, 314 shl 16, 40 shl 16 or 16).put(2, "Pilot").put(5, "Suit").put(60, 9, 0, 4)
        val pen = NotingPen(1049f)
        pen.page(MSSagaGauges(), v)
        for (s in listOf("5721", "Pilot", "Suit", "0", "/314", "16", "/40", "EN", "4", "Lv", "9"))
            assertTrue(pen.has(s))
        assertEquals(1, pen.texts.count { it.text == "HP" })
    }
}
