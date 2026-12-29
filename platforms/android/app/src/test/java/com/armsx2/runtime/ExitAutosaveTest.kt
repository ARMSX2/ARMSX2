// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.EmuState
import com.armsx2.bugreport.GameControl
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/** The autosave before a game closes: what is waited for, and when the game may be shut down. */
class ExitAutosaveTest {
    private var clock = 0L

    /** A game whose card stays busy for [busyMs] of its own time, which passes only while it runs. */
    private inner class Game(var paused: Boolean, var busyMs: Long = 0, val saveWorks: Boolean = true) : GameControl {
        var tries = 0
        var saved = false
        var everRan = !paused

        fun save(): Boolean {
            tries++
            saved = saveWorks && busyMs == 0L
            return saved
        }

        fun sleep(ms: Long) {
            clock += ms
            if (!paused && busyMs != FOREVER) busyMs = maxOf(0, busyMs - ms)
        }

        override fun isPaused() = paused
        override fun resume() { paused = false; everRan = true }
        override fun pause() { paused = true }
        override fun awaitRunning(timeoutMs: Long) = true
        override fun awaitPaused(timeoutMs: Long) = true
    }

    private fun close(game: Game, restarting: () -> Boolean = { false }, core: () -> CoreState = { CoreState.RUNNING }) = ExitAutosave.run(
        save = game::save,
        memcardBusy = { game.busyMs != 0L },
        control = game,
        restarting = restarting,
        core = core,
        now = { clock },
        sleep = game::sleep,
    )

    @Test
    fun aStateSavedAtOnceClosesTheGameWithoutRunningIt() {
        val game = Game(paused = true)
        assertEquals(ExitAutosave.CLOSE, close(game))
        assertTrue(game.saved)
        assertFalse(game.everRan)
        assertEquals(0L, clock)
    }

    @Test
    fun aCardWrittenJustBeforeTheMenuOpenedIsWaitedFor() {
        // 300 frames of a 50 Hz game.
        val game = Game(paused = true, busyMs = 6_000)
        assertEquals(ExitAutosave.CLOSE, close(game))
        assertTrue(game.saved)
    }

    @Test
    fun aGameThatWasRunningIsWaitedForToo() {
        val game = Game(paused = false, busyMs = 6_000)
        assertEquals(ExitAutosave.CLOSE, close(game))
        assertTrue(game.saved)
    }

    @Test
    fun aGameFarBelowFullSpeedIsWaitedForAsWell() {
        // 300 frames of a 50 Hz game at a quarter of its speed.
        val game = Game(paused = true, busyMs = 24_000)
        assertEquals(ExitAutosave.CLOSE, close(game))
        assertTrue(game.saved)
    }

    @Test
    fun aGameThatNeverStopsWritingItsCardStaysOpenAndIsHeld() {
        val game = Game(paused = true, busyMs = FOREVER)
        assertEquals(ExitAutosave.CARD_BUSY, close(game))
        assertFalse(game.saved)
        assertTrue(game.paused)
        assertTrue("waited $clock ms", clock in 30_000L..31_000L)
    }

    @Test
    fun aSaveThatFailsForAnotherReasonLeavesTheGameOpenAndStill() {
        val game = Game(paused = true, saveWorks = false)
        assertEquals(ExitAutosave.FAILED, close(game))
        assertEquals(1, game.tries)
        assertFalse(game.everRan)
    }

    @Test
    fun aSaveThatFailsOnceTheCardIsFreeLeavesTheGameOpen() {
        val game = Game(paused = true, busyMs = 1_000, saveWorks = false)
        assertEquals(ExitAutosave.FAILED, close(game))
        assertEquals(2, game.tries)
        assertTrue(game.paused)
    }

    @Test
    fun aGameThatIsGoneIsClosedThoughNothingWasSaved() {
        assertEquals(ExitAutosave.CLOSE, close(Game(paused = false, saveWorks = false), core = { CoreState.SHUTDOWN }))
    }

    @Test
    fun anotherLaunchEndsTheWaitAndClosesTheGame() {
        val game = Game(paused = true, busyMs = FOREVER)
        assertEquals(ExitAutosave.CLOSE, close(game, restarting = { clock >= 1_000 }))
        assertTrue("waited $clock ms", clock in 1_000L..1_100L)
        assertFalse(game.saved)
    }

    @Test
    fun theBiosAndAGsDumpHaveNoSaveStates() {
        assertTrue(ExitAutosave.canSave("SLUS-21621 (A422BB13)", arcade = false, dump = false))
        assertTrue(ExitAutosave.canSave("NM00012 (00000000)", arcade = true, dump = false))
        assertFalse(ExitAutosave.canSave("20040614-100909 (00000000)", arcade = false, dump = false))
        assertFalse(ExitAutosave.canSave(" (00000000)", arcade = true, dump = false))
        assertFalse(ExitAutosave.canSave("SLUS-21621 (A422BB13)", arcade = false, dump = true))
    }

    @Test
    fun aGameThatPowersOffDuringTheWaitIsClosed() {
        val game = Game(paused = true, busyMs = FOREVER)
        assertEquals(ExitAutosave.CLOSE, close(game, core = { if (clock < 1_000) CoreState.RUNNING else CoreState.STOPPING }))
        assertTrue("waited $clock ms", clock in 1_000L..1_100L)
        assertFalse(game.saved)
    }

    @Test
    fun aHeldGameIsNotOneThatEnds() {
        val game = Game(paused = true, busyMs = FOREVER)
        assertEquals(ExitAutosave.CARD_BUSY, close(game, core = { if (game.paused) CoreState.PAUSED else CoreState.RUNNING }))
    }

    /** A homebrew disc whose program is not named like a serial. */
    @Test
    fun aDiscWithoutASerialHasNoSaveStates() {
        assertFalse(ExitAutosave.canSave(" (A422BB13)", arcade = false, dump = false))
    }

    @Test
    fun thePlayerIsAskedAboutAGameThatIsStillThere() {
        assertTrue(ExitAutosave.canAsk(stopping = false, app = EmuState.RUNNING, core = CoreState.RUNNING))
        assertTrue(ExitAutosave.canAsk(stopping = false, app = EmuState.PAUSED, core = CoreState.PAUSED))
        assertFalse(ExitAutosave.canAsk(stopping = true, app = EmuState.RUNNING, core = CoreState.RUNNING))
        assertFalse(ExitAutosave.canAsk(stopping = false, app = EmuState.STOPPED, core = CoreState.SHUTDOWN))
        assertFalse(ExitAutosave.canAsk(stopping = false, app = EmuState.RUNNING, core = CoreState.SHUTDOWN))
        assertFalse(ExitAutosave.canAsk(stopping = false, app = EmuState.RUNNING, core = CoreState.STOPPING))
    }

    @Test
    fun anOpenGameIsSavedWhenTheAppGoesOutOfSight() {
        fun save(isBack: Boolean = false, core: CoreState = CoreState.PAUSED, hardcore: Boolean = false, toBeLoaded: Boolean = false) =
            ExitAutosave.saveOutOfSight(isBack, core, hardcore, toBeLoaded)
        assertTrue(save())
        assertTrue("the pause has not reached the core yet", save(core = CoreState.RUNNING))
        assertFalse("the player is back", save(isBack = true))
        assertFalse("hardcore mode loads no state", save(hardcore = true))
        assertFalse("the place he left is still to be loaded", save(toBeLoaded = true))
        for (core in listOf(CoreState.SHUTDOWN, CoreState.INITIALIZING, CoreState.STOPPING))
            assertFalse("$core", save(core = core))
    }

    private companion object {
        const val FOREVER = -1L
    }
}
