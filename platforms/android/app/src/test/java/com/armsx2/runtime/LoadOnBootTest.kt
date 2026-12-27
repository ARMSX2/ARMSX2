// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import android.os.Handler
import com.armsx2.EmuState
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.ui.gameWithSerial
import java.io.ByteArrayOutputStream
import java.io.PrintStream
import java.util.concurrent.ConcurrentLinkedQueue
import java.util.concurrent.ExecutorService
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/**
 * The state that is loaded at the start of a game waits until the game shows a picture. A game that shows none is given up
 * after 60 looks at it, 15 seconds.
 */
class LoadOnBootTest {
    private val waiting = ConcurrentLinkedQueue<Runnable>()

    private fun field(name: String) = MainActivityRuntime::class.java.getDeclaredField(name).apply { isAccessible = true }
    private fun outOfSight(away: Boolean) = field("outOfSight").setBoolean(null, away)

    /** Until then the game is in its opening, and is not autosaved when the app goes out of sight. */
    private fun stillToBeLoaded() = field("loadsOnBoot").getBoolean(null)

    private fun look(times: Int) = repeat(times) { waiting.poll()?.run() }

    @Before fun aGameStarts() {
        Handler.posted = waiting
        MainActivityRuntime.eState.value = EmuState.RUNNING
        MainActivityRuntime.pendingAutoLoadOnBoot = true
        MainActivityRuntime.onVmRunning()
    }

    @After fun nothingIsLeft() {
        MainActivityRuntime.eState.value = EmuState.STOPPED
        look(1)
        Handler.posted = null
        outOfSight(false)
        MainActivityRuntime.pendingAutoLoadOnBoot = false
    }

    @Test fun aGameThatShowsNoPictureIsGivenUp() {
        look(59)
        assertTrue(stillToBeLoaded())
        look(1)
        assertFalse(stillToBeLoaded())
    }

    @Test fun theTimeThePlayerIsAwayDoesNotCount() {
        look(30)
        outOfSight(true)
        look(100)
        assertTrue(stillToBeLoaded())
        outOfSight(false)
        look(29)
        assertTrue(stillToBeLoaded())
        look(1)
        assertFalse(stillToBeLoaded())
    }

    @Test fun theTimeTheGameIsPausedDoesNotCount() {
        MainActivityRuntime.eState.value = EmuState.PAUSED
        look(100)
        assertTrue(stillToBeLoaded())
        MainActivityRuntime.eState.value = EmuState.RUNNING
        look(59)
        assertTrue(stillToBeLoaded())
        look(1)
        assertFalse(stillToBeLoaded())
    }

    /** From the menu, say. The state that waits would be loaded over it. */
    @Test fun aStateThePlayerLoadsHimselfStays() {
        MainActivityRuntime.eState.value = EmuState.PAUSED
        look(10)
        MainActivityRuntime.onStateLoaded()
        MainActivityRuntime.eState.value = EmuState.RUNNING
        look(3)
        assertFalse(stillToBeLoaded())
        assertTrue(waiting.isEmpty())
    }

    @Test fun theNextGameDoesNotGetTheState() {
        field("quickStateSession").set(null, Any())
        look(1)
        assertFalse(stillToBeLoaded())
        assertTrue(waiting.isEmpty())
    }

    /** What a stop says that it does about the autosave. */
    private fun stop(saveAutosave: Boolean, forAllGames: Boolean = true, ofTheGame: Boolean? = null): String {
        MainActivityRuntime.prefs = FakeSharedPreferences().apply { edit().putBoolean("autoSaveOnExit", forAllGames).apply() }
        AutoSaveOnExit.setOfGame("SLUS-20001", ofTheGame)
        val log = ByteArrayOutputStream()
        val out = System.out
        System.setOut(PrintStream(log))
        try {
            MainActivityRuntime.stop(saveAutosave)
            // Without the core the stop ends after its first words.
            (field("vmStopControl").get(null) as ExecutorService).submit {}.get()
        } finally {
            System.setOut(out)
            field("vmStopInProgress").setBoolean(null, false)
        }
        return "$log".lineSequence().single { "begin saveAutosave=" in it }.substringAfter("begin ").substringBefore(" restart")
    }

    /** It would be the newest autosave, in place of the one the player left. */
    @Test fun theOpeningIsNotAutosavedWhenTheGameIsClosed() {
        assertEquals("saveAutosave=false forced=false", stop(saveAutosave = false))
        // Save State & Exit is the player's own wish.
        assertEquals("saveAutosave=true forced=true", stop(saveAutosave = true))
        look(60)
        assertFalse(stillToBeLoaded())
        assertEquals("saveAutosave=true forced=false", stop(saveAutosave = false))
    }

    @Test fun closingGoesByTheGamesOwnChoice() {
        look(60)
        MainActivityRuntime.currentGame.value = gameWithSerial("SLUS-20001")
        try {
            assertEquals("saveAutosave=false forced=false", stop(saveAutosave = false, forAllGames = true, ofTheGame = false))
            assertEquals("saveAutosave=true forced=true", stop(saveAutosave = true, forAllGames = true, ofTheGame = false))
            assertEquals("saveAutosave=true forced=false", stop(saveAutosave = false, forAllGames = false, ofTheGame = true))
            MainActivityRuntime.currentGame.value = gameWithSerial("SLUS-20002")
            assertEquals("saveAutosave=false forced=false", stop(saveAutosave = false, forAllGames = false, ofTheGame = true))
        } finally {
            MainActivityRuntime.currentGame.value = null
        }
    }

    /** With a game to save, it asks the core, which a JVM test does not have. */
    @Test fun theOpeningIsNotAutosavedWhenTheAppEnds() {
        MainActivityRuntime.prefs = FakeSharedPreferences().apply { edit().putBoolean("autoSaveOnExit", true).apply() }
        val save = MainActivityRuntime.Companion::class.java.getDeclaredMethod("autosaveBeforeFinish").apply { isAccessible = true }
        fun asksTheCore() = runCatching { save.invoke(MainActivityRuntime) }.isFailure
        assertFalse(asksTheCore())
        look(60)
        assertTrue(asksTheCore())
    }

    @Test fun aGameThatIsClosedWhileThePlayerIsAwayIsGivenUp() {
        outOfSight(true)
        look(1)
        MainActivityRuntime.eState.value = EmuState.STOPPED
        look(1)
        assertFalse(stillToBeLoaded())
    }
}
