// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.common

import java.io.File
import kotlinx.coroutines.runBlocking
import org.junit.Test

class GameCoverArtTest {
    @Test
    fun menuListsCoverFilesOffTheCallingThread() = runBlocking {
        val caller = Thread.currentThread()
        val files = mapOf("disc" to File("covers/disc.jpg"))
        val result = readGameCovers {
            check(Thread.currentThread() !== caller) { "Cover scan ran on the menu thread" }
            files
        }
        check(result == files)
    }

    @Test
    fun unreadableFolderAllowsTheOnlineFallback() = runBlocking {
        check(readGameCovers { throw SecurityException() }.isEmpty())
    }
}
