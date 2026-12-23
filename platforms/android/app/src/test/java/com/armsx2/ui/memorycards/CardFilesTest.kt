// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.memorycards

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** Which files of the memory cards folder the Memory Cards screen lists. */
class CardFilesTest {
    @get:Rule val cards = TemporaryFolder()

    private fun file(name: String, size: Long = 8L shl 20) = java.io.RandomAccessFile(File(cards.root, name), "rw").use { it.setLength(size) }

    private fun listed(): Set<String> = cards.root.listFiles()!!.filter(::isCard).map { it.name }.toSet()

    @Test
    fun everyKindOfCardTheCorePlaysIsListed() {
        for (name in listOf("mcd001.ps2", "Old.PS2", "sd2psx.mc2", "raw.bin")) file(name)
        file("big.mc2", 64L shl 20)
        for (name in listOf("one.mcr", "two.mcd")) file(name, PS1_CARD)
        cards.newFolder("folder card")
        assertEquals(setOf("mcd001.ps2", "Old.PS2", "sd2psx.mc2", "raw.bin", "big.mc2", "one.mcr", "two.mcd", "folder card"), listed())
    }

    @Test
    fun whatIsNotACardIsNot() {
        file("sd2psx.mc2x") // The core's working copy of a .mc2 in use.
        file("mcd001.ps2.part")
        file("notes.txt")
        file("empty.bin", 0)
        file("small.bin", 4096)
        assertEquals(emptySet<String>(), listed())
    }

    /** It would look unformatted to a game, which then offers to format it. */
    @Test
    fun aCardTheCoreWouldMisreadIsNotOffered() {
        file("CARD.MC2")
        file("CARD.BIN")
        file("with spare bytes.bin", 16384L * 528)
        file("ps1.bin", PS1_CARD)
        file("ps2.mcd")
        assertEquals(emptySet<String>(), listed())
    }

    private companion object {
        const val PS1_CARD = 128L * 1024
    }
}
