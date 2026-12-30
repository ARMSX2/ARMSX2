// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DarkCloud2GaugesTest {
    @Test fun floorFollowsThePlayerAndTheBagIsOneTapAway() {
        val pen = NotingPen(896f)
        val page = DarkCloud2Gauges()
        val v = DarkCloud2Frames.dungeon()
        page.sample(v, 0)
        pen.page(page, v)
        assertTrue(pen.has("Test floor") && pen.has("Floor 2"))
        assertEquals(listOf(45f), pen.turns)
        assertTrue(pen.tapOn("Follow Max"))
        pen.page(page, v)
        assertTrue(pen.has("Whole map"))
        assertTrue(pen.tapOn("Item"))
        pen.page(page, v)
        assertTrue(pen.has("Key") && pen.tapOn("Map"))
        pen.page(page, v)
        assertTrue(pen.has("Test floor"))
        v.values[Field.Selected.ordinal] = 143
        page.sample(v, 1)
        pen.page(page, v)
        assertTrue(pen.has("Another item"))
        v.values[Field.Selected.ordinal] = -1
        page.sample(v, 2)
        pen.page(page, v)
        assertTrue(pen.has("Test floor"))
    }

    @Test fun aGapDoesNotMoveLaterNamesOrMedalCounts() {
        val pen = NotingPen(896f)
        val page = DarkCloud2Gauges()
        val v = DarkCloud2Frames.bag()
        val data = DarkCloud2Frame(v)
        assertEquals(232, data.low(2))
        assertEquals(3, data.high(2))
        assertEquals(209, data.low(143))
        assertEquals(7, data.high(143))
        pen.page(page, v)
        assertTrue(pen.has("Case") && pen.has("0") && pen.has("999"))
        assertFalse(pen.has("Another item"))
        assertTrue(pen.tap(318f, pen.at(67f), false))
        pen.page(page, v)
        assertTrue(pen.has("Another item") && pen.has("2000"))
        assertFalse(pen.has("Key"))
        assertTrue(pen.tap(732f, pen.at(67f), false))
        pen.page(page, v)
        assertTrue(pen.has("Key"))
    }

    @Test fun onlyMovingTheGameCursorChangesThePageAfterATap() {
        val pen = NotingPen(1049f)
        val page = DarkCloud2Gauges()
        val v = DarkCloud2Frames.bag(143)
        assertTrue(page.sample(v, 0))
        pen.page(page, v)
        assertTrue(pen.has("2000"))
        assertTrue(pen.tap(732f, pen.at(67f), false))
        assertFalse(page.sample(v, 50))
        pen.page(page, v)
        assertTrue(pen.has("Key"))
        v.values[Field.Selected.ordinal] = 142
        assertTrue(page.sample(v, 100))
        pen.page(page, v)
        assertTrue(pen.has("2000"))
        page.reset()
        pen.page(page, DarkCloud2Frames.bag())
        assertTrue(pen.has("Key"))
    }
}
