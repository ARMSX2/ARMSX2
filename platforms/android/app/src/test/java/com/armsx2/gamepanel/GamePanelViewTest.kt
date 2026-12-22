// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.content.ContextWrapper
import android.view.View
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

    @Test fun theGaugesAreOnTheScreenWhileTheyAreVisibleAndTheDisplayIsOn() {
        val view = GamePanelView(ContextWrapper(null))
        view.onScreenStateChanged(View.SCREEN_STATE_ON)
        assertFalse("before they are visible", GamePanel.onScreen)
        view.onVisibilityAggregated(true)
        assertTrue(GamePanel.onScreen)
        view.onScreenStateChanged(View.SCREEN_STATE_OFF)
        assertFalse("the display is off", GamePanel.onScreen)
        view.onVisibilityAggregated(false)
        view.onVisibilityAggregated(true)
        assertFalse("visible again, but the display is still off", GamePanel.onScreen)
        view.onScreenStateChanged(View.SCREEN_STATE_ON)
        assertTrue(GamePanel.onScreen)
        view.onVisibilityAggregated(false)
        assertFalse("the other page", GamePanel.onScreen)
    }
}
