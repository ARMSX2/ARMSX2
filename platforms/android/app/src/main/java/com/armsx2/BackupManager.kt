package com.armsx2

import android.content.Context
import org.json.JSONObject
import java.util.zip.ZipFile
import java.util.zip.CRC32
import com.armsx2.runtime.MainActivityRuntime
import java.io.File
import java.io.InputStream
import java.io.OutputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

/**
 * One-file export/import of everything the user would lose by reinstalling: save states, memory
 * cards, artwork, per-game settings, controller profiles, patches, and every preference.
 *
 * Reinstalling currently wipes all of it. ROMs and BIOS survive because they live outside the app
 * (true-SAF), but app-private data does not — and SharedPreferences are wiped even when the data
 * folder is reused, which is why settings alone are not enough to back up.
 *
 * Archives are portable between the sideload and Play builds: the preference file has a fixed name
 * ("ARMSX2", not the usual "<package>_preferences"), and the data-root entries are stored relative
 * to whatever [MainActivityRuntime.assetCopyRoot] resolves to, so moving between packages — or onto
 * a device with a different data folder — restores into the right place either way.
 *
 * Deliberately does NOT include:
 *  - `textures/` and `videos/` — texture packs run to gigabytes and are re-downloadable; putting
 *    them in would make the archive impossible to hand around, which defeats the purpose.
 *  - `bios/` — the user's own dumps; they keep those themselves and we should not copy them around.
 *  - `cache/`, `logs/`, `pgo/`, `resources/`, `shaders/` — all regenerated on demand. Shader caches
 *    in particular are large, GPU-specific, and actively harmful to restore onto another device.
 */
object BackupManager {
    private const val MANIFEST = "armsx2-backup.json"
    private const val PREFS_DIR = "prefs/"
    private const val FILES_DIR = "files/"

    /** Data-root entries worth preserving. Anything absent is skipped silently. */
    internal val userDirectories = listOf(
        // memcard-backups rides along deliberately. It is the per-card snapshot rotation
        // ([MemoryCardBackup]), and a card restored onto a new phone from this archive is exactly
        // as likely to be the broken one — so the history that can undo it has to travel too. A
        // card is mostly erased space, so the compressed rotation is small next to sstates.
        "sstates", "memcards", "memcard-backups", "covers", "gamesettings", "inputprofiles",
        "cheats", "patches", "snaps",
        // Arcade games' board settings (their SRAM, what each test menu saves; Arcade.sramFile).
        "arcade",
    )
    private val INCLUDED_FILES = listOf(
        "armsx2-settings.json", "PCSX2-Android.ini", "achievements.ini",
    )

    /** Root files that hold user data and travel with a folder change (the RetroAchievements
     *  sign-in token is kept only in achievements.ini). */
    internal val userRootFiles = listOf("achievements.ini")

    /** Named to avoid colliding with `kotlin.Result`, which is a default import. */
    data class BackupResult(val ok: Boolean, val detail: String)

    private fun prefsDir(context: Context): File =
        File(context.applicationInfo.dataDir, "shared_prefs")

    // ---- export ----------------------------------------------------------------------------

    /** Blocking. Writes a backup archive to [out]. */
    fun export(context: Context, out: OutputStream): BackupResult {
        val root = File(MainActivityRuntime.assetCopyRoot(context))
        var files = 0
        var bytes = 0L
        return runCatching {
            ZipOutputStream(out.buffered()).use { zip ->
                zip.putNextEntry(ZipEntry(MANIFEST))
                zip.write(
                    ("{\"schemaVersion\":1,\"package\":\"${context.packageName}\"," +
                        "\"versionName\":\"${appVersion(context)}\"}").toByteArray()
                )
                zip.closeEntry()

                // Preferences live outside the data root (/data/data/<pkg>/shared_prefs) and hold
                // controller mappings, touch layouts, playtime, theme and the settings tiers. They
                // are wiped on reinstall even if the data folder is reused, so they matter most.
                prefsDir(context).listFiles()
                    ?.filter { it.isFile && it.name.endsWith(".xml") }
                    ?.forEach { f ->
                        bytes += addFile(zip, f, PREFS_DIR + f.name)
                        files++
                    }

                INCLUDED_FILES.forEach { name ->
                    val f = File(root, name)
                    if (f.isFile) { bytes += addFile(zip, f, FILES_DIR + name); files++ }
                }
                userDirectories.forEach { dir ->
                    val d = File(root, dir)
                    if (!d.isDirectory) return@forEach
                    d.walkTopDown().filter { it.isFile }.forEach { f ->
                        val rel = FILES_DIR + dir + "/" +
                            f.relativeTo(d).path.replace(File.separatorChar, '/')
                        bytes += addFile(zip, f, rel)
                        files++
                    }
                }
            }
            BackupResult(true, "$files files, ${bytes / 1024 / 1024} MB")
        }.getOrElse { BackupResult(false, it.message ?: "export failed") }
    }

