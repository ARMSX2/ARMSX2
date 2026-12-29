// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.data.library

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import com.armsx2.arcade.Arcade
import java.io.File

internal enum class FileProblem(val message: String) {
    Archive("boot.archive"), Companion("boot.companion"), Track("boot.track"),
    Denied("boot.denied"), Unavailable("boot.unavailable"), Empty("boot.empty"),
    Size("boot.size"), Layout("boot.layout"), Read("boot.read"),
}

internal object LaunchFiles {
    val libraryExtensions = setOf(
        "iso", "chd", "cso", "zso", "gz", "bin", "mdf", "img", "nrg", "dump", "elf",
        Arcade.EXTENSION, M3uPlaylist.EXTENSION,
    )
    val pickerExtensions = libraryExtensions + setOf("cue", "gs", "gs.xz", "gs.zst")

    fun inLibrary(name: String, extensions: Set<String> = libraryExtensions) =
        !name.startsWith("._") && name.substringAfterLast('.', "").lowercase() in extensions

    // System pickers can return opaque IDs, and a real disc need not have a recognizable suffix.
    fun problem(name: String): FileProblem? {
        if (name.startsWith("._")) return FileProblem.Companion
        return when (name.substringAfterLast('.', "").lowercase()) {
            "zip", "7z", "rar" -> FileProblem.Archive
            "txt", "url", "ini", "mec", "docx", "html", "cfg", "cfg-v5", "mds", "sfb", "cbs", "ps2", "p2s" -> FileProblem.Companion
            "cue" -> FileProblem.Track
            else -> null
        }
    }

    private val fileLine = Regex("""FILE\s+(?:"([^"]+)"|(\S+))\s+(\S+)""", RegexOption.IGNORE_CASE)
    private val trackLine = Regex("""TRACK\s+\d+\s+(\S+)""", RegexOption.IGNORE_CASE)
    private val indexLine = Regex("""INDEX\s+0*1\s+(\S+)""", RegexOption.IGNORE_CASE)

    /** Only a single sibling data track starting at zero can be opened as a disc on its own. */
    fun cueTrack(sheet: String): String? {
        var file: String? = null
        var data: String? = null
        var inData = false
        for (raw in sheet.removePrefix("\uFEFF").lineSequence()) {
            val line = raw.trim()
            when (line.takeWhile { !it.isWhitespace() }.uppercase()) {
                "FILE" -> {
                    val match = fileLine.matchEntire(line) ?: return null
                    file = if (match.groupValues[3].equals("BINARY", true))
                        match.groupValues[1].ifBlank { match.groupValues[2] } else null
                    inData = false
                }
                "TRACK" -> {
                    val mode = trackLine.matchEntire(line)?.groupValues?.get(1)?.uppercase() ?: return null
                    inData = mode != "AUDIO"
                    if (!inData) continue
                    if (data != null || mode !in setOf("MODE1/2048", "MODE1/2352", "MODE2/2352", "MODE2/2336")) return null
                    val name = file ?: return null
                    if (name.any { it in "/\\:\u0000" } || !inLibrary(name, setOf("bin", "iso"))) return null
                    data = name
                }
                "INDEX" -> if (inData && indexLine.matchEntire(line)?.groupValues?.get(1)?.let { it != "00:00:00" } == true)
                    return null
            }
        }
        return data
    }

    data class Selection(val uri: Uri, val problem: FileProblem? = null)

    /** Called off the UI thread for the two pickers and for external launches. */
    fun resolve(context: Context, uri: Uri): Selection {
        val resolver = context.contentResolver
        val name = if (uri.scheme == "content") runCatching {
            resolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
                if (it.moveToFirst()) it.getString(0) else null
            }
        }.getOrNull() else null
        val label = name ?: uri.lastPathSegment.orEmpty().substringAfterLast('/').substringAfterLast(':')
        val issue = problem(label)
        if (issue != FileProblem.Track) return Selection(uri, issue)
        val unresolved = Selection(uri, FileProblem.Track)
        val sibling = runCatching {
            val input = if (uri.scheme == "content") resolver.openInputStream(uri) else uri.path?.let { File(it).inputStream() }
            val track = input?.use { stream ->
                val bytes = ByteArray(65537)
                var n = 0
                while (n < bytes.size) {
                    val read = stream.read(bytes, n, bytes.size - n)
                    if (read <= 0) break
                    n += read
                }
                if (n == bytes.size) null else cueTrack(String(bytes, 0, n, Charsets.UTF_8))
            } ?: return unresolved
            val folder = M3uPlaylist.devicePath(uri.toString())?.let { File(it).parentFile }
            val file = folder?.let { File(it, track) }
            if (file != null && file.isFile && file.canRead()) return Selection(Uri.fromFile(file))
            M3uPlaylist.grantedSibling(context, uri.toString(), track)
        }.getOrNull() ?: return unresolved
        return Selection(sibling)
    }

    fun keepFolder(context: Context, uri: Uri): Boolean {
        if (uri.scheme == "file") return uri.path?.let { File(it).canRead() && File(it).isDirectory } == true
        val resolver = context.contentResolver
        val read = Intent.FLAG_GRANT_READ_URI_PERMISSION
        runCatching { resolver.takePersistableUriPermission(uri, read or Intent.FLAG_GRANT_WRITE_URI_PERMISSION) }
            .recoverCatching { resolver.takePersistableUriPermission(uri, read) }
        return runCatching {
            resolver.persistedUriPermissions.any { it.isReadPermission && it.uri == uri }
        }.getOrDefault(false)
    }

    /** Only shared storage document IDs encode a human-readable folder name. */
    fun folderName(tree: Uri): String? = runCatching {
        if (tree.authority != "com.android.externalstorage.documents") return null
        DocumentsContract.getTreeDocumentId(tree).substringAfter(':').substringAfterLast('/')
            .takeIf { it.isNotBlank() && it.length <= 64 && it.none(Char::isISOControl) }
    }.getOrNull()

    fun libraryTree(document: Uri, roots: List<String>): Uri? = runCatching {
        if (document.scheme != "content" || !DocumentsContract.isTreeUri(document)) return null
        val id = DocumentsContract.getTreeDocumentId(document)
        roots.firstOrNull { root ->
            val tree = Uri.parse(root)
            tree.authority == document.authority && DocumentsContract.isTreeUri(tree) &&
                DocumentsContract.getTreeDocumentId(tree) == id
        }?.let(Uri::parse)
    }.getOrNull()
}
