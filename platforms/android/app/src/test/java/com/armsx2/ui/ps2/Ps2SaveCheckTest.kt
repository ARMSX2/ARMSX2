// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.ps2

import com.armsx2.memcard.CardImage
import com.armsx2.memcard.Ps2MemoryCard
import com.armsx2.ui.ps2.Ps2Saves.Result
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

/**
 * Whether the card PS2 Mode's Browser built for a copy or a delete may take the place of the player's card, and
 * whether a save copied to a folder card may take the place of the one there.
 */
class Ps2SaveCheckTest {
    @get:Rule val folder = TemporaryFolder()

    private val ratchet = mapOf("icon.sys" to bytes(964, 1), "save.bin" to bytes(5000, 2), "empty" to bytes(0, 0))
    private val sly = mapOf("icon.sys" to bytes(964, 3), "slot1" to bytes(40_000, 4), "slot2" to bytes(1024, 5))
    private val jak = mapOf("icon.sys" to bytes(964, 6), "bank0" to bytes(3000, 7))

    private fun bytes(size: Int, seed: Int) = ByteArray(size) { (it * 7 + it / 256 + seed).toByte() }

    private fun card(vararg content: Pair<String, Any?>): File = CardImage.write(folder.newFile(), mapOf(*content))

    private val from by lazy { card("JAK" to jak) }

    /** JAK copied from [from]. */
    private fun copied(old: File, new: File) = Ps2Saves.check(old, new, "JAK", from)

    /** JAK deleted. */
    private fun deleted(old: File, new: File) = Ps2Saves.check(old, new, "JAK", null)

    @Test fun aCopyThatLeftTheOtherSavesAloneIsTaken() {
        assertEquals(Result.OK, copied(card("RATCHET" to ratchet, "SLY" to sly), card("SLY" to sly, "RATCHET" to ratchet, "JAK" to jak)))
        assertEquals(Result.OK, copied(card(), card("JAK" to jak)))
    }

    @Test fun aCopyOverASaveIsTakenWithTheNewOneInItsPlace() {
        assertEquals(Result.OK, copied(card("JAK" to older, "SLY" to sly), card("JAK" to jak, "SLY" to sly)))
    }

    @Test fun aDeleteThatLeftTheOtherSavesAloneIsTaken() {
        assertEquals(Result.OK, deleted(card("RATCHET" to ratchet, "JAK" to jak, "SLY" to sly), card("RATCHET" to ratchet, "SLY" to sly)))
        assertEquals(Result.OK, deleted(card("JAK" to jak), card()))
    }

    @Test fun aCardWithoutTheChangeIsNot() {
        assertEquals(Result.NO_SPACE, copied(card("SLY" to sly), card("SLY" to sly)))
        assertEquals(Result.FAILED, deleted(card("JAK" to jak), card("JAK" to jak)))
    }

    @Test fun aCardThatLostAnotherSaveIsNot() {
        assertEquals(Result.FAILED, copied(card("RATCHET" to ratchet, "SLY" to sly), card("SLY" to sly, "JAK" to jak)))
        assertEquals(Result.FAILED, deleted(card("RATCHET" to ratchet, "JAK" to jak, "SLY" to sly), card("RATCHET" to ratchet)))
    }

    @Test fun aCardThatLostAnEmptySaveFolderIsNot() {
        assertEquals(Result.FAILED, copied(card("NEW" to emptyMap<String, Any>()), card("JAK" to jak)))
    }

    @Test fun aCardWithAnotherSaveCutShortIsNot() {
        val old = card("SLY" to sly)
        for (slot1 in listOf(bytes(39_000, 4), bytes(40_000, 4).also { it.fill(-1, 39_000) }))
            assertEquals(Result.FAILED, copied(old, card("SLY" to sly + ("slot1" to slot1), "JAK" to jak)))
        assertEquals(Result.FAILED, copied(old, card("SLY" to sly - "slot2", "JAK" to jak)))
    }

    @Test fun aCardWithTheCopyItselfCutShortIsNot() {
        assertEquals(Result.FAILED, copied(card(), card("JAK" to jak + ("bank0" to bytes(2000, 7)))))
        assertEquals(Result.FAILED, copied(card(), card("JAK" to jak - "bank0")))
    }

