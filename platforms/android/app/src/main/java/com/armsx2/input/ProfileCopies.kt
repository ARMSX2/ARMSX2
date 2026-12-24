// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import java.io.File
import java.io.IOException
import java.util.zip.CRC32

/** The copies of the player's touch or controller profiles in the data folder's inputprofiles folder, a file each.
 *  The player can put files there too, such as a friend's: they become profiles, and are not deleted before that.
 *  The two kinds share the folder and differ in the [suffix] of their file names. [read] gives the name and the
 *  contents in the text of a file, or null when that is not a profile; [text] is the text for a name and contents. */
internal class ProfileCopies<T : Any>(
    private val suffix: String,
    private val read: (String) -> Pair<String, T>?,
    private val text: (String, T) -> String,
) {
    private class Copy<T>(val fileName: String, val text: String, val name: String, val contents: T)

    /** The profiles in [dir] that are not among [profiles], contents by name. One that has the name of another, but not
     *  its contents, gets a number, as in "Racing (2)". */
    fun others(dir: File, profiles: Map<String, T>): Map<String, T> = others(copies(dir), profiles)

    private fun others(copies: List<Copy<T>>, profiles: Map<String, T>): Map<String, T> {
        val all = LinkedHashMap(profiles)
        // Those with a name of their own come first, so that they keep it.
        for (copy in copies.sortedBy { it.name in profiles }) {
            val name = numbered(copy.name).first { name ->
                val contents = all[name] ?: return@first true
                text(name, contents).let { it == copy.text || it == text(name, copy.contents) }
            }
            all.putIfAbsent(name, copy.contents)
        }
        return all - profiles.keys
    }

    /** Change [profiles], contents by name, and then their copies in [dir]. [change] is given the [others] in the folder,
     *  stores the profiles and returns them all. A file that could not be read before that stays as it is, also under
     *  the name of a copy, which then goes into another file. Best-effort. */
    fun update(dir: File?, profiles: Map<String, T>, change: (Map<String, T>) -> Map<String, T>) {
        val copies = dir?.let(::copies).orEmpty()
        val changed = change(others(copies, profiles))
        if (dir == null) return
        runCatching {
            val old = copies.associate { it.fileName to it.text }
            val notRead = fileNames(dir) - old.keys
            val want = changed.entries.associate { (name, contents) ->
                numbered(stemFor(name)).map { it + suffix }.first { it !in notRead } to text(name, contents)
            }
            // The new files first: a profile that gets one can be from a file that is written over after them.
            for ((fileName, text) in want.entries.sortedBy { it.key in old })
                if (text != old[fileName]) write(File(dir, fileName), text)
            for (fileName in old.keys - want.keys) File(dir, fileName).delete()
        }
    }

    /** The file name of a profile's copy, without the suffix: its name, with an underscore for every letter a file
     *  system might not take, and a hash of the whole name. Names alike but for such letters, or for upper and lower
     *  case, get a file each. */
    private fun stemFor(name: String): String {
        val hash = CRC32().apply { update(name.toByteArray()) }.value.toString(16)
        return name.replace(Regex("[^A-Za-z0-9 _.-]"), "_") + "-" + hash
    }

    /** [name], and then "[name] (2)", "[name] (3)" and so on. */
    private fun numbered(name: String): Sequence<String> =
        generateSequence(1) { it + 1 }.map { if (it == 1) name else "$name ($it)" }

    private fun fileNames(dir: File): List<String> = dir.list().orEmpty().filter { it.endsWith(suffix) }.sorted()

    private fun copies(dir: File): List<Copy<T>> = fileNames(dir).mapNotNull { fileName ->
        runCatching {
            val text = File(dir, fileName).readText()
            read(text)?.let { (name, contents) -> Copy(fileName, text, name, contents) }
        }.getOrNull()
    }

    /** Write [file] so that it holds what it did until the new text is whole. */
    private fun write(file: File, text: String) {
        val part = File(file.parentFile, "profile$suffix.part")
        part.writeText(text)
        if (!part.renameTo(file)) throw IOException("could not finish ${file.name}")
    }
}
