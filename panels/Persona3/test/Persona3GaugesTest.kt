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
        assertTrue(pen.texts.first { it.text == "Second" }.left < pen.texts.first { it.text == "Last" }.left)
        assertFalse(pen.has("04"))
        assertTrue(pen.has("No target"))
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

    @Test fun threeMatchingTargetsShareANameAndKeepTheirOwnKnockdownMarkers() {
        val v = frame(Field.Members to 1, Field.Selected to 0)
            .put(0, 100 shl 16 or 32, 82 shl 16 or 14)
            .put(16, 0x107).put(17, "Shadow").put(22, "Shadow").put(27, "Shadow")
        val pen = NotingPen(896f)
        pen.page(Persona3Gauges(), v)
        assertTrue(pen.has("A") && pen.has("B") && pen.has("C"))
        assertEquals(1, pen.texts.count { it.text == "Shadow" })
        assertEquals(1, pen.texts.count { it.text == "DOWN" })
        assertEquals(2, pen.texts.count { it.text == "Standing" })
        assertTrue(pen.has("Unknown"))
        v.put(16, 5).put(27, 0, 0).put(27, "Other")
        pen.page(Persona3Gauges(), v)
        assertTrue(pen.has("Shadow") && pen.has("Other") && pen.has("C"))
        assertFalse(pen.has("B") || pen.has("DOWN"))
    }

    @Test fun typeStartsAfterTheSpace() {
        val grid = Persona3Gauges().gameFont.places as GameFont.Grid
        assertEquals('!', grid.characters[0])
        assertEquals('/', grid.characters[14])
        assertEquals('0', grid.characters[15])
        assertEquals('A', grid.characters[32])
        assertEquals('a', grid.characters[64])
    }
}
