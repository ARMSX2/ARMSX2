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
        // An unplugged stick may never send a neutral sample. Keep listening on the other pad.
        HostBridge.onDevice(101, "Second pad", 0, 0, false, true)
        HostBridge.onAxes(101, 0f, 0.9f, 0f, 0f, 0f, 0f, 0f, 0f)
        HostBridge.onDevice(101, "", 0, 0, false, false)
        host.settle()
        assertTrue(host.onUi { BindingCapture.active })
        for (x in listOf(0.2f, -0.85f, 0f)) {
            HostBridge.onAxes(100, x, 0f, 0f, 0f, 0f, 0f, 0f, 0f)
            host.settle()
        }
        assertEquals(listOf("SDL-0/-LeftX"), FakeCore.base["Pad1/LRight"])
        assertEquals(2, FakeCore.calls.count { it.startsWith("commitBaseSettings") })
        page(SettingsCategory.Hotkeys)
        val visible = inputSearchEntries.filter { it.category == SettingsCategory.Hotkeys }.map { it.focusId }
        assertEquals(setOf("Hotkeys/OpenPauseMenu", "Hotkeys/ToggleMouseLock", "Hotkeys/SaveStateToSlot10",
            "Hotkeys/SaveStateAndExit"), visible.toSet())
        assertTrue(host.onUi { !SettingsControllerNav.selectById("Hotkeys/ToggleSoftwareRendering") })
        choose("Hotkeys/OpenPauseMenu")
        choose("binding.add")
        HostBridge.onDevice(101, "Replacement", 0, 0, false, true)
        HostBridge.onDevice(102, "Third pad", 0, 0, false, true)
        for (down in listOf(true, false)) {
            button(5, KeyEvent.KEYCODE_BUTTON_MODE, down)
            if (down) HostBridge.onDevice(102, "", 0, 0, false, false)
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

class InputProfilesTest {
    @Test fun sharedAndGameProfiles() {
        val root = Files.createTempDirectory("armsx2-profiles").toFile()
        File(root, "bios/scph39001.bin").apply { parentFile.mkdirs(); writeBytes(ByteArray(4 * 1024 * 1024)) }
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(File(root, "games").apply { mkdirs() }.path)
        val host = FakeHost(root)
        val game = com.armsx2.GameInfo(android.net.Uri.parse("file:///games/test.iso"), "Test", "SLUS-20312")
        val keyboard = com.armsx2.ui.home.LibraryKeyboard
        fun choose(id: String) {
            assertTrue(host.onUi { SettingsControllerNav.selectById(id) }, "missing $id")
            host.settle()
            host.press(host.confirm)
        }
        fun enter(name: String) {
            choose("profile.new")
            host.onUi { name.forEach { keyboard.pressKey(it.toString()) }; keyboard.submit() }
            host.settle()
        }
        host.onUi { UiNavigator.navigate(AppRoute.Settings(SettingsCategory.Controls)) }
        host.settle()
        val before = FakeCore.base.toMap()
        enter("../escape")
        assertTrue(FakeCore.calls.none { it.startsWith("saveInputProfile(") })
        enter("Pad")
        assertTrue("saveInputProfile(Pad,false)" in FakeCore.calls)
        choose("profile.save")
        choose("profile.item.0")
        host.press(host.back)
        assertTrue("saveInputProfile(Pad,true)" !in FakeCore.calls)
        choose("profile.load")
        choose("profile.item.0")
        choose("profile.confirm")
        assertTrue("loadInputProfile(Pad)" in FakeCore.calls)
        host.onUi { UiNavigator.navigate(AppRoute.Settings(SettingsCategory.Controls, game)) }
        host.settle()
        fun active() = host.onUi { com.armsx2.config.ConfigStore.resolveForGame(game.settingsKey!!).emittedKeys()["EmuCore/InputProfileName"] }
        choose("profile.game")
        choose("profile.item.0")
        assertEquals("Pad", active())
        host.picture("controls-game-profile")
        choose("profile.game")
        choose("profile.shared")
        assertEquals("", active())
        assertEquals(before, FakeCore.base.toMap())
        host.exit()
    }
}

class PortBindingsTest {
    @Test fun mapMotorsAndMacros() {
        val root = Files.createTempDirectory("armsx2-ports").toFile()
        File(root, "bios/scph39001.bin").apply { parentFile.mkdirs(); writeBytes(ByteArray(4 * 1024 * 1024)) }
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(File(root, "games").apply { mkdirs() }.path)
        val host = FakeHost(root)
        host.onUi { UiNavigator.navigate(AppRoute.Settings(SettingsCategory.Controls)) }
        host.settle()
        fun choose(id: String) {
            assertTrue(host.onUi { SettingsControllerNav.selectById(id) }, "missing $id")
            host.settle()
            host.press(host.confirm)
        }
        val before = FakeCore.base.toMap()
        choose("input.map")
        choose("input.device.0")
        host.press(host.back)
        assertEquals(before, FakeCore.base.toMap())
        choose("input.map")
        choose("input.device.0")
        choose("input.apply")
        assertEquals(1, FakeCore.calls.count { it == "mapController(0,SDL-1)" })
        choose("Pad1/LargeMotor")
        choose("input.motor.1")
        assertEquals(listOf("SDL-1/SmallMotor"), FakeCore.base["Pad1/LargeMotor"])
        val mapped = FakeCore.base.toMap()
        choose("input.testRumble")
        assertTrue(FakeCore.calls.contains("testRumble(SDL-1/SmallMotor,SDL-0/SmallMotor)"))
        assertEquals(mapped, FakeCore.base.toMap())
        choose("Pad1/LargeMotor")
        choose("input.unbind")
        assertTrue("Pad1/LargeMotor" !in FakeCore.base)
        choose("section.Macros")
        choose("segmented-grid:Macro number")
        choose("Pad1/Macro2")
        choose("binding.replace")
        for (down in listOf(true, false)) {
            HostBridge.onKey(101, InputDevice.SOURCE_GAMEPAD, KeyEvent.KEYCODE_BUTTON_Y, 3, down, 0)
            host.settle()
        }
        choose("Pad1/Macro2Binds")
        choose("macro.Cross")
        choose("macro.LRight")
        host.press(host.back)
        choose("toggle:Press to toggle")
        assertEquals(listOf("SDL-1/FaceNorth"), FakeCore.base["Pad1/Macro2"])
        assertEquals(listOf("Cross & LRight"), FakeCore.base["Pad1/Macro2Binds"])
        assertEquals(listOf("true"), FakeCore.base["Pad1/Macro2Toggle"])
        fun adjust(label: String, key: Int) {
            assertTrue(host.onUi { SettingsControllerNav.selectByLabel(label) })
            host.settle()
            host.press(key)
        }
        adjust("Repeat interval", KeyEvent.KEYCODE_DPAD_RIGHT)
        adjust("Macro pressure", KeyEvent.KEYCODE_DPAD_LEFT)
        adjust("Trigger dead zone", KeyEvent.KEYCODE_DPAD_RIGHT)
        assertEquals(listOf("1"), FakeCore.base["Pad1/Macro2Frequency"])
        assertEquals(listOf("0.99"), FakeCore.base["Pad1/Macro2Pressure"])
        assertEquals(listOf("0.01"), FakeCore.base["Pad1/Macro2Deadzone"])
        assertEquals(before["Hotkeys/OpenPauseMenu"], FakeCore.base["Hotkeys/OpenPauseMenu"])
        host.picture("controls-macros")
        host.exit()
    }
}

class DesktopBindingsTest {
    @Test fun keyboardPointerAndFullAxis() {
        val root = Files.createTempDirectory("armsx2-desktop-input").toFile()
        File(root, "bios/scph39001.bin").apply { parentFile.mkdirs(); writeBytes(ByteArray(4 * 1024 * 1024)) }
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/Paths"] = listOf(File(root, "games").apply { mkdirs() }.path)
        val host = FakeHost(root)
        host.onUi { UiNavigator.navigate(AppRoute.Settings(SettingsCategory.Controls)) }
        host.settle()
        fun choose(id: String) {
            assertTrue(host.onUi { SettingsControllerNav.selectById(id) }, "missing $id")
            host.settle()
            host.press(host.confirm)
        }
        fun capture(full: Boolean = false) {
            choose("Pad1/Cross")
            if (full) choose("toggle:Full axis")
            choose("binding.replace")
        }
        fun checkBinding(value: String) {
            host.settle()
            assertEquals(listOf(value), FakeCore.base["Pad1/Cross"])
        }
        fun key(scan: Int, code: Int, down: Boolean) =
            HostBridge.onKey(1, InputDevice.SOURCE_KEYBOARD, code, scan, down, 0)
        capture()
        key(224, 113, true)
        key(4, 29, true)
        key(4, 29, false)
        key(224, 113, false)
        checkBinding("Keyboard/Control & Keyboard/A")
        capture()
        HostBridge.onPointer(0, 1, 101f, 100f, false, 4, 0f)
        HostBridge.onPointer(2, 1, 101f, 100f, false, 0, 0f)
        checkBinding("Pointer-0/RightButton")
        capture()
        // Focus loss cancels the drag without sending a button release.
        HostBridge.onPointer(0, 0, 90f, 100f, false, 1, 0f)
        HostBridge.onPointer(4, 0, 0f, 0f, false, 0, 0f)
        checkBinding("Pointer-0/RightButton")
        assertTrue(host.onUi { BindingCapture.active })
        HostBridge.onPointer(1, 0, 101f, 100f, false, 0, 0f)
        HostBridge.onPointer(1, 0, 60f, 101f, false, 0, 0f)
        checkBinding("Pointer-0/X-")
        capture()
        HostBridge.onPointer(3, 0, 0f, 0f, false, 0, -1f)
        checkBinding("Pointer-0/WheelY-")
        capture(full = true)
        for (x in listOf(-0.9f, -0.2f, 0f))
            HostBridge.onAxes(100, x, 0f, 0f, 0f, 0f, 0f, 0f, 0f)
        checkBinding("SDL-0/FullLeftX")
        host.exit()
    }
}
