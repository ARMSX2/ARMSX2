package com.armsx2.ui.ps2

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.os.storage.StorageManager
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.platform.LocalContext
import androidx.documentfile.provider.DocumentFile
import com.armsx2.i18n.I18n
import java.io.File
import java.util.concurrent.atomic.AtomicReference

/**
 * PS2 Mode's own way to files and folders, in place of the system's pickers: the storage as lists
 * of rows (Version Information's style), a folder opening into its folders and then its files.
 *
 * The app reads the storage itself where it may: every drive by path once All files access is
 * granted (the GitHub build asks for it here first), else the folders the app has already been
 * given (the game folders) and its own data folder. "Other location" hands over to the system's
 * picker for anywhere else, which is the only way there without that access.
 */
class Ps2Picker internal constructor(
    private val context: Context,
    private val controller: Ps2Controller,
    private val openFile: (Array<String>, (Uri?) -> Unit) -> Unit,
    private val openFolder: ((Uri?) -> Unit) -> Unit,
    private val createFile: (String, (Uri?) -> Unit) -> Unit,
    private val askAllFiles: (then: () -> Unit) -> Unit,
) {
    private enum class Mode { FILE, FOLDER, SAVE }

    /** A file of [extensions] (any when empty, lower case, no dot); [onPick] gets it as a Uri. */
    fun file(title: String, extensions: Set<String> = emptySet(), mime: Array<String> = arrayOf("*/*"), onPick: (Uri) -> Unit) =
        askAllFiles {
            browse(title, Mode.FILE, extensions, other = { openFile(mime) { it?.let(onPick) } }) { picked ->
                picked.uri?.let(onPick)
            }
        }

    /** A folder; [onPick] gets it as a DocumentFile (a tree from the system's picker, a path otherwise). */
    fun folder(title: String, onPick: (DocumentFile) -> Unit) =
        askAllFiles {
            browse(title, Mode.FOLDER, emptySet(), other = {
                openFolder { uri ->
                    uri ?: return@openFolder
                    runCatching {
                        context.contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
                    }
                    DocumentFile.fromTreeUri(context, uri)?.let(onPick)
                }
            }) { picked -> picked.doc?.let(onPick) }
        }

    /** Where to write [name]: a folder is picked and the file made in it; [onPick] gets the new file's Uri. */
    fun saveAs(title: String, name: String, mime: String = "application/octet-stream", onPick: (Uri) -> Unit) =
        askAllFiles {
            browse(title, Mode.SAVE, emptySet(), other = { createFile(name) { it?.let(onPick) } }) { picked ->
                val dir = picked.doc ?: return@browse
                val made = picked.file?.let { f -> Uri.fromFile(uniqueIn(f, name)) }
                    ?: runCatching { dir.createFile(mime, name)?.uri }.getOrNull()
                made?.let(onPick)
            }
        }

    /** What was picked: a file's Uri, or a folder (as a path when there is one). */
    private class Picked(val uri: Uri?, val doc: DocumentFile?, val file: File?)

    private fun browse(title: String, mode: Mode, extensions: Set<String>, other: () -> Unit, onPick: (Picked) -> Unit) {
        val depth = controller.levels.size
        val done = { picked: Picked ->
            controller.closeTo(depth)
            onPick(picked)
        }
        val roots = roots()
        val rootNodes = buildList<Ps2Node> {
            for (r in roots) add(dirNode("pick:${r.name}", r.name, r.entry, mode, extensions, done))
            add(Ps2Node.Action("pick:other", I18n.get("ps2.otherLocation")) {
                controller.closeTo(depth)
                other()
            })
        }
        controller.open(Ps2Node.Folder("pick", title, layout = Ps2Layout.ROWS) { rootNodes })
    }

    private fun dirNode(key: String, where: String, dir: Entry, mode: Mode, extensions: Set<String>, done: (Picked) -> Unit): Ps2Node.Folder =
        Ps2Node.Folder(key, where, layout = Ps2Layout.ROWS) {
            val entries = dir.list()
            buildList {
                when (mode) {
                    Mode.FOLDER -> add(Ps2Node.Action("$key/.use", I18n.get("setup.button.selectFolder")) { done(Picked(null, dir.doc(), dir.file)) })
                    Mode.SAVE -> add(Ps2Node.Action("$key/.save", I18n.get("action.save")) { done(Picked(null, dir.doc(), dir.file)) })
                    Mode.FILE -> {}
                }
                for (e in entries.filter { it.isDir }) add(dirNode("$key/${e.name}", "$where  >  ${e.name}", e, mode, extensions, done))
                if (mode == Mode.FILE) {
                    for (e in entries.filter { !it.isDir && (extensions.isEmpty() || it.name.substringAfterLast('.', "").lowercase() in extensions) }) {
                        add(Ps2Node.Action("$key/${e.name}", e.name, sub = sizeText(e.size), art = Ps2Art.Doc) { done(Picked(e.uri, null, null)) })
                    }
                }
            }
        }

    /** A place to browse: a path the app can read, or a folder it was given through the system's picker. */
    private class Entry(val name: String, val isDir: Boolean, val size: Long, val file: File?, val tree: DocumentFile?) {
        val uri: Uri? get() = file?.let { Uri.fromFile(it) } ?: tree?.uri
        fun doc(): DocumentFile? = file?.let { DocumentFile.fromFile(it) } ?: tree

        /** Folders, then files, by name; hidden ones left out. */
        fun list(): List<Entry> {
            val file = file
            val tree = tree
            val kids = when {
                file != null -> runCatching { file.listFiles()?.toList() }.getOrNull().orEmpty()
                    .filter { !it.name.startsWith(".") }
                    .map { Entry(it.name, it.isDirectory, if (it.isFile) it.length() else 0L, it, null) }
                tree != null -> runCatching { tree.listFiles().toList() }.getOrDefault(emptyList())
                    .filter { !(it.name ?: ".").startsWith(".") }
                    .map { Entry(it.name.orEmpty(), it.isDirectory, it.length(), null, it) }
                else -> emptyList()
            }
            return kids.filter { it.isDir }.sortedBy { it.name.lowercase() } + kids.filter { !it.isDir }.sortedBy { it.name.lowercase() }
        }
    }

    private class Root(val name: String, val entry: Entry)

    /**
     * Where browsing starts: with All files access, the Download folder and each drive in; without
     * it, the folders the app was given and its own data folder.
     */
    private fun roots(): List<Root> {
        val out = ArrayList<Root>()
        if (canBrowse()) {
            val download = Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS)
            if (download.canRead()) out += Root(download.name, Entry(download.name, true, 0L, download, null))
            val sm = context.getSystemService(StorageManager::class.java)
            sm?.storageVolumes?.filter { it.state == Environment.MEDIA_MOUNTED }?.forEach { v ->
                val dir = v.directory?.takeIf { it.canRead() } ?: return@forEach
                val name = v.getDescription(context)
                out += Root(name, Entry(name, true, 0L, dir, null))
            }
            return out
        }
        for (p in context.contentResolver.persistedUriPermissions) {
            if (!p.isReadPermission) continue
            val tree = runCatching { DocumentFile.fromTreeUri(context, p.uri) }.getOrNull() ?: continue
            if (!tree.isDirectory) continue
            val name = tree.name ?: continue
            out += Root(name, Entry(name, true, 0L, null, tree))
        }
        val own = runCatching { File(com.armsx2.runtime.MainActivityRuntime.assetCopyRoot(context)) }.getOrNull()
        if (own != null && own.canRead()) out += Root("ARMSX2", Entry("ARMSX2", true, 0L, own, null))
        return out
    }

    private fun uniqueIn(dir: File, name: String): File {
        var f = File(dir, name)
        if (!f.exists()) return f
        val base = name.substringBeforeLast('.', name)
        val ext = name.substringAfterLast('.', "").let { if (it.isEmpty()) "" else ".$it" }
        var n = 2
        while (f.exists()) f = File(dir, "$base ($n)$ext").also { n++ }
        return f
    }

    companion object {
        /** The app may read any file by path (All files access granted). */
        fun canBrowse(): Boolean = Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && Environment.isExternalStorageManager()

        fun sizeText(bytes: Long): String = when {
            bytes >= 1L shl 30 -> "%.1f GB".format(bytes / (1L shl 30).toFloat())
            bytes >= 1L shl 20 -> "%.1f MB".format(bytes / (1L shl 20).toFloat())
            else -> "${(bytes + 1023) / 1024} KB"
        }
    }
}

