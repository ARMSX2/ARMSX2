// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.KeyEvent
import com.armsx2.EmuState
import com.armsx2.PlayTime
import com.armsx2.i18n.I18n
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.WindowImpl
import com.armsx2.ui.settings.SettingsControllerNav
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/** From the library to a game and back with the controller alone. A picture of each step goes to build/test-pictures. */
class WalkTest {
    private lateinit var host: FakeHost
    private var step = 0
    /** Also counts what is drawn while nothing happens: each such frame costs battery. */
    private fun picture(name: String) {
        host.picture("%02d-%s".format(++step, name))
        val before = host.frames
        Thread.sleep(500)
        println("$name: ${host.frames - before} frames drawn in half a second of nothing")
    }

    /** Moves down until the row [id] is selected. */
    private fun select(id: String, key: Int = KeyEvent.KEYCODE_DPAD_DOWN) {
        val seen = ArrayList<String?>()
        repeat(25) {
            val now = host.onUi { SettingsControllerNav.currentSelectedId() }
            if (now == id) return
            seen += now
            host.press(key)
        }
        error("never reached $id, went over $seen")
    }

    @Test
    fun walk() {
        val root = library()
        val before = LinkedHashMap<String, List<String>>(FakeCore.base)

        host = FakeHost(root)
        host.waitFor("the games") { host.onUi { (MainActivityRuntime.prefs.getString("gamesCache", "") ?: "").split("\"uri\"").size > 3 } }
        host.settle()
        assertTrue(FakeCore.visible && FakeCore.opaque)
        picture("library")
        assertEquals<Map<String, List<String>>>(before, FakeCore.base, "starting changed PCSX2.ini")

        // The first press only shows where the selection is.
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(host.back)
        picture("drawer")
        select("drawer.action.settings")
        host.press(host.confirm)
        picture("settings")
        host.press(KeyEvent.KEYCODE_BUTTON_R1)
        picture("settings-performance")
        select("toggle:" + I18n.get("perf.lowLatencyMode.label"))
        host.press(host.confirm)
        picture("setting-changed")
        assertEquals<Map<String, List<String>>>(before + ("EmuCore/GS/VsyncQueueSize" to listOf("0")), FakeCore.base, "more or less than one setting changed")
        host.press(host.back)
        picture("library-again")

        host.press(host.confirm)
        host.waitFor("the game") { MainActivityRuntime.eState.value == EmuState.RUNNING }
        host.waitFor("the UI to go") { !FakeCore.visible }
        HostBridge.openPauseMenu()
        host.waitFor("the pause menu") { FakeCore.visible && MainActivityRuntime.eState.value == EmuState.PAUSED }
        host.settle()
        assertFalse(FakeCore.opaque)
        picture("pause-menu")
        assertTrue(host.alpha(100, 360) < 255, "the game does not show beside the pause menu")
        host.press(KeyEvent.KEYCODE_BUTTON_R1)
        picture("pause-menu-graphics")
        host.press(host.back)
        host.waitFor("the game to go on") { !FakeCore.visible && MainActivityRuntime.eState.value == EmuState.RUNNING }
        assertFalse(WindowImpl.frontendCovers)
        assertTrue(Thread.getAllStackTraces().keys.none { it.name.startsWith("AWT") }, "something runs on Swing's thread")
        assertEquals<Map<String, List<String>>>(before + ("EmuCore/GS/VsyncQueueSize" to listOf("0")), FakeCore.base, "playing changed PCSX2.ini")
        // The UI is away, so a message goes to the core's own display.
        host.onUi { android.widget.Toast.makeText(android.app.Activity.application, "Saved to slot 1", 0).show() }
        host.waitFor("the message") { FakeCore.calls.any { it.startsWith("osdMessage(Saved to slot 1") } }
        host.exit()
    }
}

