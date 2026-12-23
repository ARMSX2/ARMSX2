// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.nio.file.Files

/** Where a launch extra may name a driver pack: only where no other app can put one. */
class LaunchExtrasTest {
    @get:Rule val temp = TemporaryFolder()

    private lateinit var storage: File
    private lateinit var appFiles: File

    @Before
    fun makeStorage() {
        // Resolved, since the temporary folder can itself lie behind a link.
        storage = temp.newFolder("storage").canonicalFile
        appFiles = File(storage, "Android/data/com.armsx2/files").apply { mkdirs() }
    }

    private fun pack(path: String) = File(storage, path).apply { parentFile!!.mkdirs(); writeText("zip") }

    private fun allowed(path: String, sdk: Int = 30) = LaunchExtras.importablePack(path, appFiles, sdk)

    @Test
    fun aPackInTheAppsOwnFolderIsTaken() {
        val top = pack("Android/data/com.armsx2/files/turnip.zip")
        val below = pack("Android/data/com.armsx2/files/drivers/turnip.zip")
        assertEquals(top, allowed(top.path))
        assertEquals(below, allowed(below.path))
    }

    @Test
    fun aPackInSharedStorageIsRefused() {
        assertNull(allowed(pack("Download/turnip.zip").path))
        assertNull(allowed(pack("ARMSX2/turnip.zip").path))
    }

    @Test
    fun anotherAppsFolderIsRefusedHoweverMuchItsNameIsLikeOurs() {
        assertNull(allowed(pack("Android/data/com.armsx2.other/files/turnip.zip").path))
        assertNull(allowed(pack("Android/data/com.armsx2/files.other/turnip.zip").path))
    }

    @Test
    fun aPathThatLeavesTheAppsFolderIsRefused() {
        pack("Download/turnip.zip")
        assertNull(allowed("$appFiles/../../../../Download/turnip.zip"))
    }

    @Test
    fun aLinkIsJudgedByWhatItPointsTo() {
        val outside = pack("Download/turnip.zip")
        val inside = pack("Android/data/com.armsx2/files/turnip.zip")
        val out = Files.createSymbolicLink(File(appFiles, "link.zip").toPath(), outside.toPath()).toFile()
        assertNull(allowed(out.path))
        // /sdcard is a link to the storage the app's folder is on.
        val sdcard = Files.createSymbolicLink(File(temp.root, "sdcard").toPath(), storage.toPath()).toFile()
        assertEquals(inside, allowed("$sdcard/Android/data/com.armsx2/files/turnip.zip"))
    }

    @Test
    fun beforeAndroid11NoFolderIsSafe() {
        val inside = pack("Android/data/com.armsx2/files/turnip.zip")
        assertNull(allowed(inside.path, sdk = 29))
    }

    @Test
    fun nothingIsTakenWhileSharedStorageIsMissing() {
        assertNull(LaunchExtras.importablePack(pack("Download/turnip.zip").path, null, 34))
    }
}
