// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.ps2

import com.armsx2.memcard.CardImage
import com.armsx2.ui.ps2.Ps2Saves.Result
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

/** Whether the card PS2 Mode's Browser built for a copy or a delete may take the place of the player's card. */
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
        val older = mapOf("icon.sys" to bytes(964, 8), "bank0" to bytes(9000, 9), "bank1" to bytes(10, 9))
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
}
