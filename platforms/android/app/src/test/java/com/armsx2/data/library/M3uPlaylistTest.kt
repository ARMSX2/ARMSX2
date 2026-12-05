package com.armsx2.data.library

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

/**
 * JVM tests for how a multi-disc playlist (.m3u) is read: which lines are discs, and which files
 * they name. What rawDiscs returns is what the library boots and Swap Disc offers, and the entries
 * it hides from the library, so a disc must come back under its real name.
 */
class M3uPlaylistTest {
    @get:Rule
    val tmp = TemporaryFolder()

    @Test
    fun theDiscLines() {
        val text = "﻿# Xenosaga Episode II\r\n\r\nDisc 1\\Xeno (Disc 1).iso\r\n  ./Xeno (Disc 2).chd  \n#comment\nother.M3U\n"
        assertEquals(listOf("Disc 1/Xeno (Disc 1).iso", "./Xeno (Disc 2).chd"), M3uPlaylist.lines(text))
    }

    @Test
    fun discsBesideThePlaylistByTheirRealNames() {
        val root = tmp.newFolder("games")
        val one = File(root, "Game (Disc 1).iso").apply { writeText("1") }
        val two = File(File(root, "Discs").apply { mkdirs() }, "Game (Disc 2).chd").apply { writeText("2") }
        val list = File(root, "Game.m3u").apply {
            writeText("game (disc 1).ISO\n./\n./discs/Game (Disc 2).chd\nmissing.iso\nGame (Disc 1).iso\n")
        }
        assertEquals(listOf(one.path, two.path), M3uPlaylist.rawDiscs(list).map { it.path })
    }

    @Test
    fun upAFolderAndFromTheRoot() {
        val root = tmp.newFolder("lib")
        val sets = File(root, "Playlists").apply { mkdirs() }
        val one = File(root, "A.iso").apply { writeText("a") }
        val two = File(tmp.newFolder("elsewhere"), "B.iso").apply { writeText("b") }
        val list = File(sets, "AB.m3u").apply { writeText("../A.iso\n${two.absolutePath}\n") }
        assertEquals(listOf(one.path, two.absolutePath), M3uPlaylist.rawDiscs(list).map { it.path })
    }

    @Test
    fun aPlaylistWithNoDiscFoundListsNone() {
        val list = File(tmp.newFolder("empty"), "None.m3u").apply { writeText("# nothing\nnot-here.iso\n") }
        assertEquals(emptyList<File>(), M3uPlaylist.rawDiscs(list))
    }

    /** Without All files access a playlist is read through a granted games folder, found by its
     *  storage document id: the path's, inverting devicePath. */
    @Test
    fun theDocumentIdOfAPath() {
        assertEquals("primary:Download/ps2/Game.m3u", M3uPlaylist.documentIdOfPath("/storage/emulated/0/Download/ps2/Game.m3u"))
        assertEquals("primary:Game.m3u", M3uPlaylist.documentIdOfPath("/sdcard/Game.m3u"))
        assertEquals("1A2B-3C4D:PS2/Game.m3u", M3uPlaylist.documentIdOfPath("/storage/1A2B-3C4D/PS2/Game.m3u"))
        assertEquals(null, M3uPlaylist.documentIdOfPath("/storage/emulated/10/Game.m3u"))
        assertEquals(null, M3uPlaylist.documentIdOfPath("/data/local/tmp/Game.m3u"))
    }

    @Test
    fun theFolderOfADocument() {
        assertEquals("primary:Download/ps2", M3uPlaylist.parentId("primary:Download/ps2/Game.m3u"))
        assertEquals("primary:", M3uPlaylist.parentId("primary:Game.m3u"))
        assertEquals(null, M3uPlaylist.parentId("primary:"))
    }

    @Test
    fun aGrantedFolderHoldsWholeNamesOnly() {
        assertTrue(M3uPlaylist.holds("primary:ROMs", "primary:ROMs"))
        assertTrue(M3uPlaylist.holds("primary:ROMs", "primary:ROMs/ps2"))
        assertFalse(M3uPlaylist.holds("primary:ROMs", "primary:ROMs2/ps2"))
        assertTrue(M3uPlaylist.holds("1A2B-3C4D:", "1A2B-3C4D:ps2"))
        assertFalse(M3uPlaylist.holds("primary:ROMs/ps2", "primary:ROMs"))
    }
}
