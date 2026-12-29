package com.armsx2.ui.ps2

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.os.storage.StorageManager
import android.provider.DocumentsContract
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.platform.LocalContext
import androidx.core.content.FileProvider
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

    /**
     * A file of [extensions] (any when empty, lower case, no dot); [onPick] gets it as a content
     * Uri that reads (and names itself) as a picked document does. [onCancel] when nothing is picked.
     */
    fun file(title: String, extensions: Set<String> = emptySet(), mime: Array<String> = arrayOf("*/*"), onCancel: () -> Unit = {}, onPick: (Uri) -> Unit) =
        askAllFiles {
            browse(title, Mode.FILE, extensions, onCancel, other = { openFile(mime) { if (it != null) onPick(it) else onCancel() } }) { picked ->
                picked.uri?.let(onPick)
            }
        }

    /** A folder; [onPick] gets it as a DocumentFile (a tree from the system's picker, a path otherwise). */
    fun folder(title: String, onCancel: () -> Unit = {}, onPick: (DocumentFile) -> Unit) =
        askAllFiles {
            browse(title, Mode.FOLDER, emptySet(), onCancel, other = {
                openFolder { uri ->
                    if (uri == null) { onCancel(); return@openFolder }
                    runCatching {
                        context.contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION)
                    }
                    DocumentFile.fromTreeUri(context, uri)?.let(onPick)
                }
            }) { picked -> picked.doc?.let(onPick) }
        }

    /** Where to write [name]: a folder is picked and the file made in it; [onPick] gets the new file's Uri. */
    fun saveAs(title: String, name: String, mime: String = "application/octet-stream", onCancel: () -> Unit = {}, onPick: (Uri) -> Unit) =
        askAllFiles {
            browse(title, Mode.SAVE, emptySet(), onCancel, other = { createFile(name) { if (it != null) onPick(it) else onCancel() } }) { picked ->
                val dir = picked.doc ?: return@browse
                val made = picked.file?.let { f -> namesIn(f, name).first { !it.exists() }.let { runCatching { it.createNewFile() }; uriFor(it) } }
                    ?: runCatching { dir.createFile(mime, name)?.uri }.getOrNull()
                if (made != null) onPick(made) else onCancel()
            }
        }

    /** What was picked: a file's Uri, or a folder (as a path when there is one). */
    private class Picked(val uri: Uri?, val doc: DocumentFile?, val file: File?)

    private fun browse(title: String, mode: Mode, extensions: Set<String>, onCancel: () -> Unit, other: () -> Unit, onPick: (Picked) -> Unit) {
        val depth = controller.levels.size
        // Closing the browser's first list without a pick is a cancel; the lists closed for a pick are not.
        var answered = false
        val done = { picked: Picked ->
            answered = true
            controller.closeTo(depth)
            onPick(picked)
        }
        val roots = roots()
        val rootNodes = buildList<Ps2Node> {
            for (r in roots) add(dirNode("pick:${r.name}", r.name, r.entry, mode, extensions, done))
            add(Ps2Node.Action("pick:other", I18n.get("ps2.otherLocation")) {
                answered = true
                controller.closeTo(depth)
                other()
            })
        }
        controller.open(Ps2Node.Folder("pick", title, layout = Ps2Layout.ROWS, onClose = { if (!answered) onCancel() }) { rootNodes })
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
                    for (e in entries.filter { !it.isDir && (extensions.isEmpty() || extensions.any { suffix -> it.name.endsWith(".$suffix", ignoreCase = true) }) }) {
                        add(Ps2Node.Action("$key/${e.name}", e.name, sub = sizeText(e.size), art = Ps2Art.Doc) { done(Picked(e.uri, null, null)) })
                    }
                }
            }
        }

    /** A file by path as the content Uri the app's import code reads like a picked document. */
    // A file off the drives (none the browser lists) is handed over by its path instead.
    private fun uriFor(file: File): Uri =
        runCatching { FileProvider.getUriForFile(context, authority(context), file) }.getOrElse { Uri.fromFile(file) }

    /** A place to browse: a path the app can read, or a folder it was given through the system's picker. */
    private inner class Entry(val name: String, val isDir: Boolean, val size: Long, val file: File?, val tree: DocumentFile?) {
        val uri: Uri? get() = file?.let { uriFor(it) } ?: tree?.uri
        fun doc(): DocumentFile? = file?.let { DocumentFile.fromFile(it) } ?: tree

        /** Folders, then files, by name; hidden ones left out. */
        fun list(): List<Entry> {
            val file = file
            val tree = tree
            val kids = when {
                file != null -> runCatching { file.listFiles()?.toList() }.getOrNull().orEmpty()
                    .filter { !it.name.startsWith(".") }
                    .map { Entry(it.name, it.isDirectory, if (it.isFile) it.length() else 0L, it, null) }
                tree != null -> treeChildren(tree)
                else -> emptyList()
            }
            return kids.filter { it.isDir }.sortedBy { it.name.lowercase() } + kids.filter { !it.isDir }.sortedBy { it.name.lowercase() }
        }
    }

    /**
     * A picked folder's contents in one query, names, kinds and sizes together: asked one file at a
     * time (DocumentFile's way), a folder of 500 games made well over a thousand queries before it
     * showed. Hidden ones left out.
     */
    private fun treeChildren(tree: DocumentFile): List<Entry> = runCatching {
        val parent = tree.uri
        val id = if (DocumentsContract.isDocumentUri(context, parent)) DocumentsContract.getDocumentId(parent)
        else DocumentsContract.getTreeDocumentId(parent)
        val columns = arrayOf(
            DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE,
        )
        val out = ArrayList<Entry>()
        context.contentResolver.query(DocumentsContract.buildChildDocumentsUriUsingTree(parent, id), columns, null, null, null)?.use { c ->
            while (c.moveToNext()) {
                val childId = c.getString(0) ?: continue
                val name = c.getString(1) ?: continue
                if (name.startsWith(".")) continue
                val dir = c.getString(2) == DocumentsContract.Document.MIME_TYPE_DIR
                val size = if (c.isNull(3)) 0L else c.getLong(3)
                val child = DocumentFile.fromTreeUri(context, DocumentsContract.buildDocumentUriUsingTree(parent, childId))
                out += Entry(name, dir, size, null, child)
            }
        }
        out
    }.getOrDefault(emptyList())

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

    companion object {
        /** The places in [dir] for a file called [name], in the order they are tried: its own name, then "name (2)" and on. */
        internal fun namesIn(dir: File, name: String): Sequence<File> {
            val base = name.substringBeforeLast('.', name)
            val ext = name.substringAfterLast('.', "").let { if (it.isEmpty()) "" else ".$it" }
            return sequenceOf(File(dir, name)) + generateSequence(2) { it + 1 }.map { File(dir, "$base ($it)$ext") }
        }

        private fun authority(context: Context) = context.packageName + ".ps2files"

        /** The path of a file this browser handed over, for what is better opened by path (a game); else null. */
        fun pathOf(context: Context, uri: Uri): String? = when {
            uri.scheme == "file" -> uri.path
            // Served as /storage/... its path is its own; "/root" was the whole-filesystem form before.
            uri.authority == authority(context) -> uri.path?.let { if (it.startsWith("/root/")) it.removePrefix("/root") else it }
            else -> null
        }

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

/**
 * The system's pickers for a settings tab composed out of sight while PS2 Mode is up: OpenDocument,
 * OpenMultipleDocuments, OpenDocumentTree and CreateDocument open PS2 Mode's own browser, and its
 * answer goes back to the tab as the system's would (nothing picked: null, as when the system's
 * picker is backed out of). Any other request goes to the activity as it always does.
 */
internal class Ps2ResultRegistry(
    private val real: androidx.activity.result.ActivityResultRegistry,
    private val picker: Ps2Picker,
) : androidx.activity.result.ActivityResultRegistry() {
    private var next = 0

    @Suppress("UNCHECKED_CAST")
    override fun <I, O> onLaunch(
        requestCode: Int,
        contract: androidx.activity.result.contract.ActivityResultContract<I, O>,
        input: I,
        options: androidx.core.app.ActivityOptionsCompat?,
    ) {
        val title = I18n.get("setup.button.choose")
        when (contract) {
            is ActivityResultContracts.OpenDocument ->
                picker.file(title, extensionsFor(input as Array<String>), input, onCancel = { dispatchResult(requestCode, null) }) { dispatchResult(requestCode, it) }
            is ActivityResultContracts.OpenMultipleDocuments ->
                picker.file(title, extensionsFor(input as Array<String>), input, onCancel = { dispatchResult(requestCode, emptyList<Uri>()) }) { dispatchResult(requestCode, listOf(it)) }
            is ActivityResultContracts.GetContent ->
                picker.file(title, extensionsFor(arrayOf(input as String)), arrayOf(input), onCancel = { dispatchResult(requestCode, null) }) { dispatchResult(requestCode, it) }
            is ActivityResultContracts.OpenDocumentTree ->
                picker.folder(title, onCancel = { dispatchResult(requestCode, null) }) { dispatchResult(requestCode, it.uri) }
            is ActivityResultContracts.CreateDocument ->
                picker.saveAs(title, input as String, onCancel = { dispatchResult(requestCode, null) }) { dispatchResult(requestCode, it) }
            else -> {
                // Not a file request: the activity launches it, and its answer comes back here.
                val key = "ps2.forward.${next++}"
                val held = arrayOf<androidx.activity.result.ActivityResultLauncher<*>?>(null)
                val launcher = real.register(key, contract) { result ->
                    dispatchResult(requestCode, result)
                    held[0]?.unregister()
                }
                held[0] = launcher
                launcher.launch(input, options)
            }
        }
    }

    private companion object {
        /** File name endings for the MIME types a picker was asked for; empty for "any file". */
        fun extensionsFor(mime: Array<String>): Set<String> {
            if (mime.isEmpty() || mime.any { it == "*/*" || it == "application/octet-stream" }) return emptySet()
            val out = HashSet<String>()
            for (m in mime) {
                when {
                    m.startsWith("image/") -> out += setOf("png", "jpg", "jpeg", "webp", "gif", "bmp")
                    m.startsWith("audio/") -> out += setOf("wav", "ogg", "mp3", "flac", "m4a", "aac", "opus")
                    m.startsWith("video/") -> out += setOf("mp4", "mkv", "webm", "3gp")
                    m == "application/zip" -> out += "zip"
                    m == "application/json" -> out += "json"
                    m.startsWith("text/") -> out += setOf("txt", "pnach", "cfg", "ini", "glsl", "slang", "slangp")
                    else -> android.webkit.MimeTypeMap.getSingleton().getExtensionFromMimeType(m)?.let { out += it }
                }
            }
            return out
        }
    }
}

/**
 * [content] with the system's file pickers it launches answered by PS2 Mode's browser
 * ([Ps2ResultRegistry]): for settings tabs composed out of sight.
 */
@Composable
internal fun Ps2PickersFor(content: @Composable () -> Unit) {
    val owner = androidx.activity.compose.LocalActivityResultRegistryOwner.current
    val picker = rememberPs2Picker()
    if (owner == null) {
        content()
        return
    }
    val registry = remember(owner, picker) { Ps2ResultRegistry(owner.activityResultRegistry, picker) }
    val wrapped = remember(registry) {
        object : androidx.activity.result.ActivityResultRegistryOwner {
            override val activityResultRegistry: androidx.activity.result.ActivityResultRegistry get() = registry
        }
    }
    androidx.compose.runtime.CompositionLocalProvider(androidx.activity.compose.LocalActivityResultRegistryOwner provides wrapped) {
        content()
    }
}
