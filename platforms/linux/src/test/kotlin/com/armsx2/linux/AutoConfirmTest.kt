// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.KeyEvent
import com.armsx2.navigation.UiNavigator
import com.armsx2.runtime.MainActivityRuntime
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertTrue
import kotlin.test.assertEquals

class AutoConfirmTest {
    @Test fun regionalDefault() {
        val root = Files.createTempDirectory("armsx2-auto-confirm").toFile()
        val games = File(root, "games").apply { mkdirs() }
        File(games, "SLUS-20312 Final Fantasy X.iso").writeBytes(ByteArray(4096))
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(games.path)
        FakeCore.base.remove("UI/SwapOKFullscreenUI")
        FakeCore.circleConfirm = true
        val host = FakeHost(root)
        host.waitFor("the game") { host.onUi { "Final Fantasy X" in MainActivityRuntime.prefs.getString("gamesCache", "").orEmpty() } }
        host.settle()
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(KeyEvent.KEYCODE_BUTTON_A)
        assertTrue(host.onUi { UiNavigator.drawerOpen.value }, "the regional default should make the bottom button go back")
        HostBridge.onDevice(4, "Second pad", 0, 0, true, true)
        host.onUi {
            val bottom = KeyEvent.KEYCODE_BUTTON_A
            val right = KeyEvent.KEYCODE_BUTTON_B
            val west = KeyEvent.KEYCODE_BUTTON_X
            val north = KeyEvent.KEYCODE_BUTTON_Y
            fun press(id: Int, key: Int, expected: Int) {
                assertEquals(expected, LinuxInput.menuButton(id, key, true))
                assertEquals(expected, LinuxInput.menuButton(id, key, false))
            }
            FakeCore.circleConfirm = false
            FakeCore.base["UI/SDL2NintendoLayout"] = listOf("auto")
            LinuxInput.readSettings()
            press(3, bottom, bottom)
            press(4, right, bottom)
            press(4, west, north)
            press(3, west, west)

            assertEquals(right, LinuxInput.menuButton(4, bottom, true))
            FakeCore.base["UI/SwapOKFullscreenUI"] = listOf("false")
            FakeCore.base["UI/SDL2NintendoLayout"] = listOf("false")
            FakeCore.circleConfirm = true
            LinuxInput.readSettings()
            assertEquals(right, LinuxInput.menuButton(4, bottom, true))
            assertEquals(right, LinuxInput.menuButton(4, bottom, false))
            press(4, bottom, bottom)
            press(4, north, north)
            press(3, bottom, bottom)
        }
        HostBridge.onDevice(4, "", 0, 0, false, false)
        HostBridge.onDevice(4, "Replacement", 0, 0, false, true)
        host.onUi {
            FakeCore.circleConfirm = false
            FakeCore.base["UI/SwapOKFullscreenUI"] = listOf("auto")
            LinuxInput.readSettings()
            assertEquals(KeyEvent.KEYCODE_BUTTON_A, LinuxInput.menuButton(4, KeyEvent.KEYCODE_BUTTON_A, true))
        }
        host.exit()
    }
}
