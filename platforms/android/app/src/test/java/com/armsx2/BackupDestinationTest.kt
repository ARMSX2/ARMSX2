// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Test

class BackupDestinationTest {
    private val prefs = File("/tmp/restore-test/prefs")
    private val root = File("/tmp/restore-test/data")

    @Test
    fun acceptsExportedFiles() {
        assertEquals(File(prefs, "ARMSX2.xml").canonicalFile,
            BackupManager.destinationFor("prefs/ARMSX2.xml", prefs, root))
        assertEquals(File(root, "memcards/Slot1.ps2").canonicalFile,
            BackupManager.destinationFor("files/memcards/Slot1.ps2", prefs, root))
    }

    @Test(expected = IllegalArgumentException::class)
    fun rejectsTraversal() {
        BackupManager.destinationFor("files/memcards/../../prefs/ARMSX2.xml", prefs, root)
    }

    @Test(expected = IllegalArgumentException::class)
    fun rejectsUnbackedUpFiles() {
        BackupManager.destinationFor("files/bios/console.bin", prefs, root)
    }

    @Test(expected = IllegalArgumentException::class)
    fun rejectsNestedPreferences() {
        BackupManager.destinationFor("prefs/sub/ARMSX2.xml", prefs, root)
    }
}
