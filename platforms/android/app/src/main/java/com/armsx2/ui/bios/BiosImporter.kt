// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.bios

import android.content.Context
import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import com.armsx2.BiosInfo
import com.armsx2.arcade.Arcade
import com.armsx2.i18n.I18n
import java.io.File
import java.io.InputStream
import kr.co.iefriends.pcsx2.NativeApp

/** What the player should know after a folder was imported: that it held nothing of use, which companions came without
 *  a BIOS, which files were left as they are, or which were refused. Null when there is nothing to say. */
internal fun folderMessage(found: BiosImporter.Folder): String? {
    if (found.imported.isEmpty()) return I18n.get(if (found.ps1) "setup.bios.error.ps1Folder" else "setup.bios.error.noneFound")
    val kept = found.imported.filter { it.taken }.map { it.file.name }
    return listOfNotNull(
        companionMessage(found.imported),
        if (kept.isEmpty()) null else I18n.get("bios.companion.kept").format(kept.joinToString(", ")),
        refusedMessage(found.imported),
    ).joinToString("\n\n").ifEmpty { null }
}

/** Names the companions among [imported] that are in place, when no BIOS came with them: the list shows a BIOS, and
 *  nothing shows a companion. Null when there is nothing to say. */
internal fun companionMessage(imported: List<BiosImporter.Imported>): String? {
    if (imported.any { it.info != null }) return null
    val placed = imported.filterNot { it.taken || it.refused }.ifEmpty { return null }
    return I18n.get("bios.companion.added").format(placed.joinToString(", ") { it.file.name })
}

/** Names the companions among [imported] that were refused. Null when there is none. */
private fun refusedMessage(imported: List<BiosImporter.Imported>): String? {
    val refused = imported.filter { it.refused }.ifEmpty { return null }
    return I18n.get("bios.companion.refused").format(refused.joinToString(", ") { it.file.name })
}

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

/** What deleting a BIOS takes: [files], the BIOS first. The question names each one, and nothing else is deleted. */
class BiosDeletion(private val files: List<File>) {
    val bios: File get() = files.first()
    val question: String get() {
        val companions = files.drop(1)
        if (companions.isEmpty()) return bios.name
        return bios.name + "\n\n" + I18n.get("bios.delete.companions").format(companions.joinToString(", ") { it.name })
    }

    /** Deletes the files in order. The first one that would not go, with the rest left alone, or null. */
    fun run(): File? {
        for (file in files) if (!file.delete() && file.exists()) return file
        return null
    }
}

/**
 * Copies BIOS files, and the files that go with them, into the BIOS folder, for the setup wizard and
 * the BIOS screen. A file already there stays as it is: the same BIOS is not copied twice, another one
 * of that name gets a number, and another companion of that name is left out.
 */
object BiosImporter {
    /** Files the core looks for beside a BIOS, as "<stem>.<ext>", and the ROMs also as "<file name>.<ext>".
     *  mec/nvm hold the console's clock and settings, which the core writes; rom1/rom2/erom are extra ROM
     *  regions. rom2 is where the Chinese SCPH-50009 keeps its fonts, without which Chinese games start to
     *  a black screen (#540). None of them is a BIOS image. */
    private val COMPANION_EXTS = setOf("mec", "nvm", "rom1", "rom2", "erom")

    /**
     * [file] in the BIOS folder, with what the core reads in it, or null [info] for a companion.
     * [taken]: a different file has that name, and it was left as it is. [refused]: there is no file, as it could not
     * be put there while a game runs ([canPlace]).
     */
    class Imported(val file: File, val info: BiosInfo?, val taken: Boolean = false, val refused: Boolean = false) {
        /** It may become the BIOS in use. An arcade board's BIOS cannot run console games: it is in use for
         *  arcade games instead. */
        val selectable: Boolean get() = info != null && !Arcade.isArcadeBios(info)
    }

    /** What a folder held: its BIOS files, and the companions that belong to a BIOS here. [ps1]: it held
     *  no PS2 BIOS, but a PlayStation 1 one. */
    class Folder(val imported: List<Imported>, val ps1: Boolean)

    /** Import [source], or fail with a message for the player. [replace]: a companion may take the
     *  place of the file that has its name, where [canPlace] allows it. [gameRuns]: a game runs. */
    @Synchronized
    fun importFile(directory: File, source: BiosSource, replace: Boolean = false, gameRuns: Boolean = false): Imported {
        if (!isCompanion(source.name)) return importBios(directory, source)
            ?: error(I18n.get(if (source.isPs1()) "bios.error.ps1" else "bios.error.notPs2"))
        // Its BIOS may still be to come: then it keeps its own name.
        val name = installedBiosNames(directory).firstNotNullOfOrNull { companionName(source.name, it, it) }
            ?: "${safeName(stem(source.name))}.${extension(source.name)}"
        val companion = importCompanion(directory, source, name, replace, gameRuns)
        refusedMessage(listOf(companion))?.let { error(it) }
        return companion
    }

    /** Whether a companion called [name] may be added or replaced while a game runs ([gameRuns]). Not an .nvm: the
     *  console holds its own and writes that when the game closes. It only reads the others, at its start. */
    fun canPlace(name: String, gameRuns: Boolean): Boolean = !gameRuns || extension(name) != "nvm"

