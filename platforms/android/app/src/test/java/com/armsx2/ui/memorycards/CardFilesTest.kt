// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.memorycards

import com.armsx2.EmuState
import com.armsx2.MemoryCardBackup
import com.armsx2.memcard.MemcardCovers
import com.armsx2.memcard.newerSaves
import com.armsx2.runtime.MainActivityRuntime
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** Which files of the memory cards folder the Memory Cards screen lists, and what an import puts there. */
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
        val spare = listOf(8, 16, 32, 64).flatMap { mb -> listOf("bin", "mc2").map { "$mb.$it" to withSpareBytes(mb) } }.toMap()
        spare.forEach(::file)
        val others = setOf("mcd001.ps2", "Old.PS2", "sd2psx.mc2", "raw.bin", "big.mc2", "one.mcr", "two.mcd", "folder card")
        assertEquals(others + spare.keys, listed())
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

    /** An imported card can be any of these, and its saves are shown on covers and in PS2 Mode. */
    @Test
    fun theSavesOfEveryKindOfPs2CardAreShown() {
        for (name in listOf("mcd001.ps2", "sd2psx.mc2", "raw.bin", "sd2psx.mc2x")) file(name)
        cards.newFolder("folder card", "_pcsx2_superblock")
        cards.newFolder("not a card")
        assertEquals(setOf("mcd001.ps2", "sd2psx.mc2", "raw.bin", "folder card"), MemcardCovers.cardFiles(cards.root).map { it.name }.toSet())
    }

    /** It would look unformatted to a game, which then offers to format it. */
    @Test
    fun aCardTheCoreWouldMisreadIsNotOffered() {
        file("CARD.MC2")
        file("CARD.BIN")
        file("ps1.bin", PS1_CARD)
        file("ps2.mcd")
        assertEquals(emptySet<String>(), listed())
    }

    /** The core plays sd2psx.mc2 from sd2psx.mc2x and writes the .mc2 when it closes it, so until then the .mc2 lacks
     *  what was saved. */
    @Test
    fun aCardWhoseSavesAreStillBesideItIsNotCopied() {
        val used = listOf("sd2psx.mc2", "raw.bin", "plain.ps2")
        for (name in used + listOf("other.mc2", "mcd001.ps2")) file(name)
        for (name in used) {
            assertNull(name, copyBlockReason(File(cards.root, name)))
            file(name + "x", 8L * 1024 * 1056)
            assertTrue(name, name in copyBlockReason(File(cards.root, name)).orEmpty())
        }
        for (name in listOf("other.mc2", "mcd001.ps2")) assertNull(name, copyBlockReason(File(cards.root, name)))
        assertTrue(File(cards.root, "raw.binx").delete())
        assertNull(copyBlockReason(File(cards.root, "raw.bin")))
    }

    /** A restored backup is newer than the file the session that was cut short left, and the core then plays the card. */
    @Test
    fun aCardChangedSinceIsCopied() {
        for (name in listOf("sd2psx.mc2", "raw.bin")) {
            file(name)
            file(name + "x", 8L * 1024 * 1056)
            val card = File(cards.root, name)
            fun at(cardTime: Long, playedTime: Long) = card.setLastModified(cardTime) && File(card.path + "x").setLastModified(playedTime)
            assertTrue(at(1_700_000_060_000, 1_700_000_000_000))
            assertNull(name, copyBlockReason(card))
            assertTrue(at(1_700_000_000_000, 1_700_000_060_000))
            assertTrue(name, name in copyBlockReason(card).orEmpty())
            // The core takes the file beside the card when both are of the same second.
            assertTrue(at(1_700_000_000_000, 1_700_000_000_000))
            assertTrue(name, name in copyBlockReason(card).orEmpty())
        }
    }

    /** A power cut can leave the file beside the card at its full size with nothing in it. The core then plays the card. */
    @Test
    fun aCardIsReadItselfWhenTheFileBesideItIsDamaged() {
        val mc2 = File(cards.root, "sd2psx.mc2")
        val played = File(mc2.path + "x")
        mc2.writeBytes(card(8L shl 20))
        for (damaged in listOf(ByteArray(withSpareBytes(8).toInt()), newCard(withSpareBytes(8)))) {
            played.writeBytes(damaged)
            assertNull(newerSaves(mc2))
            assertNull(copyBlockReason(mc2))
        }
        played.writeBytes(card(withSpareBytes(8)))
        assertEquals(played, newerSaves(mc2))
        // A new card, that a game has formatted or not.
        mc2.writeBytes(newCard(8L shl 20))
        for (used in listOf(card(withSpareBytes(8)), newCard(withSpareBytes(8)))) {
            played.writeBytes(used)
            assertEquals(played, newerSaves(mc2))
        }
    }

    /** The size of the file of a PS2 card of [mb] MB that has the 16 spare bytes of each page. For 32 and 64 MB it is a
     *  whole number of megabytes too. */
    private fun withSpareBytes(mb: Int): Long = (mb.toLong() shl 11) * 528

    /** A formatted card file of [size] bytes that says it has [clusters] clusters. */
    private fun card(size: Long, clusters: Int = 8192): ByteArray = ByteArray(size.toInt()).also {
        val format = if (size == PS1_CARD) "MC" else "Sony PS2 Memory Card Format 1.2.0.0"
        ByteBuffer.wrap(it).order(ByteOrder.LITTLE_ENDIAN).putInt(0x30, clusters).put(format.toByteArray())
    }

    /** A card file of [size] bytes that was never formatted. */
    private fun newCard(size: Long): ByteArray = ByteArray(size.toInt()) { -1 }

    private fun import(picked: String, card: ByteArray, keepBoth: Boolean = false) = placeCard(cards.root, picked, card.inputStream(), keepBoth)

    /** Imports [card] as [picked] into an empty folder and returns the name it got there. */
    private fun nameOf(picked: String, card: ByteArray): String {
        cards.root.listFiles()!!.forEach { it.delete() }
        val placed = import(picked, card)
        assertFalse(picked, placed.taken)
        assertArrayEquals(picked, card, placed.file.readBytes())
        assertEquals(picked, setOf(placed.file.name), cards.root.list()!!.toSet())
        assertEquals(picked, setOf(placed.file.name), listed())
        return placed.file.name
    }

    /** The core reads one that is not formatted as a card without spare bytes only if it is a .mc2 or .bin. */
    @Test
    fun aCardWithoutSpareBytesGetsAnEndingThatSaysSo() {
        val names = mapOf(
            "sd2psx.mc2" to "sd2psx.mc2", "raw.bin" to "raw.bin", "LOUD.MC2" to "LOUD.mc2", "LOUD.BIN" to "LOUD.bin",
            "opl.vmc" to "opl.vmc.bin", "card" to "card.bin", "plain.ps2" to "plain.bin", "before.mc2.PS2" to "before.mc2",
        )
        assertEquals(names, names.mapValues { (picked, _) -> nameOf(picked, card(8L shl 20)) })
        assertEquals("big.mc2", nameOf("big.mc2", card(64L shl 20, clusters = 65536)))
        assertEquals("new.mc2", nameOf("new.mc2", newCard(8L shl 20)))
        // Its own count is wrong.
        assertEquals("small.bin", nameOf("small.bin", card(16L shl 20, clusters = 8192)))
    }

    @Test
    fun everyOtherCardIsImportedAsAPs2OrAPs1Card() {
        val spare = mapOf(
            "mcd001.ps2" to "mcd001.ps2", "Old.PS2" to "Old.PS2", "dump.bin" to "dump.bin.ps2", "dump.mc2" to "dump.mc2.ps2",
            "opl.vmc" to "opl.vmc.ps2", "card" to "card.ps2",
        )
        for (mb in listOf(8, 16, 32, 64)) {
            val card = card(withSpareBytes(mb), clusters = mb * 1024)
            assertEquals("$mb MB", spare, spare.mapValues { (picked, _) -> nameOf(picked, card) })
        }
        assertEquals("new.ps2", nameOf("new.ps2", newCard(withSpareBytes(8))))
        assertEquals("new.mcr", nameOf("new.mcr", newCard(PS1_CARD)))
        val ps1 = mapOf("one.mcr" to "one.mcr", "TWO.MCD" to "TWO.mcd", "ps1.bin" to "ps1.bin.ps2", "one.mcr.ps2" to "one.mcr.ps2")
        assertEquals(ps1, ps1.mapValues { (picked, _) -> nameOf(picked, card(PS1_CARD)) })
    }

    /** The core tells a game that an 8 MB file called .ps2 has 15887 pages, so a game that formats it lays it out for those, with
     *  their spare bytes. */
    @Test
    fun aCardThatAGameFormattedAsAPs2StaysOne() {
        for (name in listOf("sd2psx.mc2.ps2", "plain.ps2")) assertEquals(name, nameOf(name, card(8L shl 20, clusters = 7936)))
    }

    /** The arcade game Soul Calibur II plays from a card with a header of its own. Its import can also replace one, and that is
     *  backed up first: both go by [MemoryCardBackup.verify]. */
    @Test
    fun aConquestCardIsImported() {
        val conquest = newCard(withSpareBytes(8))
        "Memory Card for SoulCaliburII (C)1995 1998 2002 NAMCO LTD.".toByteArray().copyInto(conquest)
        val card = File(cards.root, "sc2.ps2").apply { writeBytes(conquest) }
        assertEquals(MemoryCardBackup.Health.GOOD, MemoryCardBackup.verify(card))
        assertEquals("sc2.ps2", nameOf("sc2.ps2", conquest))
    }

    /** A game would take it for a card that is not formatted, and offer to format it. */
    @Test
    fun aFileThatIsNoCardIsNotImported() {
        file("mcd001.ps2")
        val bios = ByteArray(4 shl 20) { (it * 7 + it / 512).toByte() }
        val erasedAtFirst = ByteArray(8 shl 20) { if (it < 1024) -1 else 0 }
        val files = mapOf("SCPH-30001.bin" to bios, "mcd002.ps2" to bios, "rom" to erasedAtFirst, "save.psu" to card(PS1_CARD).copyOf(4096), "empty.mc2" to ByteArray(0))
        for ((name, file) in files) for (keepBoth in listOf(false, true)) {
            assertTrue(name, runCatching { import(name, file, keepBoth) }.isFailure)
            assertEquals(name, setOf("mcd001.ps2"), cards.root.list()!!.toSet())
        }
    }

    @Test
    fun aCardOfTheSameNameStaysUntilThePlayerChooses() {
        val first = card(8L shl 20)
        val other = card(8L shl 20).also { it[600] = 1 }
        import("sd2psx.mc2", first)
        val clash = import("SD2PSX.MC2", other)
        assertTrue(clash.taken)
        assertEquals("sd2psx.mc2", clash.file.name)
        assertEquals(setOf("sd2psx.mc2"), cards.root.list()!!.toSet())

        assertEquals("SD2PSX-2.mc2", import(clash.name, other, keepBoth = true).file.name)
        assertEquals(setOf("sd2psx.mc2", "SD2PSX-2.mc2"), listed())
        assertArrayEquals(first, File(cards.root, "sd2psx.mc2").readBytes())
    }

    /** Replacing a card keeps the name it has, and the core reads a .MC2 as a card with spare bytes. */
    @Test
    fun aCardDoesNotReplaceOneTheCoreReadsAnotherWay() {
        file("CARD.MC2")
        val placed = import("CARD.MC2", card(8L shl 20))
        assertFalse(placed.taken)
        assertEquals("CARD-2.mc2", placed.file.name)
        assertEquals(setOf("CARD.MC2", "CARD-2.mc2"), cards.root.list()!!.toSet())
    }

    @Test
    fun anImportThatBreaksOffLeavesNothing() {
        file("mcd001.ps2")
        val broken = object : InputStream() {
            private var left = 9L shl 20
            override fun read(): Int = if (left-- > 0) 0 else throw IOException("the card was pulled out")
        }
        assertTrue(runCatching { placeCard(cards.root, "sd2psx.mc2", broken, keepBoth = false) }.isFailure)
        assertEquals(setOf("mcd001.ps2"), cards.root.list()!!.toSet())
    }

    private fun superblock(card: File) = File(card, "_pcsx2_superblock").writeBytes(ByteArray(8192))

    /** Zipped folder cards and picked folders are put together where neither the lists nor a slot can take half a card. */
    @Test
    fun aFolderCardIsACardOnceAllOfItIsThere() {
        fun place(): File = placeFolderCard(cards.root, "saves") { card ->
            superblock(card)
            assertTrue(File(card, "BASLUS-20776").mkdir())
            assertFalse(card.name in listed())
            assertFalse(card in MemcardCovers.cardFiles(cards.root))
        }
        assertEquals("saves", place().name)
        assertEquals("saves-2", place().name)
        assertEquals(setOf("saves", "saves-2"), cards.root.list()!!.toSet())
        assertEquals(setOf("BASLUS-20776", "_pcsx2_superblock"), File(cards.root, "saves").list()!!.toSet())
        assertEquals(listed(), MemcardCovers.cardFiles(cards.root).map { it.name }.toSet())
    }

    @Test
    fun aFolderCardImportThatFailsLeavesNothing() {
        val noCard = runCatching { placeFolderCard(cards.root, "photos") { File(it, "a.jpg").createNewFile() } }
        assertTrue(noCard.exceptionOrNull() is NotACard)
        val broken = runCatching { placeFolderCard(cards.root, "saves") { superblock(it); throw IOException("the storage is full") } }
        assertEquals("the storage is full", broken.exceptionOrNull()?.message)
        assertEquals(emptySet<String>(), cards.root.list()!!.toSet())
    }

    /** An app that was ended during an import left a part of the card, or of a folder card. */
    @Test
    fun theStartOfTheAppTakesAwayWhatAKilledImportLeft() {
        file("mcd001.ps2")
        file(".import.part")
        assertEquals(setOf("mcd001.ps2"), listed())
        removeUnfinishedImport(cards.root)
        assertEquals(setOf("mcd001.ps2"), cards.root.list()!!.toSet())

        superblock(cards.newFolder(".import.part"))
        assertEquals(setOf("mcd001.ps2"), listed())
        removeUnfinishedImport(cards.root)
        assertEquals(setOf("mcd001.ps2"), cards.root.list()!!.toSet())

        // The next import does not need the start of the app for it.
        superblock(cards.newFolder(".import.part"))
        assertEquals("sd2psx.mc2", import("sd2psx.mc2", card(8L shl 20)).file.name)
    }

    /** The app starts anew when the system had taken its screen away behind the file picker. */
    @Test
    fun theStartOfTheAppLeavesAnImportAloneThatIsUnderWay() {
        placeFolderCard(cards.root, "saves") {
            superblock(it)
            Thread { removeUnfinishedImport(cards.root) }.apply { start() }.join()
        }
        assertEquals(setOf("saves"), cards.root.list()!!.toSet())
    }

    /** Whether the data folder can be changed now. */
    private fun folderCanChange(): Boolean = MainActivityRuntime.beginDataRootChange().also { if (it) MainActivityRuntime.endDataRootChange() }

    /** The card would land in the folder that was the data folder before. */
    @Test
    fun theDataFolderStaysUntilAnImportIsDone() {
        assertTrue(folderCanChange())
        placeFolderCard(cards.root, "saves") {
            superblock(it)
            assertFalse(folderCanChange())
        }
        assertTrue(folderCanChange())
        assertTrue(runCatching { placeFolderCard(cards.root, "photos") {} }.isFailure)
        assertTrue(folderCanChange())
    }

    @Test
    fun aCardIsNotImportedWhileTheDataFolderChanges() {
        assertTrue(MainActivityRuntime.beginDataRootChange())
        try {
            assertTrue(runCatching { import("sd2psx.mc2", card(8L shl 20)) }.isFailure)
            assertEquals(emptySet<String>(), cards.root.list()!!.toSet())
            // Whoever changes it goes on.
            assertFalse(folderCanChange())
        } finally {
            MainActivityRuntime.endDataRootChange()
        }
    }

    /** The data folder does not change while a game runs. */
    @Test
    fun aCardIsImportedWhileAGameRuns() {
        MainActivityRuntime.eState.value = EmuState.PAUSED
        try {
            assertEquals("sd2psx.mc2", import("sd2psx.mc2", card(8L shl 20)).file.name)
        } finally {
            MainActivityRuntime.eState.value = EmuState.STOPPED
        }
        assertTrue(folderCanChange())
    }

    private companion object {
        const val PS1_CARD = 128L * 1024
    }
}
