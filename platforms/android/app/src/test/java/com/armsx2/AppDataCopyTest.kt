// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import java.io.File
import java.io.IOException
import java.nio.file.Files
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class AppDataCopyTest {
    @get:Rule val temp = TemporaryFolder()
    private val source by lazy { temp.newFolder("old") }
    private val destination by lazy { temp.newFolder("new") }

    private fun File.seed(path: String, contents: String = path) = resolve(path).apply {
        parentFile!!.mkdirs()
        writeText(contents)
    }

    @Test fun copiesUserDataAndKeepsOriginals() {
        source.seed("bios/bios.bin")
        source.seed("cache/shader")
        assertFalse(AppDataCopy.hasData(source))
        source.seed("achievements.ini")
        // achievements.ini is user data: it carries the RetroAchievements sign-in.
        assertTrue(AppDataCopy.hasData(source))
        val files = listOf("memcards/mcd001.ps2", "memcards/folder/game/data", "sstates/game.p2s",
            "memcard-backups/mcd001.ps2/backup.zip", "gamesettings/game.ini", "arcade/sram")
        files.forEach { source.seed(it) }
        source.resolve(files.first()).writeBytes(ByteArray(8650752) { it.toByte() })
        AppDataCopy.copy(source, destination)
        files.forEach { assertArrayEquals(source.resolve(it).readBytes(), destination.resolve(it).readBytes()) }
        assertArrayEquals(source.resolve("achievements.ini").readBytes(),
            destination.resolve("achievements.ini").readBytes())
        assertFalse(destination.resolve("bios").exists())
        assertFalse(destination.resolve("cache").exists())
    }

    /** What [AppDataCopy] moved out of the way: path under the copy's own folder -> contents. */
    private fun replaced(): Map<String, String> {
        val runs = destination.resolve(AppDataCopy.REPLACED_DIR).listFiles().orEmpty()
        return runs.flatMap { run ->
            run.walkTopDown().filter { it.isFile }.map { it.relativeTo(run).invariantSeparatorsPath to it.readText() }
        }.toMap()
    }

    private fun leftovers() = destination.walkTopDown().filter { it.name.startsWith(".armsx2-") }.toList()

    // Internal storage, to the SD card, play, and back: the first folder still has the originals.
    @Test fun movingBackTakesTheNewerFilesAndKeepsTheOldOnes() {
        source.seed("memcards/mcd001.ps2", "saves")
        source.seed("gamesettings/game.ini", "a=1")
        source.seed("achievements.ini", "LastScore=5")
        AppDataCopy.copy(source, destination)
        destination.seed("memcards/mcd001.ps2", "more saves")
        destination.seed("gamesettings/game.ini", "a=2")
        destination.seed("achievements.ini", "LastScore=10")

        AppDataCopy.copy(destination, source)

        assertEquals("more saves", source.resolve("memcards/mcd001.ps2").readText())
        assertEquals("a=2", source.resolve("gamesettings/game.ini").readText())
        assertEquals("LastScore=10", source.resolve("achievements.ini").readText())
        val run = source.resolve(AppDataCopy.REPLACED_DIR).listFiles()!!.single()
        assertEquals("saves", run.resolve("memcards/mcd001.ps2").readText())
        assertEquals("a=1", run.resolve("gamesettings/game.ini").readText())
        assertEquals("LastScore=5", run.resolve("achievements.ini").readText())
        assertEquals("more saves", destination.resolve("memcards/mcd001.ps2").readText())
    }

    @Test fun replacesTheBlankCardOfAFolderThatHasBooted() {
        source.seed("memcards/mcd001.ps2", "real save")
        destination.seed("memcards/mcd001.ps2").writeBytes(ByteArray(1024) { 0xFF.toByte() })
        AppDataCopy.copy(source, destination)
        assertEquals("real save", destination.resolve("memcards/mcd001.ps2").readText())
    }

    // Switched without copying, booted once, and now going back: the blank card has nothing to keep.
    @Test fun aBlankCardNeverReplacesOneWithSaves() {
        source.seed("memcards/mcd001.ps2").writeBytes(ByteArray(1024) { 0xFF.toByte() })
        source.seed("sstates/save")
        destination.seed("memcards/mcd001.ps2", "real save")
        AppDataCopy.copy(source, destination)
        assertEquals("real save", destination.resolve("memcards/mcd001.ps2").readText())
        assertTrue(destination.resolve("sstates/save").exists())
        assertTrue(replaced().isEmpty())
    }

    // A folder card is replaced whole: the other card's saves must not turn up inside it.
    @Test fun replacesAFolderCardAsOneCard() {
        source.seed("memcards/card/GAME1/data", "mine")
        destination.seed("memcards/card/GAME1/data", "theirs")
        destination.seed("memcards/card/GAME2/data", "theirs")
        AppDataCopy.copy(source, destination)
        val card = destination.resolve("memcards/card")
        assertEquals("mine", card.resolve("GAME1/data").readText())
        assertFalse(card.resolve("GAME2").exists())
        assertEquals(
            mapOf("memcards/card/GAME1/data" to "theirs", "memcards/card/GAME2/data" to "theirs"), replaced())
        assertTrue(leftovers().isEmpty())
    }

    @Test fun finishesAFolderCardAnInterruptedCopyStarted() {
        source.seed("memcards/card/GAME1/data", "one")
        source.seed("memcards/card/GAME2/data", "two")
        destination.seed("memcards/card/GAME1/data", "one")
        AppDataCopy.copy(source, destination)
        assertEquals("two", destination.resolve("memcards/card/GAME2/data").readText())
        assertTrue(replaced().isEmpty())
    }

    @Test fun aCancelledCopyLeavesTheDestinationsFilesInPlace() {
        source.seed("memcards/card.ps2", "new")
        destination.seed("memcards/card.ps2", "old")
        assertThrows(IOException::class.java) {
            AppDataCopy.copy(source, destination) { if (leftovers().isNotEmpty()) throw IOException() }
        }
        assertEquals("old", destination.resolve("memcards/card.ps2").readText())
        assertTrue(replaced().isEmpty())
        assertTrue(leftovers().isEmpty())
    }

    // Both copies are made, then the second rename fails: the first one is undone.
    @Test fun aFailedSwapPutsTheDestinationsFilesBack() {
        source.seed("sstates/save", "new state")
        source.seed("memcards/card.ps2", "new card")
        destination.seed("sstates/save", "old state")
        destination.seed("memcards/card.ps2", "old card")
        val cards = destination.resolve("memcards")
        try {
            assertThrows(IOException::class.java) {
                AppDataCopy.copy(source, destination) { if (leftovers().size == 2) cards.setWritable(false) }
            }
        } finally {
            cards.setWritable(true)
        }
        assertEquals("old state", destination.resolve("sstates/save").readText())
        assertEquals("old card", destination.resolve("memcards/card.ps2").readText())
        assertTrue(replaced().isEmpty())
    }

    @Test fun refusesAFolderWhereTheOtherSideHasAFile() {
        source.seed("sstates/save")
        source.seed("memcards/card.ps2")
        destination.seed("memcards/card.ps2/inside")
        val conflict = assertThrows(AppDataCopy.Conflict::class.java) { AppDataCopy.copy(source, destination) }
        assertEquals("memcards/card.ps2", conflict.relativePath)
        assertFalse(destination.resolve("sstates/save").exists())
    }

    @Test fun interruptedCopyCanResumeWithoutReplacingFiles() {
        source.seed("sstates/save")
        source.seed("memcards/card.ps2")
        destination.seed("memcards/other.ps2")
        assertThrows(IOException::class.java) {
            AppDataCopy.copy(source, destination) {
                if (destination.resolve("sstates/save").exists()) throw IOException()
            }
        }
        assertTrue(destination.resolve("sstates/save").exists())
        assertFalse(destination.resolve("memcards/card.ps2").exists())
        AppDataCopy.copy(source, destination)
        assertEquals("memcards/card.ps2", destination.resolve("memcards/card.ps2").readText())
        assertTrue(destination.resolve("memcards/other.ps2").exists())
    }

    @Test fun rejectsOverlappingFoldersAndLinks() {
        val card = source.seed("memcards/card.ps2")
        assertThrows(IOException::class.java) { AppDataCopy.copy(source, card.parentFile!!) }
        assertThrows(IOException::class.java) { AppDataCopy.copy(card.parentFile!!, source) }
        val outside = temp.newFolder("other")
        Files.createSymbolicLink(destination.resolve("memcards").toPath(), outside.toPath())
        assertThrows(IOException::class.java) { AppDataCopy.copy(source, destination) }
        assertFalse(outside.resolve("card.ps2").exists())
    }
}
