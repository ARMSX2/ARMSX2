// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import java.io.File
import java.util.zip.CRC32

/** The copies of the player's touch and controller profiles in the data folder's inputprofiles folder, a file each.
 *  The two kinds share the folder and differ in the [suffix] of their file names. */
internal class ProfileCopies(private val suffix: String) {

    /** The file name of a profile's copy: its name, with an underscore for every letter a file system might
     *  not take, and a hash of the whole name. Names alike but for such letters, or for upper and lower case,
     *  get a file each. */
    private fun fileNameFor(name: String): String {
        val hash = CRC32().apply { update(name.toByteArray()) }.value.toString(16)
        return name.replace(Regex("[^A-Za-z0-9 _.-]"), "_") + "-" + hash + suffix
    }

    /** What [read] makes of each copy in [dir], in the order of the file names. A file it cannot read is left out. */
    fun <T : Any> readAll(dir: File, read: (String) -> T?): List<T> =
        files(dir).sortedBy { it.name }.mapNotNull { readOne(it, read) }

    /** Make the copies in [dir] those of [profiles], text by name: write each one and delete the files of
     *  profiles that are gone. A file [read] cannot read, such as one with a slip in it from editing by hand,
     *  was never taken in, so it stays. Best-effort. */
    fun <T : Any> write(dir: File, profiles: Map<String, String>, read: (String) -> T?) {
        runCatching {
            val want = profiles.mapKeys { fileNameFor(it.key) }
            for ((fileName, text) in want) File(dir, fileName).writeText(text)
            for (f in files(dir)) if (f.name !in want && readOne(f, read) != null) f.delete()
        }
    }

    private fun files(dir: File): List<File> = dir.listFiles { f -> f.name.endsWith(suffix) }.orEmpty().toList()

    private fun <T : Any> readOne(file: File, read: (String) -> T?): T? = runCatching { read(file.readText()) }.getOrNull()
}
