// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.bios

import android.content.Context
import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import com.armsx2.BiosInfo
import com.armsx2.arcade.Arcade
import java.io.File
import java.io.InputStream
import kr.co.iefriends.pcsx2.NativeApp

internal const val PS1_BIOS_ADVICE = "PS1 BIOS files don't work for the PlayStation 2: use a BIOS dumped from a PlayStation 2."

/** A file offered for import. */
interface BiosSource {
    val name: String

    /** What the core reads in it, or null when it is not a PS2 BIOS. */
    fun probe(): BiosInfo?
    fun isPs1(): Boolean
    fun open(): InputStream?
}

/** A [BiosSource] the player picked, or found in a folder the player picked. */
class BiosDocument(private val context: Context, private val uri: Uri, name: String?) : BiosSource {
    override val name = name?.takeIf(String::isNotBlank) ?: "bios.bin"
    override fun probe(): BiosInfo? = descriptor()?.let { NativeApp.getBiosInfoFromFd(it) }
    override fun isPs1(): Boolean = descriptor()?.let { NativeApp.isPs1BiosFromFd(it) } == true
    override fun open(): InputStream? = context.contentResolver.openInputStream(uri)

    /** Owned by the core once it is passed in. */
    private fun descriptor(): Int? = context.contentResolver.openFileDescriptor(uri, "r")?.detachFd()

    companion object {
        /** A file picked by path (PS2 Mode's own browser) has its name in the path. */
        fun single(context: Context, uri: Uri) = BiosDocument(
            context, uri, if (uri.scheme == "file") uri.lastPathSegment else DocumentFile.fromSingleUri(context, uri)?.name,
        )

        fun inFolder(context: Context, folder: DocumentFile?): List<BiosSource> =
            folder?.listFiles().orEmpty().filter(DocumentFile::isFile).map { BiosDocument(context, it.uri, it.name) }
    }
}

/** Copies BIOS files, and the files that go with them, into the BIOS folder. */
object BiosImporter {
    /** Files the core expects to sit beside a BIOS, under the same stem. mec/nvm hold the
     *  console's clock and NVRAM; rom1/rom2/erom are extra ROM regions — rom2 is where the
     *  Chinese SCPH-50009 keeps its fonts, without which those titles black-screen (#540). */
    private val COMPANION_EXTS = setOf("mec", "nvm", "rom1", "rom2", "erom")

    /**
     * [file] in the BIOS folder, with what the core reads in it, or null [info] for a companion.
     * [taken]: a different file has that name, and it was left as it is.
     */
    class Imported(val file: File, val info: BiosInfo?, val taken: Boolean = false) {
        /** It becomes the BIOS in use. An arcade board's BIOS cannot run console games: it is in use for
         *  arcade games instead. */
        val selectable: Boolean get() = info == null || !Arcade.isArcadeBios(info)
    }

    /** What a folder held. [ps1]: a PlayStation 1 BIOS was among the files that were left out. */
    class Folder(val imported: List<Imported>, val ps1: Boolean)

    /** Import [source], or fail with a message for the player. [replace]: a companion may take the
     *  place of the file that has its name. */
    fun importFile(directory: File, source: BiosSource, replace: Boolean = true): Imported {
        // A companion is NOT a BIOS image, so the validation below would reject it — which left anyone
        // whose ROM2 didn't come across in a folder import with no way to add it at all (#540). Accept
        // it on its extension and copy it in verbatim; the core finds it by the stem it already
        // carries, so it must keep its exact name.
        if (extension(source.name) in COMPANION_EXTS) {
            val target = File(directory.apply { mkdirs() }, safeName(source.name))
            if (!replace && target.exists()) return Imported(target, null, taken = true)
            copy(source, target)
            return Imported(target, null)
        }
        val info = source.probe()
            ?: error(if (source.isPs1()) "This is a PlayStation 1 BIOS. $PS1_BIOS_ADVICE" else "Not a valid PlayStation 2 BIOS.")
        val target = uniqueFile(directory.apply { mkdirs() }, safeName(source.name))
        copy(source, target)
        if (target.length() == 0L) {
            target.delete()
            error("The BIOS file is empty.")
        }
        return Imported(target, info)
    }

    /** Import every PS2 BIOS among [sources], the files of one folder, with its companions. */
    fun importFolder(directory: File, sources: List<BiosSource>): Folder {
        val imported = ArrayList<Imported>()
        var ps1 = false
        // Remember what each BIOS was called in the source folder AND what it ended up
        // called here: sanitising and de-duplication can rename it, and the companions below
        // are matched by stem, so they have to follow the name the file actually got.
        val importedStems = HashMap<String, String>()
        for (source in sources) {
            runCatching { importFile(directory, source) }
                .onSuccess {
                    imported += it
                    importedStems[stem(source.name).lowercase()] = stem(it.file.name)
                }
                .onFailure { if (runCatching { source.isPs1() }.getOrDefault(false)) ps1 = true }
        }
        for (source in sources) {
            val ext = extension(source.name)
            if (ext !in COMPANION_EXTS) continue
            val stem = importedStems[stem(source.name).lowercase()] ?: continue
            runCatching { copy(source, File(directory, "$stem.$ext")) }
        }
        return Folder(imported, ps1)
    }

    private fun copy(source: BiosSource, target: File) {
        val input = source.open() ?: error("Unable to read the file.")
        input.use { target.outputStream().use(it::copyTo) }
    }

    private fun uniqueFile(directory: File, requested: String): File {
        val first = File(directory, requested)
        if (!first.exists()) return first
        val name = stem(requested)
        val extension = requested.removePrefix(name)
        var index = 2
        while (true) {
            val candidate = File(directory, "$name ($index)$extension")
            if (!candidate.exists()) return candidate
            index++
        }
    }

    private fun safeName(name: String) = name.replace(Regex("[^A-Za-z0-9._-]"), "_")
    private fun stem(name: String) = name.substringBeforeLast('.')
    private fun extension(name: String) = name.substringAfterLast('.', "").lowercase()
}