    private fun addFile(zip: ZipOutputStream, f: File, entryName: String): Long {
        zip.putNextEntry(ZipEntry(entryName))
        val n = f.inputStream().use { it.copyTo(zip) }
        zip.closeEntry()
        return n
    }

    // ---- import ----------------------------------------------------------------------------

    class StagedRestore internal constructor(
        internal val directory: File,
        internal val entries: List<Pair<File, File>>,
        internal val dataRoot: File,
        internal val preferencesRoot: File,
    ) : AutoCloseable {
        val fileCount: Int get() = entries.size
        override fun close() { directory.deleteRecursively() }
    }

    /** Validate the complete ZIP and extract every allowed file before touching live data. */
    fun stageRestore(context: Context, input: InputStream): StagedRestore {
        check(MainActivityRuntime.eState.value == EmuState.STOPPED)
        val stage = java.nio.file.Files.createTempDirectory(context.filesDir.toPath(), "backup-restore-").toFile()
        try {
            val archive = File(stage, "archive.zip")
            archive.outputStream().use { input.copyTo(it) }
            val root = File(MainActivityRuntime.assetCopyRoot(context)).canonicalFile
            val prefs = prefsDir(context).canonicalFile
            val entries = mutableListOf<Pair<File, File>>()
            val destinations = mutableSetOf<File>()
            ZipFile(archive).use { zip ->
                val manifest = zip.getEntry(MANIFEST) ?: error("Missing backup manifest")
                require(manifest.size in 1..65536)
                val manifestBytes = zip.getInputStream(manifest).use { it.readBytes() }
                require(manifestBytes.size.toLong() == manifest.size &&
                    CRC32().apply { update(manifestBytes) }.value == manifest.crc) { "Corrupt backup manifest" }
                val metadata = JSONObject(manifestBytes.toString(Charsets.UTF_8))
                require(metadata.optInt("schemaVersion") == 1) { "Unsupported backup version" }
                val seen = mutableSetOf<String>()
                for (entry in zip.entries()) {
                    require(seen.add(entry.name)) { "Duplicate backup entry" }
                    if (entry.name == MANIFEST || entry.isDirectory) continue
                    val target = destinationFor(entry.name, prefs, root)
                    require(destinations.add(target)) { "Duplicate restore destination" }
                    require(!target.exists() || target.isFile) { "Restore destination is not a file" }
                    val staged = File(stage, "entry-${entries.size}")
                    val crc = CRC32()
                    var size = 0L
                    zip.getInputStream(entry).use { stream ->
                        staged.outputStream().use { output ->
                            val buffer = ByteArray(65536)
                            while (true) {
                                val count = stream.read(buffer)
                                if (count < 0) break
                                output.write(buffer, 0, count)
                                crc.update(buffer, 0, count)
                                size += count
                            }
                        }
                    }
                    require(size == entry.size && crc.value == entry.crc) { "Corrupt backup entry" }
                    if (entry.name.startsWith(PREFS_DIR)) validatePreferences(staged)
                    entries += staged to target
                }
            }
            require(entries.isNotEmpty()) { "Empty backup" }
            for (target in destinations) {
                var parent = target.parentFile
                while (parent != null) {
                    require(parent !in destinations) { "Conflicting backup paths" }
                    require(!parent.exists() || parent.isDirectory) { "Restore parent is not a directory" }
                    parent = parent.parentFile
                }
            }
            archive.delete()
            return StagedRestore(stage, entries, root, prefs)
        } catch (e: Exception) {
            stage.deleteRecursively()
            throw e
        }
    }

