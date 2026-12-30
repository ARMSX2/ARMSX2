// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.app.Activity
import android.content.ContentResolver
import android.content.Intent
import android.net.Uri
import androidx.activity.result.ActivityResult
import androidx.activity.result.ActivityResultRegistry
import androidx.activity.result.ActivityResultRegistryOwner
import androidx.activity.result.contract.ActivityResultContract
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.armsx2.i18n.str
import com.armsx2.ui.common.PadModal
import com.armsx2.ui.settings.controllerFocusable
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.nio.file.Files
import java.nio.file.LinkOption

/** Stands in for Android's file picker: a list of folders and files in a panel of the app, worked like its other panels. */
object FilePicker : ActivityResultRegistry(), ActivityResultRegistryOwner {
    override val activityResultRegistry get() = this

    private enum class Want { FILE, FOLDER, NEW_FILE }
    /** One question to the player. [done] gets the file or folder, or null when he gave up. */
    private class Request(val want: Want, val types: List<String>, val name: String, val done: (File?) -> Unit)

    private val request = mutableStateOf<Request?>(null)
    /** The folders gone through, the one shown last. Empty: the list of places to start from. */
    private val path = mutableStateOf<List<File>>(emptyList())
    /** Where the last pick was made, first among the places. */
    private var last: File? = null

    override fun <I, O> onLaunch(requestCode: Int, contract: ActivityResultContract<I, O>, input: I, options: androidx.core.app.ActivityOptionsCompat?) {
        fun ask(want: Want, types: Array<*>? = null, name: String = "", answer: (File?) -> Any?) {
            path.value = emptyList()
            request.value = Request(want, types.orEmpty().filterIsInstance<String>(), name) { f ->
                request.value = null
                if (f != null) last = if (want == Want.FOLDER) f else f.parentFile
                dispatchResult(requestCode, answer(f))
            }
        }
        val uri = { f: File? -> f?.let(Uri::fromFile) }
        when (contract) {
            is ActivityResultContracts.OpenDocument -> ask(Want.FILE, input as? Array<*>, answer = uri)
            is ActivityResultContracts.GetContent -> ask(Want.FILE, arrayOf(input.toString()), answer = uri)
            is ActivityResultContracts.OpenMultipleDocuments -> ask(Want.FILE, input as? Array<*>) { listOfNotNull(uri(it)) }
            is ActivityResultContracts.OpenDocumentTree -> ask(Want.FOLDER, answer = uri)
            is ActivityResultContracts.CreateDocument -> ask(Want.NEW_FILE, name = input as? String ?: "file") {
                it?.let(ContentResolver::newDocument)
            }
            is ActivityResultContracts.RequestPermission -> dispatchResult(requestCode, true)
            is ActivityResultContracts.RequestMultiplePermissions -> dispatchResult(requestCode, (input as Array<*>).associate { it.toString() to true })
            is ActivityResultContracts.StartActivityForResult -> if ((input as Intent).action in listOf(Intent.ACTION_OPEN_DOCUMENT, Intent.ACTION_GET_CONTENT))
                ask(Want.FILE) { f -> if (f == null) ActivityResult(Activity.RESULT_CANCELED, null) else ActivityResult(Activity.RESULT_OK, Intent().setData(uri(f))) }
            else dispatchResult(requestCode, ActivityResult(Activity.RESULT_CANCELED, null))
            else -> dispatchResult(requestCode, null)
        }
    }

    /** Where games are kept on handheld systems, the player's folder, and every drive mounted for him. */
    internal fun places(): List<File> {
        val home = File(System.getProperty("user.home", "/"))
        val fixed = listOfNotNull(last, File("/storage/roms"), File("/userdata/roms"), File("/roms"), File("/roms2"), home, File(home, "Downloads"))
        val mounted = runCatching { File("/proc/mounts").readLines() }.getOrDefault(emptyList()).map { it.split(' ')[1].replace("\\040", " ") }
            .filter { m -> listOf("/run/media/", "/media/", "/mnt/", "/var/media/", "/storage/").any { m.startsWith(it) } }.map(::File)
        return (fixed + mounted + File("/")).distinct().filter { it.isDirectory && it.canRead() }
    }

