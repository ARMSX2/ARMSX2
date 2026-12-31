// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class JakAndDaxterFrameTest {
    @Test fun progressAndGoalsStaySeparate() {
        val raw = GamePanelFrame()
        raw.values[Field.Points.ordinal + 4] = 20
        raw.values[Field.Points.ordinal + 5] = 0x444e4153
        raw.values[Field.Points.ordinal + 37] = 0x4e45504f
        val data = JakAndDaxterFrame(raw)
        assertEquals(20, data.gate)
        assertEquals("SAND", data.area)
        assertEquals("OPEN", data.objective(2))
        assertEquals("", data.objective(1))
    }

    @Test fun onlyReplacedCollectiblesLeaveTheGameScreen() {
        val page = JakAndDaxterGauges()
        fun withPictures(vararg names: String) =
            page.draws(Pictures(emptyMap(), known = names.associateWith { floatArrayOf(1f) }))
        assertEquals(emptySet<Item>(), withPictures("fly", "orb", "cell", "orbit"))
        assertEquals(setOf(Item.Money), withPictures("letters", "orb", "cell"))
        assertEquals(setOf(Item.Money, Item.Goal, Item.Score), withPictures("letters", "orb", "cell", "orbit", "fly"))
    }

    @Test fun aReadyRouteKeepsItsNameOnlyUntilCleared() {
        val page = JakAndDaxterGauges()
        val pen = NotingPen(896f)
        val raw = JakAndDaxterFrames.usual()[1].second
        pen.page(page, raw)
        assertTrue(pen.has("FIRE CANYON"))
        assertFalse(pen.has("TOTAL ORBS"))
        raw.values[Field.Points.ordinal + 3] = 20
        pen.page(page, raw)
        assertTrue(pen.has("FIRE CANYON READY"))
        raw.values[Field.Points.ordinal + 4] = 0
        pen.page(page, raw)
        assertTrue(pen.has("POWER CELLS"))
        assertFalse(pen.has("FIRE CANYON READY"))
        pen.page(page, JakAndDaxterFrames.usual()[0].second)
        assertTrue(pen.has("480/2000"))
        assertTrue(pen.has("39/112"))
    }
}
