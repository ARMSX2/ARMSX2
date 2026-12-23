// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import com.armsx2.ui.saves.SaveCatalog
import com.armsx2.ui.saves.SaveFileName
import com.armsx2.ui.saves.SaveGameGroup
import com.armsx2.ui.saves.SaveManagerViewModel
import java.io.File
import java.nio.file.Files
import kotlin.test.Test
import kotlin.test.assertEquals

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