    private fun validatePreferences(file: File) {
        val parser = android.util.Xml.newPullParser()
        parser.setFeature(org.xmlpull.v1.XmlPullParser.FEATURE_PROCESS_DOCDECL, false)
        file.inputStream().use { input ->
            parser.setInput(input, null)
            require(parser.nextTag() == org.xmlpull.v1.XmlPullParser.START_TAG && parser.name == "map") {
                "Invalid preferences file"
            }
            while (parser.next() != org.xmlpull.v1.XmlPullParser.END_DOCUMENT) {
                require(parser.eventType != org.xmlpull.v1.XmlPullParser.DOCDECL)
            }
        }
    }

    internal fun destinationFor(name: String, prefs: File, root: File): File {
        val parts = name.split('/')
        require(parts.none { it.isBlank() || it == "." || it == ".." || '\\' in it })
        val base = when (parts.first()) {
            "prefs" -> {
                require(parts.size == 2 && parts[1].endsWith(".xml"))
                prefs
            }
            "files" -> {
                require(parts.size >= 2)
                require((parts.size == 2 && parts[1] in INCLUDED_FILES) ||
                    (parts.size >= 3 && parts[1] in userDirectories))
                root
            }
            else -> error("Unknown backup entry")
        }
        val target = File(base.canonicalFile, parts.drop(1).joinToString("/"))
        require(target == target.canonicalFile)
        require(target.path.startsWith(base.canonicalPath + File.separator))
        return target
    }

    /**
     * Install staged files using same-directory replacements. Prepare every replacement first;
     * if an installation fails, restore the original files before returning. The caller holds
     * MainActivityRuntime.beginDataRootChange() through installation and any immediate restart.
     */
    internal fun installRestoreReserved(context: Context, staged: StagedRestore): BackupResult {
        data class Replacement(val target: File, val incoming: File, val original: File?)
        val prepared = mutableListOf<Replacement>()
        val installed = mutableListOf<Replacement>()
        var rollbackFailed = false
        return try {
            check(MainActivityRuntime.eState.value == EmuState.STOPPED)
            require(File(MainActivityRuntime.assetCopyRoot(context)).canonicalFile == staged.dataRoot) {
                "Data folder changed after validation"
            }
            require(prefsDir(context).canonicalFile == staged.preferencesRoot)
            for ((source, target) in staged.entries) {
                require(target == target.canonicalFile)
                require(!target.exists() || target.isFile)
                val parent = requireNotNull(target.parentFile)
                check(parent.isDirectory || parent.mkdirs())
                val incoming = File.createTempFile(".restore-", ".new", parent)
                var original: File? = null
                try {
                    if (target == File(staged.preferencesRoot, "ARMSX2.xml")) {
                        writeLocalStoragePreferences(context, staged.dataRoot, source, incoming)
                    } else {
                        source.copyTo(incoming, overwrite = true)
                    }
                    if (target.exists()) {
                        original = File.createTempFile(".restore-", ".old", parent)
                        target.copyTo(original, overwrite = true)
                    }
                    prepared += Replacement(target, incoming, original)
                } catch (e: Exception) {
                    incoming.delete()
                    original?.delete()
                    throw e
                }
            }
            check(MainActivityRuntime.eState.value == EmuState.STOPPED)
            for (replacement in prepared) {
                check(MainActivityRuntime.eState.value == EmuState.STOPPED)
                check(replacement.incoming.renameTo(replacement.target)) { "Cannot replace ${replacement.target.name}" }
                installed += replacement
            }
            BackupResult(true, "${installed.size} files")
        } catch (e: Exception) {
            for (replacement in installed.asReversed()) {
                val restored = replacement.original?.renameTo(replacement.target) ?: replacement.target.delete()
                if (!restored) rollbackFailed = true
            }
            BackupResult(false, if (rollbackFailed) "Restore failed; original copies retained beside affected files" else e.message ?: "restore failed")
        } finally {
            for (replacement in prepared) {
                replacement.incoming.delete()
                if (!rollbackFailed) replacement.original?.delete()
            }
            staged.close()
        }
    }

