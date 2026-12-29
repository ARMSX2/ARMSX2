// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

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

/** The app's own copy of a music track or menu sound the player picks. */
class ImportedSoundTest {
    @get:Rule val folder = TemporaryFolder()
    private lateinit var track: File

    @Before fun aTrackInUse() {
        track = File(folder.root, "pause_music_custom").apply { writeText("the track in use") }
    }

    private fun folder() = folder.root.listFiles()!!.associate { it.name to it.readText() }

    @Test fun aPickedFileTakesTheOldOnesPlace() {
        assertTrue(importSound(track) { ByteArrayInputStream("new".toByteArray()) })
        assertEquals(mapOf(track.name to "new"), folder())
        val first = File(folder.root, "library_music_custom")
        assertTrue(importSound(first) { ByteArrayInputStream("another".toByteArray()) })
        assertEquals("another", first.readText())
    }

    @Test fun theFileInPlaceCanBePickedAgain() {
        assertTrue(importSound(track) { track.inputStream() })
        assertEquals(mapOf(track.name to "the track in use"), folder())
    }

    @Test fun anImportThatFailsLeavesTheTrackInUse() {
        val breaks = object : InputStream() {
            private var left = 3
            override fun read(): Int = if (left-- > 0) 'x'.code else throw IOException("the card was pulled out")
        }
        assertFalse(importSound(track) { breaks })
        assertFalse(importSound(track) { null })
        assertFalse(importSound(track) { throw IOException("not there") })
        assertFalse(importSound(track) { ByteArrayInputStream(ByteArray(0)) })
        assertEquals(mapOf(track.name to "the track in use"), folder())
    }

    @Test fun whatAnInterruptedImportLeftIsNeverUsed() {
        // The app ended in the middle of a copy: what it had written so far is still there.
        var midway = emptySet<String>()
        importSound(track) {
            object : InputStream() {
                private var left = 9000
                override fun read(): Int {
                    if (left == 1) midway = folder().keys
                    return if (left-- > 0) 'x'.code else -1
                }
            }
        }
        val leftover = File(folder.root, (midway - track.name).single()).apply { writeText("half a song") }
        track.writeText("the track in use")
        assertFalse(importSound(track) { null })
        assertEquals("the track in use", track.readText())
        assertFalse(leftover.exists())
    }
}
