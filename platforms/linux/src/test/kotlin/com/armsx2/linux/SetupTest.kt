// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import com.armsx2.runtime.MainActivityRuntime
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/** The first start on a machine whose settings already name a BIOS and a games folder goes to the library. */
class SetupTest {
    @Test
    fun nothingToSetUp() {
        val root = Files.createTempDirectory("armsx2-first").toFile()
        val bios = File(Files.createTempDirectory("bios-elsewhere").toFile(), "ps2").apply { mkdirs() }
        File(bios, "readme.txt").writeText("not a BIOS")
        File(bios, "scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        val games = File(root, "games").apply { mkdirs() }
        File(games, "SLUS-20312 Final Fantasy X.iso").writeBytes(ByteArray(4096))
        File(games, "deeper").mkdirs()
        File(games, "deeper/SCUS-97113 ICO.iso").writeBytes(ByteArray(4096))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        // An absolute BIOS folder, no file chosen in it, and a games folder without its subfolders.
        FakeCore.base["Folders/Bios"] = listOf(bios.path)
        FakeCore.base["GameList/Paths"] = listOf(games.path)
        val before = LinkedHashMap<String, List<String>>(FakeCore.base)

        val host = FakeHost(root)
        assertTrue(host.onUi { MainActivityRuntime.setupComplete.value }, "setup came up")
        assertEquals(File(bios, "scph39001.bin").path, host.onUi { MainActivityRuntime.bios.value })
        host.waitFor("the game") { host.onUi { "Final Fantasy X" in (MainActivityRuntime.prefs.getString("gamesCache", "") ?: "") } }
        assertTrue(host.onUi { "ICO" !in MainActivityRuntime.prefs.getString("gamesCache", "")!! }, "a subfolder was scanned")
        host.settle()
        host.picture("first-start")
        assertEquals<Map<String, List<String>>>(before, FakeCore.base, "the first start changed PCSX2.ini")

        // A game's menu, opened with X. The core takes one BIOS for all games here, so a BIOS per game is not offered.
        host.press(android.view.KeyEvent.KEYCODE_DPAD_RIGHT)
        host.press(android.view.KeyEvent.KEYCODE_BUTTON_X)
        host.picture("game-menu")
        val rows = LinkedHashSet<String?>()
        repeat(20) {
            rows += host.onUi { com.armsx2.ui.settings.SettingsControllerNav.currentSelectedId() }
            host.press(android.view.KeyEvent.KEYCODE_DPAD_DOWN)
        }
        assertTrue("game-menu.settings" in rows, "the menu has $rows")
        assertTrue("game-menu.bios" !in rows, "a BIOS per game is offered: $rows")
        val page = host.onUi {
            MainActivityRuntime.currentGame.value = com.armsx2.GameInfo(uri = android.net.Uri.EMPTY, title = "X", serial = "SLUS-20312")
            com.armsx2.ui.bios.BiosManagerViewModel(android.app.Activity.application).apply { refresh() }
        }
        host.waitFor("the BIOS list") { page.state.value.items.isNotEmpty() }
        assertEquals(null, page.state.value.gameKey)
        host.exit()
    }
}
