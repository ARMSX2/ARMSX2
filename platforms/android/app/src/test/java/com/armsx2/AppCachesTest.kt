// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** What "Clear cached data" may and may not delete, over the folders as the emulator fills them. */
class AppCachesTest {
    @get:Rule
    val folder = TemporaryFolder()

    private lateinit var cache: File
    private lateinit var osCache: File

    @Before
    fun aPlayedInstall() {
        cache = folder.newFolder("cache")
        osCache = folder.newFolder("os-cache")
        put(cache, "placement/SCUS-97472_2F486E6F.ini", 40)
        put(cache, "vu_jit/vuaot_tripped.txt", 20)
        put(cache, "gamelist.cache", 10)
        put(cache, "vu_jit/packs/SCUS-97472_2F486E6F/vu1-00ff.pack", 1000)
        put(cache, "vu_jit/vu1/old.bin", 200)
        put(osCache, "patch-trees/tree.json", 30)
        put(osCache, "import.zip", 4)
    }

    private fun put(root: File, path: String, size: Int) =
        File(root, path).apply { parentFile!!.mkdirs() }.writeBytes(ByteArray(size))

    @Test
    fun whatWasLearnedAboutEachGameStays() {
        AppCaches.clear(cache, osCache)

        assertEquals(40L, File(cache, "placement/SCUS-97472_2F486E6F.ini").length())
        assertEquals(20L, File(cache, "vu_jit/vuaot_tripped.txt").length())
        assertTrue(File(cache, "gamelist.cache").exists())
    }

    @Test
    fun theCompiledVuProgramsAndTheTemporaryFilesGo() {
        AppCaches.clear(cache, osCache)

        assertFalse(File(cache, "vu_jit/packs").exists())
        assertFalse(File(cache, "vu_jit/vu1").exists())
        assertEquals(0, osCache.list()!!.size)
    }

    @Test
    fun theFilesInFoldersCountTowardsWhatWasFreed() {
        assertEquals(1234L, AppCaches.clear(cache, osCache))
        assertEquals(0L, AppCaches.clear(cache, osCache))
    }

    @Test
    fun foldersThatAreNotThereAreEmpty() {
        assertEquals(0L, AppCaches.clear(File(cache, "none"), File(osCache, "none")))
    }
}