class SharedMenuTest {
    @Test fun gameActionsAndHistory() {
        val root = library()
        val serial = "SLUS-20312"
        FakeCore.played[serial] = 3720L to 1700000000L
        val host = FakeHost(root)
        host.waitFor("the library") { host.onUi { serial in MainActivityRuntime.prefs.getString("gamesCache", "").orEmpty() } }
        host.settle()
        assertEquals(3720L, PlayTime.playedSeconds(serial))
        assertEquals(1700000000000L, PlayTime.lastPlayedMillis(serial))
        host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(KeyEvent.KEYCODE_BUTTON_X)
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        assertEquals("game-menu.settings", host.onUi { SettingsControllerNav.currentSelectedId() })
        assertTrue(host.onUi { SettingsControllerNav.selectById("game-menu.memcard") })
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
        assertEquals("game-menu.quickload", host.onUi { SettingsControllerNav.currentSelectedId() })
        host.exit()
    }
}

private fun library(): File {
    val root = Files.createTempDirectory("armsx2-ui").toFile()
    val games = File(root, "games").apply { mkdirs() }
    for (n in listOf("SLUS-20312 Final Fantasy X", "SCUS-97113 ICO", "SCES-53326 Shadow of the Colossus")) File(games, "$n.iso").writeBytes(ByteArray(4096))
    File(root, "bios").mkdirs()
    File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
    FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
    FakeCore.base["GameList/RecursivePaths"] = listOf(games.path)
    FakeCore.base["Filenames/BIOS"] = listOf("scph39001.bin")
    return root
}

private fun checkDesktop(enabled: Boolean) {
    val root = library()
    FakeCore.desktop = enabled
    val host = FakeHost(root)
    host.waitFor("the library") { host.onUi { "Final Fantasy X" in MainActivityRuntime.prefs.getString("gamesCache", "").orEmpty() } }
    host.settle()
    // A library control above the first drawer row must stay behind the scrim.
    host.onUi {
        SettingsControllerNav.register("behind-drawer", onConfirm = {})
        SettingsControllerNav.setPosition("behind-drawer", 0f, 0f, 100f)
    }
    host.touch(66f, 58f)
    assertTrue(host.onUi { com.armsx2.navigation.UiNavigator.drawerOpen.value })
    host.press(KeyEvent.KEYCODE_DPAD_DOWN)
    assertEquals("drawer.games.section.library", host.onUi { SettingsControllerNav.currentSelectedId() })
    host.press(host.back)
    host.onUi { SettingsControllerNav.unregister("behind-drawer") }
    host.press(KeyEvent.KEYCODE_DPAD_RIGHT)
    host.press(host.back)
    assertEquals("drawer.games.section.library", host.onUi { SettingsControllerNav.currentSelectedId() })
    host.press(KeyEvent.KEYCODE_DPAD_DOWN)
    assertEquals("drawer.bios.boot.title", host.onUi { SettingsControllerNav.currentSelectedId() })
    host.press(host.back)
    host.press(host.back)
    assertEquals("drawer.games.section.library", host.onUi { SettingsControllerNav.currentSelectedId() })
    val id = "drawer.games.desktop"
    val rows = mutableListOf<String?>()
    for (i in 0..32) {
        rows += host.onUi { SettingsControllerNav.currentSelectedId() }
        if (rows.last() == "drawer.games.toolbar.exit") break
        host.press(KeyEvent.KEYCODE_DPAD_DOWN)
    }
    assertEquals("drawer.games.toolbar.exit", rows.last(), rows.toString())
    assertEquals(enabled, id in rows, rows.toString())
    if (enabled) {
        host.press(KeyEvent.KEYCODE_DPAD_UP)
        assertEquals(id, host.onUi { SettingsControllerNav.currentSelectedId() })
        host.press(host.confirm)
        assertTrue("returnToDesktop()" in FakeCore.calls)
        assertFalse("exitApp()" in FakeCore.calls)
        assertFalse(host.onUi { com.armsx2.navigation.UiNavigator.drawerOpen.value })
    }
}

class DesktopModeTest {
    @Test fun desktopMode() = checkDesktop(true)
}

class DesktopAbsentTest {
    @Test fun desktopAbsentOnHandheld() = checkDesktop(false)
}