    private fun fits(f: File, types: List<String>): Boolean {
        if (types.isEmpty() || "*/*" in types || "application/octet-stream" in types) return true
        val ext = f.extension.lowercase()
        val type = when (ext) { "png", "jpg", "jpeg", "webp", "gif", "bmp" -> "image/$ext"; "zip" -> "application/zip"; "json" -> "application/json"; "mp3", "ogg", "wav", "m4a", "flac" -> "audio/$ext"; else -> return true }
        return types.any { it == type || it.endsWith("/*") && type.startsWith(it.dropLast(1)) || it == "image/jpeg" && ext == "jpg" }
    }

    private fun availableFile(dir: File, name: String): File {
        val leaf = File(name).name.ifBlank { "file" }
        val dot = leaf.lastIndexOf('.').takeIf { it > 0 } ?: leaf.length
        val base = leaf.take(dot)
        val suffix = leaf.drop(dot)
        var file = File(dir, leaf)
        var number = 1
        while (Files.exists(file.toPath(), LinkOption.NOFOLLOW_LINKS)) {
            file = File(dir, "$base (${number++})$suffix")
        }
        return file
    }

    private const val STEP = 300

    @Composable
    fun Panel() {
        val r = request.value ?: return
        val dir = path.value.lastOrNull()
        fun back() { if (path.value.isEmpty()) r.done(null) else path.value = path.value.dropLast(1) }
        // A panel of its own for each folder, so the selection starts at its first line.
        key(dir) {
            val layer = "files:${dir?.path.orEmpty()}"
            val scroll = rememberScrollState()
            var limit by remember { mutableIntStateOf(STEP) }
            val entries by produceState<List<File>?>(null, dir) {
                value = withContext(Dispatchers.IO) {
                    dir?.listFiles().orEmpty().filter { !it.name.startsWith(".") && (it.isDirectory || fits(it, r.types)) }
                        .sortedWith(compareBy({ !it.isDirectory }, { it.name.lowercase() }))
                }
            }
            PadModal(key = layer, onDismiss = ::back, scrollState = scroll) {
                Surface(
                    Modifier.padding(24.dp).widthIn(max = 640.dp), RoundedCornerShape(20.dp), MaterialTheme.colorScheme.surface,
                    border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
                ) {
                    Column(Modifier.padding(16.dp)) {
                        Text(str(if (r.want == Want.FOLDER) "setup.button.selectFolder" else "swapDisc.browse"), style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.SemiBold)
                        Text(dir?.path.orEmpty(), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.StartEllipsis)
                        Spacer(Modifier.height(8.dp))
                        Column(Modifier.heightIn(max = 400.dp).verticalScroll(scroll)) {
                            if (dir == null) places().forEachIndexed { i, f -> Line("$layer/$i", "📁", f.path) { path.value += f } }
                            else {
                                if (r.want == Want.FOLDER) Line("$layer/this", "✓", str("setup.button.selectFolder") + ": " + dir.name) { r.done(dir) }
                                if (r.want == Want.NEW_FILE) {
                                    val target = remember(r, dir) { availableFile(dir, r.name) }
                                    Line("$layer/this", "✓", str("action.save") + ": " + target.name) { r.done(target) }
                                }
                                if (dir.parentFile != null) Line("$layer/up", "↑", str("renderer.shaderChain.folder.up")) { path.value += dir.parentFile }
                                val all = entries.orEmpty()
                                all.take(limit).forEachIndexed { i, f ->
                                    // For a folder or a new file the files are there to recognise the place by, not to pick.
                                    Line("$layer/$i", if (f.isDirectory) "📁" else "📄", f.name) { if (f.isDirectory) path.value += f else if (r.want == Want.FILE) r.done(f) }
                                }
                                if (all.size > limit) Line("$layer/more$limit", "⋮", "+${all.size - limit}") { limit += STEP }
                            }
                            Line("$layer/cancel", "✕", str("action.cancel")) { r.done(null) }
                        }
                    }
                }
            }
        }
    }

    @Composable
    private fun Line(id: String, glyph: String, text: String, onClick: () -> Unit) = Row(
        Modifier.fillMaxWidth().padding(vertical = 2.dp).controllerFocusable(id, RoundedCornerShape(12.dp), onConfirm = onClick).clickable(onClick = onClick).padding(horizontal = 12.dp, vertical = 10.dp),
    ) {
        Text(glyph, Modifier.width(32.dp))
        Text(text, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}
