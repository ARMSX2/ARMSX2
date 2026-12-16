// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.MessageDigest

/** Copy the user directories and sign-in file preserved by a backup, without exporting
 *  preferences or device-specific INIs. Global and per-game settings already live in
 *  preferences. The caller keeps the old root selected until the entire copy has succeeded. */
internal object AppDataCopy {
    class NotEnoughSpace : IOException()
    class Conflict(val relativePath: String) : IOException(relativePath)

    private class Pending(val relative: File, val replace: Boolean)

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

        // Check every collision before copying. A retry after an interrupted copy can reuse
        // verified files, but a different save with the same name must never be overwritten.
        // The one exception is a blank memory card the emulator created at boot: it holds no
        // data, so a real card from the source replaces it.
        val pending = mutableListOf<Pending>()
        var bytes = 0L

        fun checkFile(file: File) {
            checkActive()
            val relative = file.relativeTo(from)
            val target = File(to, relative.path)
            if (Files.isSymbolicLink(file.toPath()) || Files.isSymbolicLink(target.toPath())) {
                throw Conflict(relative.path)
            }
            if (file.isDirectory) {
                if (target.exists() && !target.isDirectory) throw Conflict(relative.path)
            } else if (!file.isFile) {
                throw IOException(relative.path)
            } else if (target.exists()) {
                if (!target.isFile || target.length() != file.length()) {
                    if (isBlankMemoryCard(relative, target)) {
                        pending += Pending(relative, replace = true)
                        bytes += file.length()
                    } else {
                        throw Conflict(relative.path)
                    }
                } else if (hash(file).contentEquals(hash(target))) {
                    // Already copied: reuse it.
                } else if (isBlankMemoryCard(relative, target)) {
                    pending += Pending(relative, replace = true)
                    bytes += file.length()
                } else {
                    throw Conflict(relative.path)
                }
            } else {
                pending += Pending(relative, replace = false)
                bytes += file.length()
            }
        }

        for (name in BackupManager.userDirectories) {
            val dir = File(from, name)
            if (Files.notExists(dir.toPath())) continue
            if (!dir.isDirectory) throw IOException(name)
            dir.walkTopDown().onFail { _, error -> throw error }.forEach { checkFile(it) }
        }
        for (name in BackupManager.userRootFiles) {
            val file = File(from, name)
            if (Files.notExists(file.toPath())) continue
            if (!file.isFile) throw IOException(name)
            checkFile(file)
        }
        if (bytes > to.usableSpace) throw NotEnoughSpace()

        for (item in pending) {
            checkActive()
            val file = File(from, item.relative.path)
            val target = File(to, item.relative.path)
            val parent = target.parentFile!!
            if (!parent.mkdirs() && !parent.isDirectory) throw IOException(parent.path)
            // Keep partial files out of the card list. Publish only after reading the copy back.
            val temp = File.createTempFile(".armsx2-", ".part", parent)
            try {
                file.inputStream().use { input ->
                    temp.outputStream().use { output -> input.copyTo(output, 128 * 1024) }
                }
                if (!hash(file).contentEquals(hash(temp))) throw IOException(item.relative.path)
                checkActive()
                temp.setLastModified(file.lastModified())
                if (item.replace) {
                    Files.move(temp.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING)
                } else {
                    Files.move(temp.toPath(), target.toPath())
                }
            } finally {
                temp.delete()
            }
        }
    }

    /** Native creates an 8 MiB 0xFF card at boot when one is missing. It is disposable and
     *  must not block copying a real card of the same name into a previously booted folder. */
    private fun isBlankMemoryCard(relative: File, target: File): Boolean {
        if (relative.path.replace('\\', '/').substringBefore('/') != "memcards") return false
        if (!target.isFile || target.length() <= 0) return false
        return runCatching {
            target.inputStream().use { input ->
                val buffer = ByteArray(128 * 1024)
                while (true) {
                    val count = input.read(buffer)
                    if (count < 0) break
                    for (i in 0 until count) {
                        if (buffer[i] != 0xFF.toByte()) return false
                    }
                }
            }
            true
        }.getOrDefault(false)
    }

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
