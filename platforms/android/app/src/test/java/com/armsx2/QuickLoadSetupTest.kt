// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+
package com.armsx2

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** What the player is told after a disc was copied out for quick loading. */
class QuickLoadSetupTest {
    @Test
    fun aDiscCopiedWholeIsReady() {
        assertEquals(
            "Ready: 210 files extracted. Launch \"SLPM_654.28.elf\" from your library to play.",
            QuickLoadSetup.doneMessage(210, 0, "SLPM_654.28.elf"),
        )
    }

    @Test
    fun aDiscWithFilesMissingIsNotCalledReady() {
        val told = QuickLoadSetup.doneMessage(209, 1, "SLPM_654.28.elf")
        assertNotEquals(QuickLoadSetup.doneMessage(209, 0, "SLPM_654.28.elf"), told)
        assertTrue(told, "Only 209 of the disc's files could be copied" in told)
        assertTrue(told, "\"SLPM_654.28.elf\"" in told)
    }
}
