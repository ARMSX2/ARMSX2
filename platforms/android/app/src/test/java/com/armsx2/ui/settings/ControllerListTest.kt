// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.settings

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ControllerListTest {
    @Test
    fun aTouchScrollKeepsTheNextPadActionOnScreen() {
        val rows = ControllerList(2577)
        rows.keepVisible(120, 123)
        assertEquals(120, rows.index)
        assertTrue(rows.step(1))
        assertEquals(121, rows.index)
        rows.keepVisible(120, 123)
        assertEquals(121, rows.index)
        rows.keepVisible(72, 75)
        assertEquals(75, rows.index)
        assertTrue(rows.step(-1))
        assertEquals(74, rows.index)
    }

    @Test
    fun aSingleStopReachesEveryRowAndHandsOffAtBothEnds() {
        val nav = SettingsControllerNav
        val rows = ControllerList(2577)
        val chosen = mutableListOf<Int>()
        nav.pushLayer("test")
        try {
            nav.register("before", layer = "test")
            nav.register("rows", layer = "test", list = rows, onConfirm = { chosen.add(rows.index) })
            nav.register("after", layer = "test")
            nav.setPosition("before", 0f, 0f)
            nav.setPosition("rows", 0f, 80f)
            nav.setPosition("after", 0f, 480f)
            assertTrue(nav.selectById("before"))
            repeat(2577) { i ->
                assertTrue(nav.moveSpatial(0, 1))
                assertTrue(nav.isSelected("rows"))
                assertEquals(i, rows.index)
                if (i == 0 || i == 1288 || i == 2576) assertTrue(nav.confirm())
            }
            assertEquals(listOf(0, 1288, 2576), chosen)
            assertTrue(nav.moveSpatial(0, 1))
            assertTrue(nav.isSelected("after"))
            assertTrue(nav.moveSpatial(0, -1))
            assertEquals(2576, rows.index)
            nav.pushLayer("dialog")
            try {
                assertFalse(nav.moveSpatial(0, -1))
                assertFalse(nav.confirm())
            } finally {
                nav.popLayer("dialog")
            }
            assertTrue(nav.isSelected("rows"))
            repeat(2577) { assertTrue(nav.moveSpatial(0, -1)) }
            assertTrue(nav.isSelected("before"))
            nav.unregister("rows")
            assertTrue(nav.isSelected("before"))
        } finally {
            nav.unregister("before")
            nav.unregister("rows")
            nav.unregister("after")
            nav.popLayer("test")
        }
    }
}
