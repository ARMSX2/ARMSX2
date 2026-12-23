// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class AceCombatGaugesTest {
    private fun frame(vararg points: Pair<Int, Int>, order: Int = 0, marks: Int = 0) = GamePanelFrame().also {
        it.values[Field.Order.ordinal] = order
        it.values[Field.Nearby.ordinal] = marks
        for ((i, v) in points) it.values[Field.Points.ordinal + i] = v
    }

    private fun mark(right: Int, up: Int, kind: SkyMark, turn: Int, bits: Int) =
        right shl 21 or (up and 0x7ff shl 10) or (kind.ordinal shl 7) or (turn shl 3) or bits

    // The same values as in the test of the emulator's side, which packs them.
    @Test fun theCockpitIsUnpacked() {
        val sky = SkyReading(frame(0 to 0x41414d58, 2 to 0xffff1a64.toInt(), 3 to (-11000 shl 16 or 5000), 4 to (-11000 shl 16 or 3000), order = 6))
        assertEquals("XMAA", sky.weapon)
        assertEquals(listOf(100, 26), sky.pylons)
        assertArrayEquals(intArrayOf(-11000, 5000, -11000, 3000), sky.border)
        assertEquals("COVER", sky.order.label)
        assertTrue(sky.specialWeapons)
        assertEquals(WingOrder.None, SkyReading(frame()).order)
    }

    @Test fun aMarkIsUnpacked() {
        val sky = SkyReading(frame(5 to mark(-400, -200, SkyMark.HurtFoe, 12, 5), 6 to mark(520, 800, SkyMark.Beyond, SkyMark.BrokenFoe.ordinal, 0),
            7 to mark(0, 300, SkyMark.Missile, 4, 2), 8 to mark(1, 2, SkyMark.Frame, SkyMark.Wingman.ordinal, 0), marks = 4))
        val (foe, far, missile, frame) = sky.marks
        assertEquals(listOf(-400, -200), listOf(foe.right, foe.up))
        assertEquals(SkyMark.HurtFoe, foe.kind)
        assertEquals(270f, foe.turn)
        assertEquals(listOf(true, false, true, false), listOf(foe.onGround, foe.chosen, foe.goal, foe.beyond))
        assertEquals(listOf(520, 800), listOf(far.right, far.up))
        assertTrue(far.beyond)
        assertEquals("what waits there", SkyMark.BrokenFoe, far.kind)
        assertEquals(SkyMark.Missile, missile.kind)
        assertTrue(missile.chosen)
        assertFalse(missile.onGround)
        assertEquals("what is in it", SkyMark.Wingman, frame.kind)
        assertTrue(frame.frame)
    }

    @Test fun theRingsComeAfterTheMarks() {
        val f = frame(5 to mark(1, 2, SkyMark.Foe, 0, 0), 6 to (-300 shl 21 or (-20 and 0x7ff shl 10) or 900), marks = 1)
        f.values[Field.Rings.ordinal] = 1
        val ring = SkyReading(f).rings.single()
        assertEquals(listOf(-300, -20, 900), listOf(ring.right, ring.up, ring.radius))
    }

    @Test fun theTimeIsInMinutesAndSeconds() {
        assertEquals("9:24", AceCombatGauges.clock(56499))
        assertEquals("0:05", AceCombatGauges.clock(500))
        assertEquals("83:20", AceCombatGauges.clock(500000))
    }
}