    @Test fun aCardThatLostWhatIsNotInASaveIsNot() {
        val boot = "BOOT.ELF" to bytes(2000, 9)
        assertEquals(Result.FAILED, copied(card(boot), card("JAK" to jak)))
        assertEquals(Result.OK, copied(card(boot), card(boot, "JAK" to jak)))
        val nested = "TOOLS" to mapOf("cfg" to mapOf("a.txt" to bytes(100, 9)))
        assertEquals(Result.FAILED, copied(card(nested), card("TOOLS" to mapOf("cfg" to emptyMap<String, Any>()), "JAK" to jak)))
        assertEquals(Result.OK, copied(card(nested), card(nested, "JAK" to jak)))
    }

    /** There is nothing left of it to lose, and the card must stay one that can be tidied up. */
    @Test fun aFileThatWasBrokenAlreadyDoesNotStandInTheWay() {
        val broken = "SLY" to sly + ("slot1" to null)
        assertEquals(Result.OK, copied(card(broken), card("SLY" to sly - "slot1", "JAK" to jak)))
        assertEquals(Result.FAILED, copied(card(broken), card("SLY" to sly - "slot1" - "slot2", "JAK" to jak)))
    }

    @Test fun aCardThatCannotBeReadIsNotReplaced() {
        val new = card("JAK" to jak)
        assertEquals(Result.FAILED, copied(folder.newFile().apply { writeBytes(bytes(512 * 1024, 1)) }, new))
        // Its first folder cannot be read whole: its second cluster is not in use.
        val torn = card("RATCHET" to ratchet, "SLY" to sly)
        java.io.RandomAccessFile(torn, "rw").use { it.seek(2 * 1024L); it.write(byteArrayOf(-1, -1, -1, 0x7F)) }
        assertEquals(Result.FAILED, copied(torn, new))
    }

    /** What is broken on the card a save comes from would go over a good save of its name. */
    @Test fun aSaveThatCannotBeReadWholeIsNotCopied() {
        val torn = card("JAK" to jak + ("bank1" to null))
        // The core may leave the file out, or make one with what it could read of it.
        for (copy in listOf(jak, jak + ("bank1" to bytes(0, 0)), jak + ("bank1" to bytes(1024, 8)))) {
            assertEquals(Result.FAILED, Ps2Saves.check(card("JAK" to older), card("JAK" to copy), "JAK", torn))
            val to = folderCard("JAK" to older, "SLY" to sly)
            assertFalse(Ps2Saves.put(torn, folderCard("JAK" to copy), to, "JAK"))
            assertHolds(to, "JAK" to older, "SLY" to sly)
        }
    }

    @Test fun aSaveFromAFolderCardIsComparedToo() {
        val cards = folderCard("JAK" to jak, "SLY" to sly)
        fun copied(new: File) = Ps2Saves.check(card("SLY" to sly), new, "JAK", cards)
        assertEquals(Result.OK, copied(card("SLY" to sly, "JAK" to jak)))
        assertEquals(Result.FAILED, copied(card("SLY" to sly, "JAK" to jak - "bank0")))
        assertEquals(Result.FAILED, copied(card("SLY" to sly, "JAK" to jak + ("bank0" to bytes(2999, 7)))))
    }

    /** The storage ran out while the core turned the card the save is from into a folder card. */
    @Test fun aCopyThatLacksSomethingDoesNotReplaceASaveOnAFolderCard() {
        val lacking = listOf(
            jak - "bank0", jak + ("bank0" to bytes(2000, 7)), jak + ("bank0" to bytes(0, 0)), jak + ("bank0" to bytes(3000, 7).also { it.fill(0, 2900) }),
        )
        for (save in lacking) {
            val to = folderCard("JAK" to older, "SLY" to sly)
            assertFalse(Ps2Saves.put(from, folderCard("JAK" to save), to, "JAK"))
            assertHolds(to, "JAK" to older, "SLY" to sly)
            // Nor does it stay where there was none.
            val without = folderCard("SLY" to sly)
            assertFalse(Ps2Saves.put(from, folderCard("JAK" to save), without, "JAK"))
            assertHolds(without, "SLY" to sly)
        }
    }

    @Test fun aWholeCopyReplacesTheSaveOnAFolderCard() {
        for (card in listOf(from, folderCard("JAK" to jak))) for (there in listOf(arrayOf("JAK" to older, "SLY" to sly), arrayOf("SLY" to sly))) {
            val to = folderCard(*there)
            assertTrue(Ps2Saves.put(card, folderCard("JAK" to jak), to, "JAK"))
            assertHolds(to, "JAK" to jak, "SLY" to sly)
        }
    }

