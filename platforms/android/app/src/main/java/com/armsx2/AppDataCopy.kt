// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.security.MessageDigest
import java.time.LocalDateTime
import java.time.format.DateTimeFormatter

/** Copy the user directories and sign-in file preserved by a backup, without exporting
 *  preferences or device-specific INIs. Global and per-game settings already live in
 *  preferences. The caller keeps the old root selected until the entire copy has succeeded.
 *
 *  Where the two folders differ the source wins, because it is the folder in use. The destination's
 *  version is moved to [REPLACED_DIR], not deleted. */
internal object AppDataCopy {
    /** In the destination folder: a folder per copy, with the files that copy replaced. */
    const val REPLACED_DIR = "replaced-files"

    class NotEnoughSpace : IOException()
    /** A link, or a folder where the other side has a file. */
    class Conflict(val relativePath: String) : IOException(relativePath)

    private class Pending(val file: File, val target: File, val replace: Boolean)

    fun hasData(root: File): Boolean =
        BackupManager.userDirectories.any { name ->
            val dir = File(root, name)
            !Files.notExists(dir.toPath()) && dir.list()?.isEmpty() != true
        } || BackupManager.userRootFiles.any { name ->
            val file = File(root, name)
            !Files.notExists(file.toPath()) && file.isFile && file.length() > 0
        }

    fun copy(source: File, destination: File, checkActive: () -> Unit = {}) {
        val from = source.canonicalFile
        val to = destination.canonicalFile
        if (!from.isDirectory || !to.isDirectory || from.startsWith(to) || to.startsWith(from)) {
            throw IOException("Choose separate data folders")
        }

        // Look at everything before copying anything. Files already there with the same contents
        // are done, so a retry after an interrupted copy picks up where it stopped.
        val pending = mutableListOf<Pending>()
        val cards = File(from, "memcards")
        fun check(file: File) {
            checkActive()
            val relative = file.relativeTo(from).path
            val target = File(to, relative)
            if (Files.isSymbolicLink(file.toPath()) || Files.isSymbolicLink(target.toPath())) {
                throw Conflict(relative)
            }
            if (file.isDirectory) {
                if (target.exists() && !target.isDirectory) throw Conflict(relative)
            } else if (!file.isFile) {
                throw IOException(relative)
            } else if (!target.exists()) {
                pending += Pending(file, target, replace = false)
            } else if (!target.isFile) {
                throw Conflict(relative)
            } else if (!sameContents(file, target) && !(file.parentFile == cards && isBlankCard(file))) {
                pending += Pending(file, target, replace = true)
            }
        }
        for (name in BackupManager.userDirectories) {
            val dir = File(from, name)
            if (Files.notExists(dir.toPath())) continue
            if (!dir.isDirectory) throw IOException(name)
            dir.walkTopDown().onFail { _, error -> throw error }.onEnter { folder ->
                // A folder card is one card. Merged file by file, it would mix the saves of both.
                val target = File(to, folder.relativeTo(from).path)
                val replace = folder.parentFile == cards && target.isDirectory &&
                    !Files.isSymbolicLink(folder.toPath()) && !Files.isSymbolicLink(target.toPath()) &&
                    !isPartOf(target, folder)
                if (replace) {
                    folder.walkTopDown().firstOrNull { Files.isSymbolicLink(it.toPath()) }
                        ?.let { throw Conflict(it.relativeTo(from).path) }
                    pending += Pending(folder, target, replace = true)
                }
                !replace
            }.forEach { check(it) }
        }
        for (name in BackupManager.userRootFiles) {
            val file = File(from, name)
            if (Files.notExists(file.toPath())) continue
            if (!file.isFile) throw IOException(name)
            check(file)
        }
        if (pending.sumOf { item -> filesIn(item.file).sumOf { it.length() } } > to.usableSpace) throw NotEnoughSpace()

        val (replacements, additions) = pending.partition { it.replace }
        for (item in additions) {
            val temp = copyToTemp(to, item, checkActive)
            try {
                Files.move(temp.toPath(), item.target.toPath())
            } finally {
                temp.deleteRecursively()
            }
        }
        // Replace only once every copy is made and checked, so a failed or cancelled copy leaves
        // the destination's own files where they were.
        val ready = mutableListOf<Pair<Pending, File>>()
        try {
            for (item in replacements) ready += item to copyToTemp(to, item, checkActive)
            checkActive()
            replace(to, ready)
        } finally {
            ready.forEach { (_, temp) -> temp.deleteRecursively() }
        }
    }

