// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.view.KeyEvent
import com.armsx2.navigation.AppRoute
import com.armsx2.navigation.UiNavigator
import com.armsx2.ui.settings.SettingsControllerNav
import com.armsx2.ui.saves.SaveCatalog
import com.armsx2.ui.saves.SaveFileName
import com.armsx2.ui.saves.SaveGameGroup
import com.armsx2.ui.saves.SaveManagerViewModel
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.fail

class SaveNavigationTest {
    @Test
    fun reachBothEndsWithTheDpad() = navigateSaves(missingDiscs = false)
}

class MissingDiscSaveNavigationTest {
    @Test
    fun crossSavesWithMissingDiscs() = navigateSaves(missingDiscs = true)
}

private fun navigateSaves(missingDiscs: Boolean) {
    val root = Files.createTempDirectory("armsx2-save-grid").toFile()
    val games = File(root, "games").apply { mkdirs() }
    val states = File(root, "sstates").apply { mkdirs() }
    File(root, "bios").mkdirs()
    File(root, "bios/scph39001.bin").writeBytes(ByteArray(4 * 1024 * 1024))
    for (i in 1..8) {
        val serial = "SLUS-${20310 + i}"
        // Keep a stretch of saves whose discs are absent, with playable games at both ends.
        if (!missingDiscs || i == 1 || i == 8) File(games, "$serial Game $i.iso").writeBytes(ByteArray(4096))
        File(states, "$serial (BB3D833A).01.p2s").apply {
            writeBytes(ByteArray(512))
            setLastModified(1700000000000L - i * 10000)
        }
    }
    FakeCore.loadIni(File("src/test/resources/PCSX2.ini"))
    FakeCore.base["GameList/RecursivePaths"] = listOf(games.path)
    FakeCore.base["Filenames/BIOS"] = listOf("scph39001.bin")
    val host = FakeHost(root)
    host.settle()
    host.onUi { UiNavigator.navigate(AppRoute.SaveManager()) }
    host.settle()
    fun reach(key: Int, target: String) {
        val visited = mutableListOf<String?>()
        for (step in 1..24) {
            host.press(key)
            val id = host.onUi { SettingsControllerNav.currentSelectedId() }
            visited += id
            if (id?.contains(target) == true) return
            if (visited.size >= 4 && visited.takeLast(4).distinct().size == 1) break
        }
        fail("Could not reach $target. Focus went to $visited")
    }
    if (missingDiscs) {
        reach(KeyEvent.KEYCODE_DPAD_DOWN, "saves.tile.${states.path}/SLUS-20312")
        host.press(KeyEvent.KEYCODE_BUTTON_A)
        assertFalse(FakeCore.calls.any { it.startsWith("runVMThread(") || it.startsWith("loadState") })
        assertEquals(8, states.list()!!.size)
    }
    reach(KeyEvent.KEYCODE_DPAD_DOWN, "saves.tile.${states.path}/SLUS-20318")
    reach(KeyEvent.KEYCODE_DPAD_UP, "saves.import.SLUS-20311")
    host.exit()
}

/** On Linux the core numbers its slots from 1, the app from 0: what the pause menu calls slot 1 is in the file ".01.p2s". */
class SavesTest {
    @Test
    fun aFileNameGivesTheSlotThePauseMenuShows() {
        assertEquals(0, SaveFileName.parse("SLUS-20312 (BB3D833A).01.p2s")?.slot)
        assertEquals(9, SaveFileName.parse("SLUS-20312 (BB3D833A).10.p2s")?.slot)
        assertEquals(0, SaveFileName.parse("SLUS-20312 (BB3D833A).01.p2s.backup")?.slot)
    }

    @Test
    fun anImportedStateGetsTheNameOfAFreeSlot() {
        val root = Files.createTempDirectory("armsx2-saves").toFile()
        val states = File(root, "sstates").apply { mkdirs() }
        File(states, "SLUS-20312 (BB3D833A).02.p2s").writeText("slot 2")
        val other = File(root, "other.p2s").apply { writeText("imported") }
        val host = FakeHost(root)
        val set = SaveCatalog.groupBySerial(SaveCatalog.scan(listOf(states))).single()
        host.onUi { SaveManagerViewModel(android.app.Activity.application).importState(SaveGameGroup(set, set.serial, null), android.net.Uri.fromFile(other)) }
        host.waitFor("the import") { states.list()!!.size == 2 }
        assertEquals(listOf("SLUS-20312 (BB3D833A).01.p2s", "SLUS-20312 (BB3D833A).02.p2s"), states.list()!!.sorted())
        host.exit()
    }
}