    // The archive does not contain ROMs, BIOS dumps or Android URI grants. Keep the current
    // installation's location choices, in particular the root into which the files were restored.
    private fun writeLocalStoragePreferences(context: Context, dataRoot: File, source: File, target: File) {
        val locationKeys = setOf("systemDir", "bios", "biosDir", "roms", "romsDirs", "romsDirsWithoutSubfolders", "setupComplete")
        val local = MainActivityRuntime.prefs.all.filterKeys { it in locationKeys }.toMutableMap()
        val internalRoot = (context.getExternalFilesDir(null) ?: context.dataDir).canonicalFile
        if (dataRoot == internalRoot) local.remove("systemDir")
        else local["systemDir"] = dataRoot.path

        val parser = android.util.Xml.newPullParser()
        val writer = android.util.Xml.newSerializer()
        source.inputStream().use { input ->
            target.outputStream().use { output ->
                parser.setInput(input, null)
                writer.setOutput(output, "UTF-8")
                writer.startDocument("UTF-8", true)
                require(parser.nextTag() == org.xmlpull.v1.XmlPullParser.START_TAG && parser.name == "map")
                writer.startTag(null, "map")
                while (true) {
                    when (parser.next()) {
                        org.xmlpull.v1.XmlPullParser.START_TAG -> {
                            if (parser.depth == 2 && parser.getAttributeValue(null, "name") in locationKeys) {
                                val depth = parser.depth
                                do {
                                    require(parser.next() != org.xmlpull.v1.XmlPullParser.END_DOCUMENT)
                                } while (parser.eventType != org.xmlpull.v1.XmlPullParser.END_TAG || parser.depth != depth)
                            } else {
                                writer.startTag(null, parser.name)
                                for (i in 0 until parser.attributeCount)
                                    writer.attribute(null, parser.getAttributeName(i), parser.getAttributeValue(i))
                            }
                        }
                        org.xmlpull.v1.XmlPullParser.TEXT -> writer.text(parser.text)
                        org.xmlpull.v1.XmlPullParser.END_TAG -> {
                            if (parser.depth == 1) break
                            writer.endTag(null, parser.name)
                        }
                        org.xmlpull.v1.XmlPullParser.END_DOCUMENT -> error("Incomplete preferences map")
                    }
                }
                for ((key, value) in local) {
                    when (value) {
                        is String -> writer.startTag(null, "string").attribute(null, "name", key).text(value).endTag(null, "string")
                        is Boolean -> writer.startTag(null, "boolean").attribute(null, "name", key)
                            .attribute(null, "value", value.toString()).endTag(null, "boolean")
                        is Set<*> -> {
                            writer.startTag(null, "set").attribute(null, "name", key)
                            for (item in value.filterIsInstance<String>())
                                writer.startTag(null, "string").text(item).endTag(null, "string")
                            writer.endTag(null, "set")
                        }
                    }
                }
                writer.endTag(null, "map")
                writer.endDocument()
            }
        }
    }

    /** Blocking compatibility entry point for callers already providing confirmation. */
    fun restore(context: Context, input: InputStream): BackupResult {
        if (!MainActivityRuntime.beginDataRootChange())
            return BackupResult(false, "Stop the game before restoring")
        return try {
            runCatching { installRestoreReserved(context, stageRestore(context, input)) }
                .getOrElse { BackupResult(false, it.message ?: "restore failed") }
        } finally {
            MainActivityRuntime.endDataRootChange()
        }
    }

    fun suggestedName(context: Context): String =
        "ARMSX2-backup-${appVersion(context)}.zip"

    private fun appVersion(context: Context): String = runCatching {
        context.packageManager.getPackageInfo(context.packageName, 0).versionName ?: "unknown"
    }.getOrDefault("unknown")
}
