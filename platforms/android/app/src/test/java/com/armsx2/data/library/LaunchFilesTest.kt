// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.data.library

import org.junit.Assert.*
import org.junit.Test

class LaunchFilesTest {
    @Test fun normalGamesAndOpaqueIdsRemainLaunchable() {
        for (name in listOf("Game.bin", "Game.CHd", "game.m3u", "Game.gs.zst", "Game.elf", "12345", "", "Game.unknown")) {
            assertNull(name, LaunchFiles.problem(name))
        }
        assertTrue(LaunchFiles.inLibrary("Game.BIN"))
        assertFalse(LaunchFiles.inLibrary("._Game.BIN"))
        assertFalse(LaunchFiles.inLibrary("game.cue"))
        assertFalse(LaunchFiles.inLibrary("game.zip"))
        assertTrue("cue" in LaunchFiles.pickerExtensions)
        assertTrue("gs.zst" in LaunchFiles.pickerExtensions)
        assertFalse("zip" in LaunchFiles.pickerExtensions)
    }

    @Test fun distinguishAnArchiveFromItsMetadata() {
        assertEquals(FileProblem.Archive, LaunchFiles.problem("game.ZiP"))
        assertEquals(FileProblem.Companion, LaunchFiles.problem("._game.zip"))
        assertEquals(FileProblem.Companion, LaunchFiles.problem("Game.txt"))
        assertEquals(FileProblem.Companion, LaunchFiles.problem("card.ps2"))
    }

    @Test fun selectTheDataTrackAndIgnoreAudio() {
        val sheet = "FILE audio.bin BINARY\n TRACK 01 AUDIO\n FILE \"Game Disc.BIN\" BINARY\n TRACK 02 MODE2/2352\n INDEX 01 00:00:00"
        assertEquals("Game Disc.BIN", LaunchFiles.cueTrack(sheet))
        assertEquals("data.iso", LaunchFiles.cueTrack("\uFEFFfile data.iso binary\r\n track 01 mode1/2048"))
        assertNull(LaunchFiles.cueTrack("$sheet\n FILE next.bin BINARY\n TRACK 03 MODE1/2352"))
        assertNull(LaunchFiles.cueTrack("FILE audio.bin BINARY\n TRACK 01 AUDIO"))
        assertNull(LaunchFiles.cueTrack("FILE ../other.bin BINARY\n TRACK 01 MODE1/2352"))
        assertNull(LaunchFiles.cueTrack("FILE other.cue BINARY\n TRACK 01 MODE1/2352"))
        assertNull(LaunchFiles.cueTrack("FILE data.bin BINARY\n TRACK 01 MODE1/2352\n INDEX 01 00:02:00"))
    }
}
