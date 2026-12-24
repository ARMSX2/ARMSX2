// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.EmuState
import com.armsx2.ui.memorycards.placeFolderCard
import java.io.File
import java.util.concurrent.CompletableFuture
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** The app ends some seconds after Exit when an achievement is still on its way, and can be used until then. */
class CanFinishTest {
    @get:Rule val cards = TemporaryFolder()

    /** From the start of a game until its thread has ended, which is longer than its state says. */
    private fun gameThread(runs: Boolean) = MainActivityRuntime::class.java.getDeclaredField("vmRunLoopActive")
        .apply { isAccessible = true }.setBoolean(null, runs)

    @After fun nothingIsLeft() {
        gameThread(false)
        MainActivityRuntime.eState.value = EmuState.STOPPED
        MainActivityRuntime.endDataRootChange()
    }

    /** A backup or a restore that is cut off leaves half of it. */
    @Test fun workOnTheDataFolderKeepsTheAppOpen() {
        assertTrue(MainActivityRuntime.canFinish())
        assertTrue(MainActivityRuntime.beginDataRootChange())
        assertFalse(MainActivityRuntime.canFinish())
        MainActivityRuntime.endDataRootChange()
        assertTrue(MainActivityRuntime.canFinish())
    }

    /** The game protects an import that begins while it runs, and only until it is closed. */
    @Test fun aMemoryCardImportThatBeganDuringAGameKeepsTheAppOpen() {
        MainActivityRuntime.eState.value = EmuState.PAUSED
        placeFolderCard(cards.root, "saves") {
            File(it, "_pcsx2_superblock").createNewFile()
            MainActivityRuntime.eState.value = EmuState.STOPPED
            // The import has a thread of its own.
            assertFalse(CompletableFuture.supplyAsync { MainActivityRuntime.canFinish() }.get())
        }
        assertTrue(MainActivityRuntime.canFinish())
    }

    @Test fun aGameKeepsTheAppOpen() {
        for (state in EmuState.entries) {
            MainActivityRuntime.eState.value = state
            assertEquals(state.name, state == EmuState.STOPPED, MainActivityRuntime.canFinish())
        }
        MainActivityRuntime.eState.value = EmuState.STOPPED
        gameThread(true)
        assertFalse(MainActivityRuntime.canFinish())
    }
}