    /** What an app that was ended in the middle of a copy left there is no part of the next one. */
    @Test fun whatACopyCutShortLeftDoesNotStandInTheWay() {
        val to = folderCard("JAK" to older, "_pcsx2_copy" to mapOf("half" to bytes(10, 1)), "_pcsx2_deleted_JAK" to sly)
        File(to, "_pcsx2_copy/JAK").mkdirs()
        File(to, "_pcsx2_copy/JAK/old").writeBytes(bytes(10, 1))
        assertTrue(Ps2Saves.put(from, folderCard("JAK" to jak), to, "JAK"))
        assertHolds(to, "JAK" to jak)
    }

    /** The core writes some characters of a name on a card as "_" in a folder card. */
    @Test fun aFileWithANameOnlyACardCanHaveIsFoundInTheCopy() {
        val card = card("JAK" to mapOf("a:b<c>" to bytes(10, 1), "end. ." to bytes(20, 2), "in.side" to bytes(30, 3)))
        val save = mapOf("a_b_c_" to bytes(10, 1), "end___" to bytes(20, 2), "in.side" to bytes(30, 3))
        val to = folderCard("JAK" to older)
        assertTrue(Ps2Saves.put(card, folderCard("JAK" to save), to, "JAK"))
        assertHolds(to, "JAK" to save)
        assertEquals(Result.OK, Ps2Saves.check(card(), card, "JAK", to))
    }

    /** A .mc2 is played from a file beside it that has the spare bytes of each page, and has the saves of that session once
     *  the core has closed it. */
    @Test fun theSavesOfTheLastSessionAreShown() {
        val card = CardImage.write(File(folder.root, "sd2psx.mc2"), mapOf("SLY" to sly))
        val pages = card("SLY" to sly, "JAK" to jak).readBytes().toList().chunked(512)
        val played = File(folder.root, "sd2psx.mc2x").apply { writeBytes(pages.flatMap { it + List<Byte>(16) { 0 } }.toByteArray()) }
        fun at(cardTime: Long, playedTime: Long) = card.setLastModified(cardTime) && played.setLastModified(playedTime)
        assertTrue(at(1_700_000_000_000, 1_700_000_060_000))
        assertEquals(listOf("SLY", "JAK"), Ps2MemoryCard.saveNames(card))
        // A backup restored since is what the core plays.
        assertTrue(at(1_700_000_060_000, 1_700_000_000_000))
        assertEquals(listOf("SLY"), Ps2MemoryCard.saveNames(card))
        // Cut short while it was made.
        val whole = played.readBytes()
        played.writeBytes(whole.copyOf(whole.size / 2))
        assertTrue(at(1_700_000_000_000, 1_700_000_060_000))
        assertEquals(listOf("SLY"), Ps2MemoryCard.saveNames(card))
        played.writeBytes(whole)
        // Formatted in that session.
        card.writeBytes(ByteArray(512 * 1024) { -1 })
        assertTrue(at(1_700_000_000_000, 1_700_000_060_000))
        assertTrue(Ps2Saves.formatted(card))
        assertTrue(at(1_700_000_060_000, 1_700_000_000_000))
        assertFalse(Ps2Saves.formatted(card))
    }

    private val older = mapOf("icon.sys" to bytes(964, 8), "bank0" to bytes(9000, 9), "bank1" to bytes(10, 9))

    /** A folder card with [content], the core's own files in it left out. */
    private fun folderCard(vararg content: Pair<String, Map<String, ByteArray>>): File = folder.newFolder().also { card ->
        File(card, "_pcsx2_superblock").writeBytes(bytes(10, 1))
        for ((save, files) in content) {
            File(card, save).mkdirs()
            for ((name, data) in files) File(card, "$save/$name").writeBytes(data)
        }
    }

    private fun assertHolds(card: File, vararg content: Pair<String, Map<String, ByteArray>>) {
        assertEquals(content.map { it.first }.toSet() + "_pcsx2_superblock", card.list()!!.toSet())
        for ((save, files) in content) assertEquals(
            save, files.mapValues { it.value.toList() }, File(card, save).listFiles()!!.associate { it.name to it.readBytes().toList() },
        )
    }
}
