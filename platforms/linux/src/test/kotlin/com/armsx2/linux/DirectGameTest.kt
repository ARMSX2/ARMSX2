// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.KeyEvent
import com.armsx2.EmuState
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.settings.SettingsControllerNav
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse

class DirectGameTest {
    @Test fun quickStatesAndHostShutdown() {
        val root = Files.createTempDirectory("armsx2-direct").toFile()
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.bootFromHost()
        val host = FakeHost(root, library = false)
        HostBridge.adoptGame(File(root, "game.iso").path, "SLUS-20312", "Game", false)
        HostBridge.openPauseMenu()
        host.waitFor("pause") { MainActivityRuntime.eState.value == EmuState.PAUSED }
        val activity = host.onUi { checkNotNull(MainActivityRuntime.instance) }
        val revision = MainActivityRuntime.quickStateRevision.intValue
        host.onUi { activity.quickStateFromMenu(0, false, true, "", null, 0, 0) }
        host.waitFor("quick save", 4) { "saveStateToSlot(0)" in FakeCore.calls }
        host.waitFor("slot refresh") { MainActivityRuntime.quickStateRevision.intValue != revision }
        host.onUi { activity.quickStateFromMenu(0, false, false, "", null, 0, 0) }
        host.waitFor("quick load", 4) { "loadStateFromSlot(0)" in FakeCore.calls }
        FakeCore.endFromHost()
        host.waitFor("return to library", 4) {
            MainActivityRuntime.eState.value == EmuState.STOPPED && MainActivityRuntime.currentGame.value == null
        }
        assertFalse(FakeCore.calls.any { it.startsWith("runVMThread(") || it.startsWith("shutdownVM(") })
        host.exit()
    }
}

class SaveStateAndExitTest {
    @Test fun saveBeforeClosing() {
        val root = Files.createTempDirectory("armsx2-save-exit").toFile()
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.bootFromHost()
        val host = FakeHost(root, library = false)
        HostBridge.adoptGame(File(root, "game.iso").path, "SLUS-20312", "Game", false)
        HostBridge.saveStateAndExit()
        host.waitFor("shutdown after saving") { FakeCore.calls.any { it.startsWith("shutdownVM(") } }
        assertEquals(listOf("saveAutosaveState", "shutdownVM"), FakeCore.calls.map { it.substringBefore('(') }
            .filter { it == "saveAutosaveState" || it == "shutdownVM" })
        host.exit()
    }
}

class FirstPauseTest {
    @Test fun navigateBeforeLibrarySetup() {
        val root = Files.createTempDirectory("armsx2-first-pause").toFile()
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.bootFromHost()
        val host = FakeHost(root, library = false)
        HostBridge.adoptGame(File(root, "game.iso").path, "SLUS-20312", "Game", false)
        HostBridge.openPauseMenu()
        host.waitFor("pause") { FakeCore.visible && MainActivityRuntime.eState.value == EmuState.PAUSED }
        host.settle()
        host.press(host.confirm)
        val rows = mutableListOf<String?>()
        for (i in 0..8) {
            rows += host.onUi { SettingsControllerNav.currentSelectedId() }
            if (rows.last() == "pause.action.resume") break
            host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        }
        assertEquals("pause.action.resume", rows.last(), rows.toString())
        assertFalse(MainActivityRuntime.setupComplete.value)
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        assertEquals("pause.action.close", host.onUi { SettingsControllerNav.currentSelectedId() })
        host.press(KeyEvent.KEYCODE_DPAD_UP)
        host.press(KeyEvent.KEYCODE_DPAD_UP)
        host.press(host.confirm)
        host.waitFor("resume") { !FakeCore.visible && MainActivityRuntime.eState.value == EmuState.RUNNING }
        FakeCore.endFromHost()
        host.exit()
    }
}
