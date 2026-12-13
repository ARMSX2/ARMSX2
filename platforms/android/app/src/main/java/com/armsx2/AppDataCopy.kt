package com.armsx2

import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.security.MessageDigest

/** Copy the user directories preserved by a backup, without exporting preferences, account
 *  details or device-specific INIs. Global and per-game settings already live in preferences.
 *  The caller keeps the old root selected until the entire copy has succeeded. */
internal object AppDataCopy {
    class NotEnoughSpace : IOException()
    class Conflict(val relativePath: String) : IOException(relativePath)

    fun hasData(root: File): Boolean = BackupManager.userDirectories.any { name ->
        val dir = File(root, name)
        !Files.notExists(dir.toPath()) && dir.list()?.isEmpty() != true
    }

    fun copy(source: File, destination: File, checkActive: () -> Unit = {}) {
        val from = source.canonicalFile
        val to = destination.canonicalFile
        if (!from.isDirectory || !to.isDirectory || from.startsWith(to) || to.startsWith(from)) {
            throw IOException("Choose separate data folders")
        }

        // Check every collision before copying. A retry after an interrupted copy can reuse
        // verified files, but a different save with the same name must never be overwritten.
        val pending = mutableListOf<File>()
        var bytes = 0L
        for (name in BackupManager.userDirectories) {
            val dir = File(from, name)
            if (Files.notExists(dir.toPath())) continue
            if (!dir.isDirectory) throw IOException(name)
            dir.walkTopDown().onFail { _, error -> throw error }.forEach { file ->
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
                    if (!target.isFile || target.length() != file.length() || !hash(file).contentEquals(hash(target))) {
                        throw Conflict(relative.path)
                    }
                } else {
                    pending += relative
                    bytes += file.length()
                }
            }
        }
        if (bytes > to.usableSpace) throw NotEnoughSpace()

        for (relative in pending) {
            checkActive()
            val file = File(from, relative.path)
            val target = File(to, relative.path)
            val parent = target.parentFile!!
            if (!parent.mkdirs() && !parent.isDirectory) throw IOException(parent.path)
            // Keep partial files out of the card list. Publish only after reading the copy back.
            val temp = File.createTempFile(".armsx2-", ".part", parent)
            try {
                file.inputStream().use { input ->
                    temp.outputStream().use { output -> input.copyTo(output, 128 * 1024) }
                }
                if (!hash(file).contentEquals(hash(temp))) throw IOException(relative.path)
                checkActive()
                temp.setLastModified(file.lastModified())
                Files.move(temp.toPath(), target.toPath())
            } finally {
                temp.delete()
            }
        }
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
