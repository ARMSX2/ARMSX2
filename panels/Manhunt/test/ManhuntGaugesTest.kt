// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ManhuntGaugesTest {
    private fun page(v: GamePanelFrame) = NotingPen(800f).also { it.page(ManhuntGauges(), v) }

    @Test fun objectiveFollowsScreenAxes() {
        val v = ManhuntFrames.objective()
        val data = ManhuntFrame(v)
        assertEquals(-5000, data.right(0))
        assertEquals(2500, data.down(0))
        assertEquals(6, data.colour(0))
        val p = page(v)
        assertTrue(p.has("TEST SCENE"))
        assertTrue(p.has("CAM 1"))
        assertTrue(p.has("Club"))
        assertTrue(p.has("In shadow"))
        assertTrue(p.has("Quiet"))
        assertFalse(p.has("/"))
        val centre = p.shapes[4]
        val goal = p.shapes[2]
        assertEquals(-134f, (goal.left + goal.right - centre.left - centre.right) / 2, .01f)
        assertEquals(67f, (goal.top + goal.bottom - centre.top - centre.bottom) / 2, .01f)
    }

    @Test fun noHunterCaptionAfterLosingContactOrOnHardcore() {
        val hunter = ManhuntFrames.hunter()
        val p = page(hunter)
        assertTrue(p.has("Hunter unaware"))
        assertEquals(listOf(-90f), p.turns)
        hunter.values[Field.Points.ordinal + 37] = 0
        assertFalse(page(hunter).has("Hunter unaware"))
        val hard = ManhuntFrames.hunter()
        hard.values[Field.Shown.ordinal] = 0
        assertFalse(page(hard).has("Hunter unaware"))
        assertFalse(page(hard).has("Quiet"))
    }

    @Test fun hardcoreHasNoRadar() {
        val p = page(ManhuntFrames.revolver())
        assertEquals(listOf("CAM", "In light", "Revolver", "5/29"), p.texts.map { it.text })
        val (health, stamina) = p.shapes.take(6).chunked(3)
        for ((parts, fraction) in listOf(health to .8f, stamina to .84f)) {
            val (_, track, fill) = parts
            assertEquals(track.bottom, fill.bottom, .01f)
            assertEquals((track.bottom - track.top) * fraction, fill.bottom - fill.top, .01f)
        }
    }

    @Test fun changingWeaponsKeepsTheOtherPictures() {
        val gauges = ManhuntGauges()
        assertFalse(gauges.stays("weapon"))
        assertTrue(gauges.stays("mansneak"))
        assertTrue(gauges.stays("radar"))
        val mask = intArrayOf(0xff000000.toInt(), 0xff777777.toInt(), -1)
        gauges.recolour("weapon", mask)
        assertEquals(listOf(0, 119, 255), mask.map { it ushr 24 })
    }
}
