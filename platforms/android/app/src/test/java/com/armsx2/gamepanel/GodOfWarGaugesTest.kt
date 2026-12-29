// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Test

class GodOfWarGaugesTest {
    @Test fun relicsAreReadInTheOrderOfTheReader() {
        val frame = GamePanelFrame()
        listOf(3, 3450, 3750, 5, 0, 0).forEachIndexed { i, value -> frame.values[Field.Points.ordinal + i] = value }
        val blades = Relic(frame, 0)
        assertEquals(listOf(3, 3450, 3750), listOf(blades.level, blades.missing, blades.cost))
        assertEquals(listOf(5, 0), Relic(frame, 1).let { listOf(it.level, it.cost) })
        assertEquals("not found yet", 0, Relic(frame, 2).level)
    }

    @Test fun theWeaponAndTheMagicAreInHand() {
        val frame = GamePanelFrame()
        fun inHand(weapon: Int, magic: Int): List<Int> {
            frame.values[Field.Selected.ordinal] = weapon
            frame.values[Field.Spell.ordinal] = magic
            return (0..5).filter { Relic(frame, it).inHand }
        }
        assertEquals(listOf(0, 5), inHand(0, 5))
        assertEquals(listOf(4), inHand(4, -1))
        assertEquals(emptyList<Int>(), inHand(-1, -1))
    }
}
