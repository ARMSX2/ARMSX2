// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.content.Context
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import com.armsx2.CustomCovers
import com.armsx2.GameInfo
import com.armsx2.ui.common.PadModal
import com.armsx2.ui.home.LibraryKeyboard
import com.armsx2.ui.settings.PickerButton
import kotlinx.coroutines.*
import org.jetbrains.skia.Codec
import org.jetbrains.skia.Data
import org.jetbrains.skia.EncodedImageFormat
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URI
import java.net.URLEncoder
import java.nio.file.Files

private val token = Regex("""\$?\{(serial|title|filetitle)}""")

internal fun validTemplate(text: String): Boolean = runCatching {
    val uri = URI(token.replace(text, "value"))
    token.containsMatchIn(text) && uri.scheme in listOf("http", "https") && !uri.host.isNullOrBlank() &&
        uri.rawUserInfo == null && !token.containsMatchIn(text.substringAfter("://").substringBefore('/'))
}.getOrDefault(false)

internal fun coverAddress(template: String, game: GameInfo): String = token.replace(template) {
    val value = when (it.groupValues[1]) {
        "title" -> game.title
        "filetitle" -> game.uri.lastPathSegment.orEmpty().substringBeforeLast('.')
        else -> game.serial.orEmpty()
    }
    URLEncoder.encode(value, Charsets.UTF_8).replace("+", "%20")
}

private const val MAX_BYTES = 12 * 1024 * 1024

private fun fetch(url: String): Pair<String, ByteArray>? {
    val connection = URI(url).toURL().openConnection() as HttpURLConnection
    val bytes = try {
        connection.connectTimeout = 6000
        connection.readTimeout = 10000
        if (connection.responseCode != 200 || connection.contentLengthLong > MAX_BYTES) return null
        connection.inputStream.use { it.readNBytes(MAX_BYTES + 1) }
    } finally {
        connection.disconnect()
    }
    if (bytes.isEmpty() || bytes.size > MAX_BYTES) return null
    // Some hosts return a successful HTML page or an incomplete image for a miss.
    return Data.makeFromBytes(bytes).use { data ->
        Codec.makeFromData(data).use { codec ->
            if (codec.width.toLong() * codec.height > 16_777_216L) return null
            val extension = when (codec.encodedImageFormat) {
                EncodedImageFormat.JPEG -> "jpg"
                EncodedImageFormat.PNG -> "png"
                EncodedImageFormat.WEBP -> "webp"
                else -> return null
            }
            codec.readPixels().use { extension to bytes }
        }
    }
}

internal suspend fun downloadCovers(context: Context, games: List<GameInfo>, templates: List<String>, byTitle: Boolean,
    report: (String) -> Unit): String = withContext(Dispatchers.IO) {
    val root = CustomCovers.coversRoot(context)
    Files.createDirectories(root.toPath())
    val covers = CustomCovers.loadAll(context).toMutableMap()
    var saved = 0
    var missing = 0
    for ((index, game) in games.withIndex()) {
        ensureActive()
        if (CustomCovers.matchIn(covers, game, true) != null) continue
        val name = CustomCovers.linuxCoverStem(game.serial?.takeIf { !byTitle && it.isNotBlank() } ?: game.title)
        withContext(Dispatchers.Main) { report("${index + 1} / ${games.size}   ${game.title}") }
        val result = templates.firstNotNullOfOrNull {
            ensureActive()
            try { fetch(coverAddress(it, game)) }
            catch (_: IOException) { null }
            catch (_: IllegalArgumentException) { null }
            catch (_: IllegalStateException) { null }
        }
        if (result == null) {
            missing++
            continue
        }
        ensureActive()
        val target = File(root, "$name.${result.first}")
        val pending = File.createTempFile(".cover", ".tmp", root)
        try {
            pending.writeBytes(result.second)
            ensureActive()
            Files.move(pending.toPath(), target.toPath())
            covers[name.lowercase()] = target
            saved++
        } finally {
            pending.delete()
        }
    }
    "Downloaded $saved   •   Unavailable $missing   •   Already covered ${games.size - missing - saved}"
}

@Composable
internal fun CoverDownloader(games: List<GameInfo>, close: () -> Unit) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val templates = remember { mutableStateListOf<String>() }
    var byTitle by remember { mutableStateOf(false) }
    var job by remember { mutableStateOf<Job?>(null) }
    var status by remember { mutableStateOf("") }
    fun dismiss() {
        if (job == null) close() else {
            status = "Stopping…"
            job?.cancel()
        }
    }
    fun edit(index: Int) {
        LibraryKeyboard.open(templates.getOrNull(index).orEmpty(), punctuation = true,
            placeholder = "https://example.org/{serial}.jpg", onDone = { raw ->
                val lines = raw.lineSequence().map { it.trim() }.filter { it.isNotEmpty() }.toList()
                status = ""
                if (index in templates.indices) templates.removeAt(index)
                templates.addAll(index, lines)
            })
    }
    // The editor and progress view share no rows. Give each its own focus layer.
    val running = job != null
    PadModal(if (running) "cover-progress" else "cover-downloader", onDismiss = ::dismiss,
        initialFocusId = if (running) "covers.stop" else "covers.add") {
        Surface(Modifier.padding(24.dp).widthIn(max = 600.dp), shape = RoundedCornerShape(20.dp)) {
            Column(Modifier.verticalScroll(rememberScrollState()).padding(20.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("Download Covers", style = MaterialTheme.typography.titleLarge)
                if (status.isNotEmpty()) Text(status)
                if (running) {
                    PickerButton("Stop", "covers.stop", ::dismiss)
                } else {
                    Text("Try each address in order for missing covers. Clear an address to remove it.\nPlaceholders include \${serial}, \${title} and \${filetitle}.")
                    templates.forEachIndexed { index, text ->
                        PickerButton(text, "covers.$index") { edit(index) }
                    }
                    PickerButton("Add address", "covers.add") { edit(templates.size) }
                    PickerButton(if (byTitle) "Name files by title" else "Name files by serial", "covers.name") { byTitle = !byTitle }
                    if (templates.any { !validTemplate(it) }) {
                        Text("Each address needs HTTP or HTTPS and at least one placeholder.", color = MaterialTheme.colorScheme.error)
                    } else if (templates.isNotEmpty()) {
                        PickerButton("Download", "covers.start") {
                            val sources = templates.toList()
                            job = scope.launch {
                                try {
                                    status = downloadCovers(context, games, sources, byTitle) { status = it }
                                } catch (_: CancellationException) {
                                    status = "Stopped"
                                } catch (_: IOException) {
                                    status = "Could not save artwork. Check the covers folder."
                                } finally {
                                    CustomCovers.version.value++
                                    job = null
                                }
                            }
                        }
                    }
                    PickerButton("Back", "covers.back", ::dismiss)
                }
            }
        }
    }
}
