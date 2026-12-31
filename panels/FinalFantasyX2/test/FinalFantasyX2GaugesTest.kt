// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class FinalFantasyX2GaugesTest {
    @Test fun liveStatsAndTheDresspherePreviewStaySeparate() {
        val frame = FinalFantasyX2Frames.pair()
        val data = FinalFantasyX2Frame(frame)
        assertEquals(2, data.nodes)
        assertEquals(10, data.job(data.cursor))
        assertEquals(1, data.dress(0))
        assertEquals(99999, data.hp(0))
        assertEquals(750, data.previewHp)
        assertEquals(2, data.paths(0))
        assertTrue(data.casting(2))
        val pen = NotingPen(896f)
        pen.page(FinalFantasyX2Gauges(), frame)
        assertTrue(pen.has("99999/99999"))
        assertTrue(pen.has("Fira"))
        assertTrue(pen.texts.any { "White Mage" in it.text && "750/940" in it.text })
    }

    @Test fun anIncompleteGridDoesNotAnnounceASpecial() {
        val frame = FinalFantasyX2Frames.opening()
        val data = FinalFantasyX2Frame(frame)
        assertEquals(0, data.job(1))
        assertEquals(4, data.job(data.current))
        assertFalse(data.special)
        val pen = NotingPen(800f)
        pen.page(FinalFantasyX2Gauges(), frame)
        assertTrue(data.crossed(2))
        assertTrue(pen.has("Thief"))
        assertTrue(pen.has("Test Grid"))
        assertTrue(pen.has("1/2"))
        assertFalse(pen.has("Full Throttle"))
        assertTrue(FinalFantasyX2Gauges().draws(Pictures(emptyMap())).isEmpty())
    }
}
