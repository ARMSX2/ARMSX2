package com.armsx2.data.library

import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import java.io.File

/**
 * Multi-disc playlists (.m3u), as ARMSX3 reads them: one disc image per line, in disc order.
 *
 * A playlist is a library entry of its own, named after the playlist and identified by its first
 * disc, whose serial keys the cover, the per-game settings and the memory card. Launching it boots
 * the first disc, and Swap Disc offers its discs in playlist order. The discs it lists leave the
 * library, as in DuckStation: on a PS2 the set is the game. (ARMSX3 keeps them, since each PS3 disc
 * in a set is a game of its own.)
 *
 * Lines: blank lines and '#' comments are skipped, a byte order mark is dropped, '\' reads as '/'
 * (playlists written on Windows), and a path is relative to the playlist's folder unless it starts
 * with '/'. Each part of a path is matched exactly first, then ignoring case, so what is found is
 * the file under its real name: the same entry the library scan makes for it.
 */
internal object M3uPlaylist {
    const val EXTENSION = "m3u"

    fun isPlaylistName(name: String?): Boolean =
        name?.substringBefore('?')?.endsWith(".$EXTENSION", ignoreCase = true) == true

    /** The disc lines of a playlist, in order. A line naming another playlist is not followed. */
    fun lines(text: String): List<String> =
        text.removePrefix("﻿").lineSequence()
            .map { it.trim().replace('\\', '/') }
            .filter { it.isNotEmpty() && !it.startsWith("#") && !isPlaylistName(it) }
            .toList()

    /** Walks [line] from [folder]: ".." goes up, "." stays, every other part is a child found by name. */
    private fun <T : Any> resolve(
        folder: T,
        line: String,
        children: (T) -> List<Pair<T, String>>,
        parent: (T) -> T?,
        isFile: (T) -> Boolean,
    ): T? {
        var at = folder
        for (part in line.split('/')) {
            if (part.isEmpty() || part == ".") continue
            if (part == "..") {
                at = parent(at) ?: return null
                continue
            }
            val listed = children(at)
            at = (listed.firstOrNull { it.second == part } ?: listed.firstOrNull { it.second.equals(part, ignoreCase = true) })
                ?.first ?: return null
        }
        return at.takeIf { it !== folder && isFile(it) }
    }

    /** The discs of the playlist [file], read by path: those that exist, in order. */
    fun rawDiscs(file: File): List<File> {
        val text = runCatching { file.readText() }.getOrNull() ?: return emptyList()
        val folder = file.parentFile ?: return emptyList()
        return lines(text).mapNotNull { line ->
            if (line.startsWith("/")) {
                File(line).takeIf { it.isFile }
            } else {
                resolve(
                    folder, line,
                    children = { dir -> dir.listFiles()?.map { it to it.name }.orEmpty() },
                    parent = { it.parentFile },
                    isFile = { it.isFile },
                )
            }
        }.distinctBy { it.path }
    }

    /**
     * The discs of a playlist in a picked folder, from its [text]: those that exist, in order.
     * [listed] is [folder]'s children with their names, already read by the scan. A path from
     * the root of the device is not followed: a picked folder only reaches what is inside it.
     */
    fun documentDiscs(folder: DocumentFile, listed: List<Pair<DocumentFile, String>>, text: String): List<DocumentFile> =
        lines(text).mapNotNull { line ->
            if (line.startsWith("/")) return@mapNotNull null
            resolve(
                folder, line,
                children = { dir ->
                    if (dir === folder) listed
                    else runCatching { dir.listFiles().mapNotNull { child -> child.name?.let { child to it } } }.getOrDefault(emptyList())
                },
                parent = { it.parentFile },
                isFile = { it.isFile },
            )
        }.distinctBy { it.uri }

    /** What the core opens for [uri]: a file's path, or the document's URI. */
    fun launchPath(uri: Uri): String = if (uri.scheme == "file") uri.path ?: uri.toString() else uri.toString()

    /**
     * The path of a playlist opened on its own, from the file picker or another app, so the discs
     * beside it can be found by path (All files access). Null for what has none.
     */
    fun devicePath(location: String): String? {
        if (location.startsWith("/")) return location
        val uri = runCatching { Uri.parse(location) }.getOrNull() ?: return null
        return when (uri.scheme) {
            "file" -> uri.path
            "content" -> runCatching {
                if (uri.authority != "com.android.externalstorage.documents") return@runCatching null
                val parts = android.provider.DocumentsContract.getDocumentId(uri).split(":", limit = 2)
                if (parts.size != 2) return@runCatching null
                if (parts[0] == "primary") "/storage/emulated/0/${parts[1]}" else "/storage/${parts[0]}/${parts[1]}"
            }.getOrNull()
            else -> null
        }
    }
}
