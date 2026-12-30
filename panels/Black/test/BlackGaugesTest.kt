// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Test
import java.io.File

class BlackGaugesTest {
    private companion object {
        const val WEAPON_SIZE = 7
        const val FIRE_MODE = 14
        const val ROUNDS = 21
        const val OBJECTIVE = 27
        const val LEVEL = 43
        const val DIFFICULTY = 51
        const val COUNTS = 57
        const val PARTS = 62
    }

    /** A number in the emulator's header, which can be a sum or a product of others. */
    private fun value(name: String): Int {
        val sum = header.substringAfter(" $name = ").substringBefore(';')
        return sum.split(" + ").sumOf { product -> product.split(" * ").fold(1) { all, part -> all * (part.toIntOrNull() ?: value(part)) } }
    }

    private val header = generateSequence(File("").absoluteFile) { it.parentFile }
        .map { File(it, "panels/Black/Layout.h") }.first { it.isFile }.readText()

    private fun GamePanelFrame.put(index: Int, text: String) = text.toByteArray().forEachIndexed { i, b ->
        val at = Field.Points.ordinal + index + i / 4
        values[at] = values[at] or (b.toInt() and 0xff shl i % 4 * 8)
    }

    private fun weapon(loaded: Int, magazine: Int) =
        BlackWeapon(GamePanelFrame().also { it.values[Field.Points.ordinal] = loaded shl 16 or magazine }, 0)

    @Test fun thePageKnowsWhereTheReaderPutsThings() {
        assertEquals(WEAPON_SIZE, value("BLACK_WEAPON_SIZE"))
        assertEquals(FIRE_MODE, value("BLACK_FIRE_MODE"))
        assertEquals(ROUNDS, value("BLACK_ROUNDS"))
        assertEquals(OBJECTIVE, value("BLACK_OBJECTIVE"))
        assertEquals(LEVEL, value("BLACK_LEVEL"))
        assertEquals(DIFFICULTY, value("BLACK_DIFFICULTY"))
        assertEquals(COUNTS, value("BLACK_COUNTS"))
        assertEquals(BlackGauges.KINDS.size, value("BLACK_KINDS"))
        assertEquals(PARTS, value("BLACK_PARTS"))
        assertEquals("the last one", GamePanelFrame.POINT_COUNT, PARTS + 2)
        assertEquals(listOf(2, 4, 8), listOf("BLACK_HAS_SUPPRESSOR", "BLACK_SUPPRESSED", "BLACK_KIND_SHIFT").map(::value))
    }

    @Test fun aWeaponIsReadBackFromItsValues() {
        val frame = GamePanelFrame()
        frame.values[Field.Selected.ordinal] = 1
        frame.values[Field.Points.ordinal + WEAPON_SIZE] = 57 shl 16 or 60
        frame.values[Field.Points.ordinal + WEAPON_SIZE + 1] = 440 shl 16 or (14 shl 8) or 7
        frame.put(WEAPON_SIZE + 2, "fuzil de assalto é ab") // 22 bytes, of which 20 belong to it
        val weapon = BlackWeapon(frame, 1)
        assertEquals(listOf(57, 60, 440), listOf(weapon.loaded, weapon.magazine, weapon.spare))
        assertEquals(listOf(true, true, true), listOf(weapon.hasSuppressor, weapon.suppressed, weapon.inHand))
        assertEquals("weapon14", weapon.picture)
        assertEquals("FUZIL DE ASSALTO É ", weapon.name)
        val other = BlackWeapon(frame, 0)
        assertEquals("one whose name was not found", "WEAPON", other.name)
        assertEquals(listOf(false, false, false), listOf(other.hasSuppressor, other.suppressed, other.inHand))
    }

    @Test fun theBarsAreEmptyOnlyWithNothingInThem() {
        assertEquals(listOf(0, 1, 11, 22, 22), listOf(0, 1, 600, 1199, 1200).map { BlackGauges.stripes(it, 1200) })
        assertEquals("before a reading", 0, BlackGauges.stripes(0, 0))
        assertEquals(listOf(0, 1, 15, 29, 30), listOf(0, 1, 40, 79, 80).map { BlackGauges.lit(weapon(it, 80), 30) })
        assertEquals("before a reading", 0, BlackGauges.lit(weapon(0, 0), 0))
    }
}
