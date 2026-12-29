package com.armsx2.data.library

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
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
    fun documentDiscs(
        folder: DocumentFile,
        listed: List<Pair<DocumentFile, String>>,
        text: String,
        parent: (DocumentFile) -> DocumentFile? = { it.parentFile },
    ): List<DocumentFile> =
        lines(text).mapNotNull { line ->
            if (line.startsWith("/")) return@mapNotNull null
            resolve(
                folder, line,
                children = { dir ->
                    if (dir === folder) listed
                    else runCatching { dir.listFiles().mapNotNull { child -> child.name?.let { child to it } } }.getOrDefault(emptyList())
                },
                parent = parent,
                isFile = { it.isFile },
            )
        }.distinctBy { it.uri }

    /**
     * The discs of a playlist opened on its own that has no path the app may read (no All files
     * access, which no Play build has), read through a games folder the app was given that holds
     * it, as the library reads it. Null when no such folder holds it (or it cannot be read through
     * one); empty when it is read and no disc it lists exists.
     */
    fun grantedDiscs(context: Context, location: String): List<DocumentFile>? {
        val id = storageDocumentId(location) ?: return null
        val folderId = parentId(id) ?: return null
        val tree = grantedTree(context, folderId) ?: return null
        val treeId = DocumentsContract.getTreeDocumentId(tree)
        fun document(documentId: String): DocumentFile? =
            DocumentFile.fromTreeUri(context, DocumentsContract.buildDocumentUriUsingTree(tree, documentId))
        val text = runCatching {
            context.contentResolver.openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, id))
                ?.use { it.readBytes().decodeToString() }
        }.getOrNull() ?: return null
        val folder = document(folderId) ?: return null
        val listed = runCatching { folder.listFiles().mapNotNull { child -> child.name?.let { child to it } } }
            .getOrDefault(emptyList())
        return documentDiscs(folder, listed, text, parent = { dir ->
            dir.parentFile ?: runCatching { DocumentsContract.getDocumentId(dir.uri) }.getOrNull()
                ?.let(::parentId)?.takeIf { holds(treeId, it) }?.let(::document)
        })
    }

    private fun grantedTree(context: Context, folderId: String): Uri? =
        runCatching { context.contentResolver.persistedUriPermissions }.getOrDefault(emptyList())
            .filter { it.isReadPermission && it.uri.authority == STORAGE && DocumentsContract.isTreeUri(it.uri) }
            .map { it.uri }
            .firstOrNull { holds(DocumentsContract.getTreeDocumentId(it), folderId) }

    /** A single-document grant for a CUE does not grant the BIN next to it. */
    fun grantedSibling(context: Context, location: String, name: String): Uri? {
        val parent = storageDocumentId(location)?.let(::parentId) ?: return null
        val tree = grantedTree(context, parent) ?: return null
        val id = parent + (if (parent.endsWith(':')) "" else "/") + name
        val sibling = DocumentsContract.buildDocumentUriUsingTree(tree, id)
        return sibling.takeIf { DocumentFile.fromSingleUri(context, it)?.canRead() == true }
    }

    private const val STORAGE = "com.android.externalstorage.documents"

    /** The shared-storage document id of [location] ("primary:Download/Game.m3u"), from a path,
     *  a file URI or a storage document. Null for anything else. */
    private fun storageDocumentId(location: String): String? {
        if (location.startsWith("content:")) {
            val uri = runCatching { Uri.parse(location) }.getOrNull() ?: return null
            if (uri.authority != STORAGE) return null
            return runCatching { DocumentsContract.getDocumentId(uri) }.getOrNull()
        }
        return devicePath(location)?.let(::documentIdOfPath)
    }

    /** The document id of a shared-storage [path]: the inverse of [devicePath]. */
    internal fun documentIdOfPath(path: String): String? {
        for (primary in listOf("/storage/emulated/0/", "/sdcard/")) {
            if (path.startsWith(primary)) return "primary:" + path.removePrefix(primary)
        }
        val inStorage = path.removePrefix("/storage/").takeIf { it != path } ?: return null
        val volume = inStorage.substringBefore('/')
        val rest = inStorage.substringAfter('/', "")
        if (volume.isEmpty() || volume == "emulated" || volume == "self" || rest.isEmpty()) return null
        return "$volume:$rest"
    }

    /** The folder holding the document [id]: "primary:Download" for "primary:Download/Game.m3u",
     *  and the volume root "primary:" for "primary:Download". Null for a volume root. */
    internal fun parentId(id: String): String? = when {
        '/' in id -> id.substringBeforeLast('/')
        ':' in id && !id.endsWith(":") -> id.substringBefore(':') + ":"
        else -> null
    }

    /** Whether the granted folder [treeId] holds the document [id] (or is it). Whole names
     *  only: "primary:ROMs" holds "primary:ROMs/ps2", not "primary:ROMs2". */
    internal fun holds(treeId: String, id: String): Boolean =
        id == treeId || id.startsWith(if (treeId.endsWith(":") || treeId.endsWith("/")) treeId else "$treeId/")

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
                if (uri.authority != STORAGE) return@runCatching null
                val parts = android.provider.DocumentsContract.getDocumentId(uri).split(":", limit = 2)
                if (parts.size != 2) return@runCatching null
                if (parts[0] == "primary") "/storage/emulated/0/${parts[1]}" else "/storage/${parts[0]}/${parts[1]}"
            }.getOrNull()
            else -> null
        }
    }
}
