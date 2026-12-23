// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.ps2

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/** The names PS2 Mode gives a file it imports and shows for a song. */
class Ps2MediaNameTest {
    private fun title(name: String) = Ps2Media.songTitle(Ps2Media.Item("/music/$name", name, "music", "/music"))

    @Test fun aLeadingTrackNumberIsLeftOut() {
        assertEquals("Song", title("01 Song.mp3"))
        assertEquals("Song (2)", title("01 - Song (2).mp3"))
        assertEquals("(Intro)", title("01 (Intro).mp3"))
        assertEquals("99 Balloons", title("3. 99 Balloons.mp3"))
        assertEquals("1999", title("02 1999.mp3"))
    }

    @Test fun aNameThatIsOnlyANumberIsKeptWhole() {
        assertEquals("01", title("01.mp3"))
        // The second "01.mp3" that was imported.
        assertEquals("01 (2)", title("01 (2).mp3"))
        assertEquals("01 - (12)", title("01 - (12).mp3"))
    }

    @Test fun anImportedFileStaysInItsFolder() {
        assertEquals("song.mp3", Ps2Media.fileName("song.mp3", "primary:Music/other.mp3"))
        assertEquals("song.mp3", Ps2Media.fileName("../../files/song.mp3", null))
        assertEquals("song.mp3", Ps2Media.fileName("/storage/song.mp3", null))
        assertEquals("other.mp3", Ps2Media.fileName(null, "primary:Music/other.mp3"))
        assertNull(Ps2Media.fileName(null, null))
    }
}
