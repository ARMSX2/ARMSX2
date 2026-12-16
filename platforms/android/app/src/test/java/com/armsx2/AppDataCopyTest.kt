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

    @Test fun replacesBlankBootCreatedCard() {
        source.seed("memcards/mcd001.ps2", "real save")
        destination.resolve("memcards").mkdirs()
        destination.resolve("memcards/mcd001.ps2").writeBytes(ByteArray(1024) { 0xFF.toByte() })
        AppDataCopy.copy(source, destination)
        assertEquals("real save", destination.resolve("memcards/mcd001.ps2").readText())
    }

    @Test fun refusesDifferentNonBlankCard() {
        source.seed("memcards/mcd001.ps2", "source save")
        destination.resolve("memcards").mkdirs()
        destination.resolve("memcards/mcd001.ps2").writeBytes(ByteArray(1024) { 0x11.toByte() })
        assertThrows(AppDataCopy.Conflict::class.java) { AppDataCopy.copy(source, destination) }
        assertEquals("source save", source.resolve("memcards/mcd001.ps2").readText())
    }

    @Test fun refusesDifferentFilesBeforeCopyingAnything() {
        source.seed("sstates/save")
        source.seed("memcards/card.ps2", "old")
        val existing = destination.seed("memcards/card.ps2", "new")
        val conflict = assertThrows(AppDataCopy.Conflict::class.java) { AppDataCopy.copy(source, destination) }
        assertEquals("memcards/card.ps2", conflict.relativePath)
        assertEquals("new", existing.readText())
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
