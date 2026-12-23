// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import java.io.File

/** What Settings > App > "Clear cached data" deletes from the disk, besides the renderers' shaders and the covers. */
internal object AppCaches {
    /**
     * Deletes the compiled VU programs in [cacheDir], the data root's `cache/`, and all of [osCacheDir], the folder
     * Android gives the app for temporary files. No game may run. Returns how many bytes went.
     *
     * The rest of `cache/` stays. Some of it cannot be made again without playing: the thread layout measured for each
     * game (`placement/`) and the list of games that read VU1's sticky flags, which its compiler leaves out for the
     * others (`vu_jit/vuaot_tripped.txt`).
     */
    fun clear(cacheDir: File, osCacheDir: File): Long {
        val programs = File(cacheDir, "vu_jit").listFiles().orEmpty().filter(File::isDirectory)
        return (programs + osCacheDir.listFiles().orEmpty()).sumOf { file ->
            val before = bytesIn(file)
            file.deleteRecursively()
            before - bytesIn(file)
        }
    }

    /** The size of a file, or of every file in a folder. 0 when it does not exist. */
    fun bytesIn(file: File): Long = file.walkBottomUp().filter(File::isFile).sumOf(File::length)
}
