// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.content.ContextWrapper
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class GamePanelViewTest {
    @Test fun noViewTakesAChangeFromAnother() {
        val left = GamePanelView(ContextWrapper(null))
        val live = GamePanelView(ContextWrapper(null))
        repeat(3) {
            GamePanel.forget() // a change
            assertTrue(left.refresh())
            assertTrue(live.refresh())
            assertFalse(left.refresh())
            assertFalse(live.refresh())
        }
    }
}
