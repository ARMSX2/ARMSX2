// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.runtime

import com.armsx2.EmuState
import com.armsx2.LaunchExtras
import com.armsx2.config.FakeSharedPreferences
import com.armsx2.ui.gameWithSerial
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

/** What the app knows about the running game changes with the start of another, and not before that is accepted. */
class RefusedLaunchTest {
    /** A playlist outside every games folder: the app cannot reach its discs, so its start is refused. */
    private val refused = "content://games/other.m3u"
    private val accepted = "content://games/other"

    private val other = gameWithSerial("SLUS-20002")
    private val otherExtras = LaunchExtras.Extras(pine = true, pineSlot = 28002)

    @Before fun aGameRuns() {
        MainActivityRuntime.prefs = FakeSharedPreferences(folderChecked = true)
        MainActivityRuntime.setupComplete.value = true
        MainActivityRuntime.nativeReady.value = true
        MainActivityRuntime.eState.value = EmuState.RUNNING
        MainActivityRuntime.currentGame.value = gameWithSerial("SLUS-20001")
        MainActivityRuntime.contextGame.value = MainActivityRuntime.currentGame.value
        LaunchExtras.use(LaunchExtras.Extras(pine = true, pineSlot = 28001))
    }

    @After fun nothingIsLeft() {
        MainActivityRuntime.setupComplete.value = false
        MainActivityRuntime.nativeReady.value = false
        MainActivityRuntime.eState.value = EmuState.STOPPED
        MainActivityRuntime.currentGame.value = null
        MainActivityRuntime.contextGame.value = null
        LaunchExtras.use(LaunchExtras.Extras())
    }

    /** The running game, the one the Save Manager would start again, and the port the launch brought. */
    private fun known() = listOf(
        MainActivityRuntime.currentGame.value?.serial, MainActivityRuntime.contextGame.value?.serial, LaunchExtras.pineSlot,
    )
    private val unchanged = listOf("SLUS-20001", "SLUS-20001", 28001)

    /** A start that is accepted ends where it makes the android.net.Uri the core opens: a JVM test has none. */
    private fun accept(start: () -> Unit) {
        runCatching(start)
    }

    @Test fun aPlaylistFromAnotherAppThatIsRefusedChangesNothing() {
        MainActivityRuntime.launchFromIntent(refused, otherExtras)
        assertEquals(unchanged, known())
    }

    @Test fun aPlaylistFromTheAppThatIsRefusedChangesNothing() {
        assertEquals(false, MainActivityRuntime.launchGame(refused, other))
        assertEquals(unchanged, known())
        assertEquals(false, MainActivityRuntime.launchGame("", other))
        assertEquals(unchanged, known())
    }

    /** No game starts during a backup, a restore or the import of a memory card. */
    @Test fun aStartWhileTheDataFolderIsWorkedOnChangesNothing() {
        MainActivityRuntime.eState.value = EmuState.STOPPED
        assertTrue(MainActivityRuntime.beginDataRootChange())
        try {
            accept { MainActivityRuntime.launchFromIntent(accepted, otherExtras) }
            assertEquals(unchanged, known())
            // The Save Manager takes back the save to load when it hears that the start is refused.
            assertEquals(false, runCatching { MainActivityRuntime.launchGame(accepted, other) }.getOrNull())
            assertEquals(unchanged, known())
        } finally {
            MainActivityRuntime.endDataRootChange()
        }
        accept { MainActivityRuntime.launchFromIntent(accepted, otherExtras) }
        assertEquals(28002, LaunchExtras.pineSlot)
    }

    /** Boot BIOS is refused then too, and says so like a game does. */
    @Test fun theBiosIsNotStartedWhileTheDataFolderIsWorkedOn() {
        MainActivityRuntime.eState.value = EmuState.STOPPED
        assertTrue(MainActivityRuntime.beginDataRootChange())
        val log = java.io.ByteArrayOutputStream()
        val out = System.out
        System.setOut(java.io.PrintStream(log))
        try {
            MainActivityRuntime.startBios()
        } finally {
            System.setOut(out)
            MainActivityRuntime.endDataRootChange()
        }
        assertEquals(unchanged, known())
        assertTrue("$log", "@@ANDROID_LAUNCH_REJECT@@ reason=data_folder_busy" in "$log")
    }

    @Test fun aStartThatWaitsForTheCoreChangesNothingYet() {
        MainActivityRuntime.nativeReady.value = false
        MainActivityRuntime.launchFromIntent(accepted, otherExtras)
        assertEquals(unchanged, known())
        MainActivityRuntime.nativeReady.value = true
        accept { MainActivityRuntime.launchFromIntent(accepted, otherExtras) }
        assertEquals(28002, LaunchExtras.pineSlot)
    }

    @Test fun anIntentForNoGameLeavesTheExtrasOfTheRunningOne() {
        MainActivityRuntime.launchFromIntent(null, LaunchExtras.Extras())
        assertEquals(unchanged, known())
        // They count when no game runs: the library can be driven through PINE too.
        MainActivityRuntime.eState.value = EmuState.STOPPED
        MainActivityRuntime.launchFromIntent(null, otherExtras)
        assertEquals(28002, LaunchExtras.pineSlot)
    }

    @Test fun aGameFromAnotherAppThatIsAcceptedBringsItsExtras() {
        // Without an android.net.Uri the app cannot tell which game it is, and asks the core once it runs.
        accept { MainActivityRuntime.launchFromIntent(accepted, otherExtras) }
        assertEquals(listOf(null, "SLUS-20001", 28002), known())
        assertEquals(true, MainActivityRuntime.launchedExternally)
    }

    @Test fun aGameFromTheAppThatIsAcceptedRunsOnTheSettingsAlone() {
        accept { MainActivityRuntime.launchGame(accepted, other) }
        assertEquals(listOf("SLUS-20002", "SLUS-20002", null), known())
        assertEquals(false, MainActivityRuntime.launchedExternally)
    }
}
