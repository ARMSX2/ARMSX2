// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.InputDevice
import android.view.KeyEvent
import com.armsx2.navigation.AppRoute
import com.armsx2.navigation.SettingsCategory
import com.armsx2.navigation.UiNavigator
import com.armsx2.ui.settings.SettingsControllerNav
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class BindingsTest {
    @Test
    fun remapGamepad() {
        val root = Files.createTempDirectory("armsx2-input").toFile()
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(File(root, "games").apply { mkdirs() }.path)
        val host = FakeHost(root)
        fun page(category: SettingsCategory) {
            host.onUi { UiNavigator.navigate(AppRoute.Settings(category)) }
            host.settle()
        }
        fun choose(id: String) {
            assertTrue(host.onUi { SettingsControllerNav.selectById(id) }, "missing $id")
            host.settle()
            host.press(host.confirm)
        }
        fun button(scan: Int, code: Int, down: Boolean) {
            HostBridge.onKey(101, InputDevice.SOURCE_GAMEPAD, code, scan, down, 0)
            host.settle()
        }
        page(SettingsCategory.Controls)
        val before = FakeCore.base.toMap()
        choose("Pad1/Cross")
        choose("binding.replace")
        button(1, KeyEvent.KEYCODE_BUTTON_B, true)
        button(1, KeyEvent.KEYCODE_BUTTON_B, false)
        assertEquals(before + ("Pad1/Cross" to listOf("SDL-1/FaceEast")), FakeCore.base.toMap())
        choose("Pad1/LRight")
        choose("binding.replace")
        for (x in listOf(0.2f, -0.85f, 0f)) {
            HostBridge.onAxes(100, x, 0f, 0f, 0f, 0f, 0f, 0f, 0f)
            host.settle()
        }
        assertEquals(listOf("SDL-0/-LeftX"), FakeCore.base["Pad1/LRight"])
        assertEquals(2, FakeCore.calls.count { it.startsWith("commitBaseSettings") })
        page(SettingsCategory.Hotkeys)
        choose("Hotkeys/OpenPauseMenu")
        choose("binding.add")
        for (down in listOf(true, false)) {
            button(5, KeyEvent.KEYCODE_BUTTON_MODE, down)
            button(3, KeyEvent.KEYCODE_BUTTON_Y, down)
        }
        assertEquals(listOf("Keyboard/Escape", "SDL-1/Guide & SDL-1/FaceNorth"), FakeCore.base["Hotkeys/OpenPauseMenu"])
        choose("Hotkeys/OpenPauseMenu")
        choose("binding.remove.1")
        assertEquals(listOf("Keyboard/Escape"), FakeCore.base["Hotkeys/OpenPauseMenu"])
        page(SettingsCategory.Controls)
        val mapped = FakeCore.base.toMap()
        assertTrue(host.onUi { SettingsControllerNav.selectByLabel("Stick sensitivity") })
        host.settle()
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        assertEquals(mapped + ("Pad1/AxisScale" to listOf("1.34")), FakeCore.base.toMap())
        host.exit()
    }
}