    /** Import every PS2 BIOS among [sources], the files of one folder, with its companions. A companion
     *  with no BIOS in the folder goes to the one in the BIOS folder it belongs to. [gameRuns]: a game runs. */
    @Synchronized
    fun importFolder(directory: File, sources: List<BiosSource>, gameRuns: Boolean): Folder {
        // The BIOS that runs is among these, so the companions of any other can come in.
        val before = installedBiosNames(directory)
        val (companions, others) = sources.partition { isCompanion(it.name) }
        // By the name each has in the source folder, which its companions share.
        val found = others.mapNotNull { source ->
            runCatching { importBios(directory, source) }.getOrNull()?.let { source.name to it }
        }
        val beside = companions.flatMap { source ->
            found.mapNotNull { (name, bios) -> companionName(source.name, name, bios.file.name) }
                .ifEmpty { installedBiosNames(directory).mapNotNull { companionName(source.name, it, it) } }
                .distinct()
                .mapNotNull { name ->
                    val mayRun = gameRuns && before.any { companionName(name, it, it) != null }
                    runCatching { importCompanion(directory, source, name, replace = false, mayRun) }.getOrNull()
                }
        }
        val ps1 = found.isEmpty() && others.any { runCatching { it.isPs1() }.getOrDefault(false) }
        return Folder(found.map { it.second } + beside, ps1)
    }

    /** What deleting [bios] takes with it: the companions the core reads with it, but for those that another of
     *  [installed], the BIOS files of the folder, reads too. Left behind, they would go to the next BIOS of that name. */
    fun deletion(bios: File, installed: List<File>): BiosDeletion {
        val others = installed.filter { it != bios }
        val companions = bios.parentFile?.listFiles().orEmpty().filter { file ->
            file.isFile && isCompanion(file.name) && goesWith(file, bios) && others.none { goesWith(file, it) }
        }
        return BiosDeletion(listOf(bios) + companions.sortedBy { it.name.lowercase() })
    }

    /** Whether [companion] has the name the core looks for beside [bios]: "<stem>.<ext>" or "<file name>.<ext>". */
    private fun goesWith(companion: File, bios: File): Boolean =
        stem(companion.name).let { it.equals(stem(bios.name), ignoreCase = true) || it.equals(bios.name, ignoreCase = true) }

    /** The BIOS [source] in the BIOS folder, copied there unless it already is, or null when it is no PS2 BIOS. */
    private fun importBios(directory: File, source: BiosSource): Imported? {
        val info = source.probe() ?: return null
        val name = safeName(source.name)
        var index = 1
        while (true) {
            val candidate = if (index == 1) name else "${stem(name)} ($index)${name.removePrefix(stem(name))}"
            val existing = existing(directory, candidate) ?: return Imported(copy(source, File(directory, candidate)), info)
            if (sameBytes(source, existing)) return Imported(existing, info)
            index++
        }
    }

    /** The companion [source] in the BIOS folder as [name], where a file of that name stays unless [replace]. */
    private fun importCompanion(directory: File, source: BiosSource, name: String, replace: Boolean, gameRuns: Boolean): Imported {
        val existing = existing(directory, name)
        val allowed = canPlace(name, gameRuns)
        if (existing != null && !(replace && allowed)) return Imported(existing, null, taken = !sameBytes(source, existing))
        if (!allowed) return Imported(File(directory, name), null, refused = true)
        return Imported(copy(source, existing ?: File(directory, name)), null)
    }

    /** The name [companion] has beside [installed], the BIOS that was called [bios] where both come from,
     *  or null when it belongs to another one. */
    private fun companionName(companion: String, bios: String, installed: String): String? {
        val base = safeName(stem(companion))
        return when {
            base.equals(safeName(stem(bios)), ignoreCase = true) -> "${stem(installed)}.${extension(companion)}"
            base.equals(safeName(bios), ignoreCase = true) -> "$installed.${extension(companion)}"
            else -> null
        }
    }

    private fun installedBiosNames(directory: File): List<String> =
        directory.listFiles().orEmpty().filter(File::isFile).map(File::getName).filterNot(::isCompanion).sorted()

    /** The file called [name], in any case: the phone's storage does not tell cases apart. */
    private fun existing(directory: File, name: String): File? =
        directory.listFiles().orEmpty().firstOrNull { it.name.equals(name, ignoreCase = true) }

    private fun sameBytes(source: BiosSource, file: File): Boolean =
        file.isFile && open(source).use { it.readBytes() }.contentEquals(file.readBytes())

    /** Written beside [target] first, so a copy that breaks off leaves nothing, and whatever was there. */
    private fun copy(source: BiosSource, target: File): File {
        target.parentFile?.mkdirs()
        val temporary = File(target.parentFile, ".${target.name}.import")
        try {
            open(source).use { input -> temporary.outputStream().use(input::copyTo) }
            if (temporary.length() == 0L) error("The file is empty.")
            if (!temporary.renameTo(target)) temporary.copyTo(target, overwrite = true)
        } finally {
            temporary.delete()
        }
        return target
    }

    private fun open(source: BiosSource): InputStream = source.open() ?: error("Unable to read the file.")
    internal fun isCompanion(name: String) = extension(name) in COMPANION_EXTS
    private fun safeName(name: String) = name.replace(Regex("[^A-Za-z0-9._-]"), "_")
    private fun stem(name: String) = name.substringBeforeLast('.')
    private fun extension(name: String) = name.substringAfterLast('.', "").lowercase()
}
