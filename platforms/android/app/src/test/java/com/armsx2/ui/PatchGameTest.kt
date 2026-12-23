package com.armsx2.ui

import com.armsx2.EmuState
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.patches.patchGame
import org.junit.After
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Test

/** Which game's files the patches and cheats screen works on. */
class PatchGameTest {
    private val running = gameWithSerial("SCUS-97472")
    private val chosen = gameWithSerial("SCUS-97481")

    @After
    fun stopped() {
        MainActivityRuntime.currentGame.value = null
        MainActivityRuntime.eState.value = EmuState.STOPPED
    }

    @Test
    fun theGlobalSettingsWorkOnTheRunningGame() {
        MainActivityRuntime.currentGame.value = running
        for (state in listOf(EmuState.RUNNING, EmuState.PAUSED)) {
            MainActivityRuntime.eState.value = state
            assertSame(running, patchGame(null))
        }
    }

    @Test
    fun withNoGameRunningTheyWorkOnNone() {
        assertNull(patchGame(null))
        MainActivityRuntime.currentGame.value = running // Not cleared yet after a stop.
        assertNull(patchGame(null))
    }

    @Test
    fun aGamesOwnSettingsWorkOnThatGame() {
        MainActivityRuntime.currentGame.value = running
        MainActivityRuntime.eState.value = EmuState.RUNNING
        assertSame(chosen, patchGame(chosen))
    }
}
