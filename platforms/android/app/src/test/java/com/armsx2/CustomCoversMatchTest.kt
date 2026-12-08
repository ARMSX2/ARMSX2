package com.armsx2

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

/**
 * Which of the player's own covers a game takes, and whether it was set for the game on purpose
 * (covers/custom) or is box art from the covers folder itself. Only the first outranks the game's
 * save icon: a folder of downloaded box art hid the icons of every game it had a cover for.
 */
class CustomCoversMatchTest {
    private val root = File("/data/ARMSX2/covers")
    private val custom = File(root, "custom")

    /** A [CustomCovers.loadAll] map: the picker's folder first, then the covers folder's own. */
    private fun coverMap(vararg files: File): Map<String, File> {
        val byStem = HashMap<String, File>()
        for (f in files.sortedBy { if (CustomCovers.inCustomFolder(it)) 0 else 1 }) {
            byStem.putIfAbsent(f.nameWithoutExtension.lowercase(), f)
        }
        return byStem
    }

    // The library's keys for a game: its ROM file name, its serial, its title.
    private val batman = listOf("Batman - Rise of Sin Tzu (USA)", "SLUS-20709", "Batman: Rise of Sin Tzu")

    @Test
    fun boxArtInTheCoversFolderIsNotSetByHand() {
        assertFalse(CustomCovers.inCustomFolder(File(root, "SLUS-20709_3d.png")))
        assertFalse(CustomCovers.inCustomFolder(File(root, "SLUS-20709.jpg")))
        assertTrue(CustomCovers.inCustomFolder(File(custom, "Batman - Rise of Sin Tzu (USA).png")))
    }

    @Test
    fun theCoversFolderOwnStillMatchAsBefore() {
        val flat = File(root, "SLUS-20709.jpg")
        val case = File(root, "SLUS-20709_3d.png")
        val map = coverMap(flat, case)
        assertEquals(case, CustomCovers.matchKeys(map, batman, use3d = true))
        assertEquals(flat, CustomCovers.matchKeys(map, batman, use3d = false))
        assertFalse(CustomCovers.inCustomFolder(CustomCovers.matchKeys(map, batman, use3d = true)!!))
    }

    @Test
    fun aCoverSetByHandWinsOverTheFoldersThreeDCase() {
        // One set by hand by serial, and the folder's 3D case of the same serial. Under one key
        // the _3d name is looked at first, but the one set by hand must still win.
        val picked = File(custom, "SLUS-20709.png")
        val case = File(root, "SLUS-20709_3d.png")
        val map = coverMap(picked, case)
        assertEquals(picked, CustomCovers.matchKeys(map, listOf("SLUS-20709"), use3d = true))
    }

    @Test
    fun aCoverSetByHandWinsUnderAnyOfTheGamesNames() {
        // Set by title, while the covers folder has box art named after the ROM file.
        val picked = File(custom, "Batman_ Rise of Sin Tzu.png")
        val boxArt = File(root, "Batman - Rise of Sin Tzu (USA).jpg")
        val map = coverMap(picked, boxArt)
        assertEquals(picked, CustomCovers.matchKeys(map, batman, use3d = false))
        assertEquals(picked, CustomCovers.matchKeys(map, batman, use3d = true))
    }

    @Test
    fun keysKeepTheirOrderAmongTheFoldersOwn() {
        val byFile = File(root, "Batman - Rise of Sin Tzu (USA).png")
        val bySerial = File(root, "SLUS-20709.png")
        assertEquals(byFile, CustomCovers.matchKeys(coverMap(byFile, bySerial), batman, use3d = false))
        assertEquals(bySerial, CustomCovers.matchKeys(coverMap(bySerial), batman, use3d = false))
    }

    @Test
    fun noCoverOfThePlayersOwn() {
        assertNull(CustomCovers.matchKeys(emptyMap(), batman, use3d = true))
        assertNull(CustomCovers.matchKeys(coverMap(File(root, "SLUS-20909.jpg")), batman, use3d = true))
    }
}
