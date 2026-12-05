package com.armsx2.data.library

import org.junit.Assert.assertEquals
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
}
