// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.config.FakeSharedPreferences
import com.armsx2.ui.InGameScreen
import com.armsx2.ui.WindowImpl
import com.armsx2.ui.common.GlobalConfirm
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/** The question about closing a game, when another game is launched, and what it can be asked on top of. */
class LaunchQuestionTest {
    private var answers = 0

    @Before fun aQuestionIsUp() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        GlobalConfirm.ask("Close the game?", "", onDismiss = { answers++ }) { answers++ }
    }

    @After fun nothingIsLeft() {
        GlobalConfirm.dismiss()
        WindowImpl.inGameScreen.value = null
        WindowImpl.overlayVisible.value = false
    }

    @Test fun aLaunchTakesTheQuestionAwayUnanswered() {
        MainActivityRuntime.launchGame("content://games/other")
        assertNull(GlobalConfirm.pending.value)
        assertEquals(0, answers)
    }

    @Test fun aLaunchOfNothingLeavesIt() {
        MainActivityRuntime.launchGame("")
        assertNotNull(GlobalConfirm.pending.value)
    }

    /** Cancel lets the game run again only with none of these under the question. */
    @Test fun aMenuOrAScreenOfItCoversTheGame() {
        assertFalse(WindowImpl.screenCovers)
        WindowImpl.inGameScreen.value = InGameScreen.Settings
        assertTrue(WindowImpl.screenCovers)
        WindowImpl.inGameScreen.value = null
        WindowImpl.overlayVisible.value = true
        assertTrue(WindowImpl.screenCovers)
    }
}
