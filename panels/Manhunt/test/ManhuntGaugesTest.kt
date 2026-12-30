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
        assertTrue(p.has("OBJECTIVES"))
        assertTrue(p.has("BAT"))
        assertFalse(p.has("/"))
        val centre = p.shapes[3]
        val goal = p.shapes[5]
        assertEquals(-159f, (goal.left + goal.right - centre.left - centre.right) / 2, .01f)
        assertEquals(79.5f, (goal.top + goal.bottom - centre.top - centre.bottom) / 2, .01f)
    }

    @Test fun hardcoreHasTheWeaponAndBarsOnly() {
        val p = page(ManhuntFrames.revolver())
        assertEquals(listOf("REVOLVER", "5", "/", "29", "HEALTH", "STAMINA"), p.texts.map { it.text })
        val (health, stamina) = p.shapes.takeLast(6).chunked(3)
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
