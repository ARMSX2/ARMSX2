// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.bios

import com.armsx2.BiosInfo
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** Which BIOS a start of the app takes, and when it needs no setup. */
class BiosAtStartTest {
    @get:Rule val folder = TemporaryFolder()

    /** A file whose text says what it is: "console", "arcade", or anything else, which is no BIOS. */
    private fun file(name: String, text: String) = File(folder.root, name).apply { writeText(text) }

    private val start get() = BiosAtStart(folder.root) {
        when (it.readText()) {
            "console" -> BiosInfo(0x0160, 6, "China", "China")
            "arcade" -> BiosInfo(0x0100, 8, "System 256", "COH-H")
            else -> null
        }
    }

    @Test fun aStoredCompanionGivesWayToAConsoleBios() {
        file("a256.bin", "arcade")
        file("cn.rom2", "fonts")
        val bios = file("cn.bin", "console")
        file("jp.bin", "console")
        for (name in listOf("cn.rom2", "CN.ROM2", "gone.nvm"))
            assertEquals(bios.path, start.chosen(File(folder.root, name).path))
    }

    @Test fun aStoredCompanionStaysUntilThereIsABios() {
        val rom2 = file("cn.rom2", "fonts").path
        file("a256.bin", "arcade")
        assertEquals(rom2, start.chosen(rom2))
    }

    @Test fun anyOtherStoredChoiceStays() {
        file("cn.bin", "console")
        // A file on a card that is not in, or one the core cannot read now, is still the player's choice.
        for (stored in listOf(file("jp.bin", "console").path, "/storage/card/bios/us.bin", file("unread.bin", "?").path, file("odd.rom1", "console").path, "", null))
            assertEquals(stored, start.chosen(stored))
    }

    @Test fun aPreparedInstallStartsWithTheChosenBiosElseTheFirst() {
        assertNull(start.prepared(null))
        file("a.nvm", "clock")
        file(".hidden.bin", "console")
        assertNull(start.prepared(null))
        val first = file("cn.bin", "console")
        val chosen = file("jp.bin", "console")
        assertEquals(first, start.prepared(null)?.bios)
        assertEquals(chosen, start.prepared(chosen.path)?.bios)
        assertEquals(first, start.prepared("/storage/card/bios/us.bin")?.bios)
    }

    @Test fun anArcadeBiosAlonePreparesAnInstallAndIsNotChosen() {
        val arcade = file("a256.bin", "arcade")
        assertNotNull(start.prepared(null))
        assertNull(start.prepared(arcade.path)?.bios)
    }

    @Test fun anArcadeBiosIsPassedOverForAConsoles() {
        val arcade = file("a256.bin", "arcade")
        val console = file("cn.bin", "console")
        assertEquals(console, start.prepared(arcade.path)?.bios)
    }
}
