// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.ps2

import java.io.ByteArrayInputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** What PS2 Mode's Import leaves in the music and videos folders. */
class Ps2MediaImportTest {
    @get:Rule val root = TemporaryFolder()
    private lateinit var music: File

    @Before fun aFolderWithASong() {
        music = root.newFolder("music")
        File(music, "01.mp3").writeText("first album")
    }

    private fun add(name: String, text: String) = Ps2Media.addFile(music, name) { ByteArrayInputStream(text.toByteArray()) }

    /** The folder: every file, with what is in it. */
    private fun folder(): Map<String, String> = music.listFiles()!!.associate { it.name to it.readText() }.toSortedMap()

    @Test fun aSongIsCopiedUnderItsName() {
        assertTrue(add("02.mp3", "second song"))
        assertEquals(mapOf("01.mp3" to "first album", "02.mp3" to "second song"), folder())
    }

    @Test fun aFileAlreadyInTheFolderIsKeptAsItIs() {
        val song = File(music, "01.mp3")
        assertTrue(Ps2Media.addFile(music, song.name) { song.inputStream() })
        assertEquals(mapOf("01.mp3" to "first album"), folder())
    }

    @Test fun anotherFileOfTheSameNameGoesBesideTheFirst() {
        assertTrue(add("01.mp3", "other album"))
        assertTrue(add("01.mp3", "third album"))
        assertEquals(mapOf("01.mp3" to "first album", "01 (2).mp3" to "other album", "01 (3).mp3" to "third album"), folder())
        assertTrue(add("01.mp3", "other album"))
        assertEquals(3, folder().size)
    }

    @Test fun anEmptyFileOfTheNameIsWrittenOver() {
        File(music, "02.mp3").createNewFile()
        assertTrue(add("02.mp3", "second song"))
        assertEquals(mapOf("01.mp3" to "first album", "02.mp3" to "second song"), folder())
    }

    /** Files longer than what is compared at a time, alike but for their end. */
    @Test fun filesThatDifferOnlyAtTheirEndAreNotTheSame() {
        val film = "x".repeat(200_000)
        assertTrue(add("film.mp4", film))
        assertTrue(add("film.mp4", film + "y"))
        assertTrue(add("film.mp4", film.dropLast(1)))
        assertTrue(add("film.mp4", film.dropLast(1) + "z"))
        assertTrue(add("film.mp4", film))
        val lengths = folder().filterKeys { it.startsWith("film") }.mapValues { it.value.length }
        assertEquals(mapOf("film.mp4" to 200_000, "film (2).mp4" to 200_001, "film (3).mp4" to 199_999, "film (4).mp4" to 200_000), lengths)
    }

    /** A source that reads a few bytes at a time and, with [breaks], fails before its end. */
    private class Slow(private val text: String, private val breaks: Boolean, private val each: () -> Unit) : InputStream() {
        private var at = 0
        override fun read(): Int {
            each()
            if (at < text.length) return text[at++].code
            if (breaks) throw IOException("the card was pulled out")
            return -1
        }
        override fun read(into: ByteArray, from: Int, length: Int): Int {
            var n = 0
            while (n < minOf(length, 3)) {
                val c = read()
                if (c < 0) break
                into[from + n++] = c.toByte()
            }
            return if (n == 0) -1 else n
        }
    }

    @Test fun aCopyThatFailsLeavesNothingAndHarmsNothing() {
        for (name in listOf("01.mp3", "02.mp3")) {
            val ok = runCatching { Ps2Media.addFile(music, name) { Slow("half a song", breaks = true) {} } }.getOrDefault(false)
            assertFalse(ok)
            assertEquals(mapOf("01.mp3" to "first album"), folder())
        }
        assertFalse(Ps2Media.addFile(music, "02.mp3") { null })
        assertFalse(add("no such folder/02.mp3", "a song"))
        assertEquals(mapOf("01.mp3" to "first album"), folder())
    }

    @Test fun aFileIsNotListedUntilItIsWhole() {
        val listed = HashSet<String>()
        assertTrue(Ps2Media.addFile(music, "02.mp3") {
            Slow("a whole song", breaks = false) { music.list()!!.filterTo(listed) { !it.startsWith(".") } }
        })
        assertEquals(setOf("01.mp3"), listed)
        assertEquals("a whole song", File(music, "02.mp3").readText())
    }

    @Test fun whatAnInterruptedImportLeftIsGoneAfterTheNext() {
        // The app ended in the middle of a copy: whatever it had written so far is still there.
        var midway = emptySet<String>()
        Ps2Media.addFile(music, "02.mp3") { Slow("a whole song", breaks = false) { midway = music.list()!!.toSet() } }
        val left = midway - "01.mp3"
        assertEquals(1, left.size)
        File(music, "02.mp3").delete()
        File(music, left.single()).writeText("half of a much longer song")
        assertTrue(add("03.mp3", "new"))
        assertEquals(mapOf("01.mp3" to "first album", "03.mp3" to "new"), folder())
    }
}
