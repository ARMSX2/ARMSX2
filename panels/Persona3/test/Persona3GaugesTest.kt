// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class Persona3GaugesTest : FrameValues {
    @Test fun portraitsHaveNumbersAndNamesEvenBeforeLoading() {
        val v = frame(Field.Members to 3, Field.Selected to 1, Field.Scene to 0x251)
            .put(0, 123 shl 16 or 76, 84 shl 16 or 57)
            .put(4, 152 shl 16 or 31, 90 shl 16 or 63).put(6, "Second")
            .put(8, 100 shl 16 or 51, 80 shl 16).put(10, "Last")
        val data = Persona3Frame(v)
        assertEquals(0x251, data.lineup)
        assertEquals(31, data.health(1))
        assertEquals(152, data.maxHealth(1))
        assertEquals(0, data.spirit(2))
        assertEquals(80, data.maxSpirit(2))
        assertEquals('d'.code, data.letter(1, 5))
        val pen = NotingPen(896f)
        pen.page(Persona3Gauges(), v)
        assertEquals(3, pen.texts.count { it.text == "SP" })
        assertEquals(3, pen.texts.count { it.text == "HP" })
        assertTrue(pen.has("Leader") && pen.has("02") && pen.has("Last"))
        assertTrue(pen.has("0") && pen.has("/ 80"))
        assertTrue(pen.texts.first { it.text == "Second" }.y < pen.texts.first { it.text == "Last" }.y)
        assertFalse(pen.has("04"))
    }

    @Test fun soloHealthAndSpiritKeepTheirOwnRows() {
        val v = frame(Field.Members to 1, Field.Selected to -1)
            .put(0, 240 shl 16 or 220, 99 shl 16 or 38)
        val pen = NotingPen(1049f)
        pen.page(Persona3Gauges(), v)
        assertTrue(pen.has("/ 240") && pen.has("/ 99"))
        assertTrue(pen.texts.first { it.text == "220" }.y < pen.texts.first { it.text == "38" }.y)
        assertFalse(pen.has("02"))
    }
}