/**
 * PS2 Mode's picker for the screen it is used in, with the system's pickers behind "Other location"
 * and the All files access request (GitHub build) before the first browse.
 */
@Composable
fun rememberPs2Picker(): Ps2Picker {
    val context = LocalContext.current
    val controller = Ps2Ui.controller
    val fileDone = remember { AtomicReference<((Uri?) -> Unit)?>(null) }
    val folderDone = remember { AtomicReference<((Uri?) -> Unit)?>(null) }
    val createDone = remember { AtomicReference<((Uri?) -> Unit)?>(null) }
    val allFilesThen = remember { AtomicReference<(() -> Unit)?>(null) }
    val fileLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { fileDone.getAndSet(null)?.invoke(it) }
    val folderLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { folderDone.getAndSet(null)?.invoke(it) }
    val createLauncher = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { createDone.getAndSet(null)?.invoke(it) }
    val allFiles = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        // Whatever was answered, browse: with access, every drive; without, what the app was given.
        allFilesThen.getAndSet(null)?.invoke()
    }
    return remember(controller) {
        Ps2Picker(
            context, controller,
            openFile = { mime, done -> fileDone.set(done); runCatching { fileLauncher.launch(mime) }.onFailure { fileDone.set(null) } },
            openFolder = { done -> folderDone.set(done); runCatching { folderLauncher.launch(null) }.onFailure { folderDone.set(null) } },
            createFile = { name, done -> createDone.set(done); runCatching { createLauncher.launch(name) }.onFailure { createDone.set(null) } },
            askAllFiles = { then ->
                if (Ps2Picker.canBrowse() || !com.armsx2.BuildConfig.STORAGE_ALL_FILES || Ps2AllFiles.asked) then()
                else {
                    // Asked once per run: the answer is the system's to keep, and a "no" still browses.
                    Ps2AllFiles.asked = true
                    controller.ask(I18n.get("ps2.allFiles.ask"), yes = I18n.get("action.ok"), no = I18n.get("action.cancel"), focusNo = false, onNo = then) {
                        allFilesThen.set(then)
                        val intent = Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:${context.packageName}"))
                        runCatching { allFiles.launch(intent) }.onFailure { allFilesThen.getAndSet(null)?.invoke() }
                    }
                }
            },
        )
    }
}

private object Ps2AllFiles {
    @Volatile var asked = false
}
