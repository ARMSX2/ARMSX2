// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.KeyEvent
import com.armsx2.EmuState
import com.armsx2.navigation.UiNavigator
import com.armsx2.runtime.MainActivityRuntime
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/** [UI] SwapOKFullscreenUI, Big Picture's setting for which of the two buttons confirms, holds here too. */
class ConfirmButtonTest {
    @Test
    fun theSettingSwapsConfirmAndBack() {
        val root = Files.createTempDirectory("armsx2-confirm").toFile()
        val games = File(root, "games").apply { mkdirs() }
        File(games, "SLUS-20312 Final Fantasy X.iso").writeBytes(ByteArray(4096))
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(games.path)
        FakeCore.base["UI/SwapOKFullscreenUI"] = listOf("true")
        val host = FakeHost(root)
        val right = KeyEvent.KEYCODE_BUTTON_B
        val bottom = KeyEvent.KEYCODE_BUTTON_A
        host.waitFor("the game") { host.onUi { "Final Fantasy X" in (MainActivityRuntime.prefs.getString("gamesCache", "") ?: "") } }
        host.settle()

        // Swapped: the bottom button is back, which opens and closes the drawer, and the right one starts the game.
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(bottom)
        assertTrue(host.onUi { UiNavigator.drawerOpen.value }, "the bottom button did not go back")
        host.press(bottom)
        host.press(right)
        host.waitFor("the game to run") { MainActivityRuntime.eState.value == EmuState.RUNNING && !FakeCore.visible }

        // Changed while the UI is away: it counts from the next time it comes up. "auto" does not swap.
        for (value in listOf("false", "auto")) {
            synchronized(FakeCore.base) { FakeCore.base["UI/SwapOKFullscreenUI"] = listOf(value) }
            HostBridge.openPauseMenu()
            host.waitFor("the pause menu") { FakeCore.visible }
            host.settle()
            host.onUi { MainActivityRuntime.closeGame() }
            host.waitFor("the library") { MainActivityRuntime.eState.value == EmuState.STOPPED }
            host.settle()
            host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
            host.press(right)
            assertTrue(host.onUi { UiNavigator.drawerOpen.value }, "$value: the right button did not go back")
            host.press(right)
            host.press(bottom)
            host.waitFor("$value: the game to run") { MainActivityRuntime.eState.value == EmuState.RUNNING && !FakeCore.visible }
        }
        assertEquals(listOf("auto"), FakeCore.base["UI/SwapOKFullscreenUI"])
        host.exit()
    }
}