    /** A checked copy of the file or folder card, in [to] and where the card list will not show it
     *  if the app dies first: the list takes every folder in memcards, but only .ps2 files. */
    private fun copyToTemp(to: File, item: Pending, checkActive: () -> Unit): File {
        checkActive()
        val parent = item.target.parentFile!!
        if (!parent.mkdirs() && !parent.isDirectory) throw IOException(parent.path)
        val temp = if (item.file.isDirectory) Files.createTempDirectory(to.toPath(), ".armsx2-").toFile()
            else File.createTempFile(".armsx2-", ".part", parent)
        try {
            for (file in filesIn(item.file)) {
                val copy = if (file == item.file) temp else temp.resolve(file.relativeTo(item.file).path)
                copy.parentFile!!.mkdirs()
                file.inputStream().use { input ->
                    copy.outputStream().use { output -> input.copyTo(output, 128 * 1024) }
                }
                if (!sameContents(file, copy)) throw IOException(file.path)
                checkActive()
                copy.setLastModified(file.lastModified())
            }
            return temp
        } catch (e: Throwable) {
            temp.deleteRecursively()
            throw e
        }
    }

    /** Swap the copies in. Renames only, and undone if one of them fails. */
    private fun replace(to: File, ready: List<Pair<Pending, File>>) {
        val stamp = LocalDateTime.now().format(DateTimeFormatter.ofPattern("yyyy-MM-dd_HH-mm-ss"))
        val replaced = File(File(to, REPLACED_DIR), stamp)
        val moved = mutableListOf<Pair<File, File>>()
        try {
            for ((item, temp) in ready) {
                val old = File(replaced, item.target.relativeTo(to).path)
                val parent = old.parentFile!!
                if (!parent.mkdirs() && !parent.isDirectory) throw IOException(parent.path)
                Files.move(item.target.toPath(), old.toPath())
                moved += old to item.target
                Files.move(temp.toPath(), item.target.toPath())
            }
        } catch (e: Exception) {
            for ((old, target) in moved.asReversed()) {
                target.deleteRecursively() // our copy, if it got there; the source still has it
                runCatching { Files.move(old.toPath(), target.toPath()) }.onFailure(e::addSuppressed)
            }
            throw e
        }
    }

    /** A card native created at boot and nothing has formatted: all 0xFF
     *  (FileMemoryCard::Create). Copying it over a card with saves would only hide them. */
    private fun isBlankCard(file: File): Boolean {
        if (file.length() == 0L) return false
        val buffer = ByteArray(128 * 1024)
        file.inputStream().use { input ->
            while (true) {
                val count = input.read(buffer)
                if (count < 0) return true
                for (i in 0 until count) if (buffer[i] != 0xFF.toByte()) return false
            }
        }
    }

    /** The files under a folder, or the file itself. */
    private fun filesIn(file: File): List<File> =
        file.walkTopDown().onFail { _, error -> throw error }.filter { !it.isDirectory }.toList()

    /** Whether everything in [partial] is also in [whole], as an interrupted copy leaves it. */
    private fun isPartOf(partial: File, whole: File): Boolean = filesIn(partial).all { file ->
        val other = File(whole, file.relativeTo(partial).path)
        other.isFile && sameContents(file, other)
    }

    private fun sameContents(a: File, b: File): Boolean =
        a.length() == b.length() && hash(a).contentEquals(hash(b))

    private fun hash(file: File): ByteArray {
        val digest = MessageDigest.getInstance("SHA-256")
        val buffer = ByteArray(128 * 1024)
        file.inputStream().use { input ->
            while (true) {
                val count = input.read(buffer)
                if (count < 0) break
                digest.update(buffer, 0, count)
            }
        }
        return digest.digest()
    }
}
