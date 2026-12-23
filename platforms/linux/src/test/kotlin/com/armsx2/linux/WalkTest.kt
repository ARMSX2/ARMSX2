// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.KeyEvent
import com.armsx2.EmuState
import com.armsx2.runtime.MainActivityRuntime
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/** From the library to a game and back with a controller, a picture of each step in build/test-pictures. */
class WalkTest {
    @Test
    fun walk() {
        val root = Files.createTempDirectory("armsx2-ui").toFile()
        val games = File(root, "games").apply { mkdirs() }
        for (n in listOf("SLUS-20312 Final Fantasy X", "SCUS-97113 ICO", "SLUS-21441 God Hand", "SCES-53326 Shadow of the Colossus")) File(games, "$n.iso").writeBytes(ByteArray(4096))
        File(root, "bios").mkdirs()
        File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
        FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
        FakeCore.base["GameList/RecursivePaths"] = listOf(games.path)
        FakeCore.base["Filenames/BIOS"] = listOf("scph39001.bin")
        val before = LinkedHashMap(FakeCore.base)

        val host = FakeHost(root)
        host.settle()
        host.waitFor("the UI") { FakeCore.visible }
        assertTrue(FakeCore.opaque)
        host.waitFor("the games") { host.onUi { (MainActivityRuntime.prefs.getString("gamesCache", "") ?: "").split("\"uri\"").size > 4 } }
        host.settle()
        host.picture("1-library")
        host.press(host.confirm)
        host.picture("2-confirm")
        assertEquals<Map<String, List<String>>>(before, FakeCore.base, "starting changed PCSX2.ini")
    }
}
