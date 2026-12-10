package com.armsx2.ui.common

import android.content.Context
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Column
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.MutableIntState
import androidx.compose.runtime.MutableState
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.ui.platform.LocalContext
import com.armsx2.OverlayRepo
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.ui.ps2.LocalPs2Collector
import com.armsx2.ui.ps2.Ps2Collected
import com.armsx2.ui.ps2.Ps2Collector
import com.armsx2.ui.ps2.Ps2Node
import com.armsx2.ui.ps2.Ps2Notices
import com.armsx2.ui.ps2.rememberPs2Picker
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * Getting RetroArch overlays: libretro's catalog, importing files, importing a folder. One copy of
 * it for every place an overlay can be picked (Settings > Renderer, the quick menu's Graphics page,
 * and PS2 Mode's lists built from those two), so trying a bezel over a running game never means
 * leaving it for All Settings first (#1146).
 *
 * [refresh] changes whenever a pack arrives, wherever it came from, for the lists of what is
 * imported to key on, and [status] says how the last import or download went (empty when there
 * is nothing to say).
 */
class OverlayGet internal constructor(
    private val context: Context,
    private val scope: CoroutineScope,
    private val pickFiles: () -> Unit,
    private val pickFolder: () -> Unit,
    val status: MutableState<String>,
    /** libretro's overlays, once fetched; null until then. */
    val catalog: MutableState<List<OverlayRepo.CatalogEntry>?>,
    val fetching: MutableState<Boolean>,
) {
    val refresh: MutableIntState get() = OverlayRepo.revision

    /** What is imported now. */
    fun entries(): List<OverlayRepo.Entry> = OverlayRepo.list(context)

    /**
     * Files: a .zip, an image, or a .cfg picked together with its images (one pick can't reach a
     * lone .cfg's siblings, which is why that has to be done in one go). PS2 Mode's own picker
     * takes one file, so there it is a .zip or an image.
     */
    fun importFiles() = pickFiles()

    /** A folder: the way that always works for a .cfg, since its artwork comes along with it. */
    fun importFolder() = pickFolder()

    /** Fetches libretro's list once; later calls keep what was fetched. */
    fun browse() {
        if (fetching.value || !catalog.value.isNullOrEmpty()) return
        fetching.value = true
        scope.launch {
            val list = withContext(Dispatchers.IO) { OverlayRepo.fetchCatalog() }
            catalog.value = list
            fetching.value = false
            if (list.isEmpty()) status.value = I18n.get("renderer.overlayArt.browseFailed")
        }
    }

    /** Downloads one pack from the catalog. */
    fun download(entry: OverlayRepo.CatalogEntry) {
        scope.launch {
            status.value = I18n.get("renderer.overlayArt.downloading").format(entry.name)
            val n = withContext(Dispatchers.IO) { OverlayRepo.downloadFromCatalog(context, entry) }
            OverlayRepo.changed()
            status.value = if (n > 0) I18n.get("renderer.overlayArt.downloaded").format(entry.name)
            else I18n.get("renderer.overlayArt.importFailed")
        }
    }
}

@Composable
fun rememberOverlayGet(): OverlayGet {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val status = remember { mutableStateOf("") }
    val catalog = remember { mutableStateOf<List<OverlayRepo.CatalogEntry>?>(null) }
    val fetching = remember { mutableStateOf(false) }
    // The files picked, by whichever picker picked them.
    fun filesPicked(uris: List<Uri>) {
        var total = 0
        var sawCfg = false
        var sawImage = false
        uris.forEach { uri ->
            val name = runCatching {
                context.contentResolver.query(uri, null, null, null, null)?.use { c ->
                    val i = c.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME)
                    if (i >= 0 && c.moveToFirst()) c.getString(i) else null
                }
            }.getOrNull()
            if (name?.endsWith(".cfg", true) == true) sawCfg = true
            if (name?.substringAfterLast('.', "")?.lowercase() in setOf("png", "jpg", "jpeg", "webp")) sawImage = true
            total += OverlayRepo.importFrom(context, uri, name)
        }
        OverlayRepo.changed()
        status.value = when {
            total <= 0 -> I18n.get("renderer.overlayArt.importFailed")
            // A cfg with no artwork alongside it still can't resolve: say so rather than leave the
            // list looking unchanged.
            sawCfg && !sawImage -> I18n.get("renderer.overlayArt.importCfgAlone")
            else -> I18n.get("renderer.overlayArt.imported").format(total)
        }
    }
    fun folderPicked(n: Int) {
        OverlayRepo.changed()
        status.value = if (n > 0) I18n.get("renderer.overlayArt.imported").format(n)
        else I18n.get("renderer.overlayArt.importFailed")
    }
    // MULTI-select, so a .cfg CAN be imported as a file: pick the cfg and its image(s) together.
    val files = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (!uris.isNullOrEmpty()) filesPicked(uris)
    }
    val folder = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri != null) folderPicked(OverlayRepo.importTree(context, uri))
    }
    // PS2 Mode browses for them in its own lists, as for every file it asks for.
    val ps2Picker = if (LocalPs2Collector.current != null) rememberPs2Picker() else null
    val pickFiles: () -> Unit = {
        if (ps2Picker != null) {
            ps2Picker.file(I18n.get("renderer.overlayArt.importOne"), setOf("zip", "png", "jpg", "jpeg", "webp")) { filesPicked(listOf(it)) }
        } else {
            files.launch(arrayOf("application/zip", "image/*", "*/*"))
        }
    }
    val pickFolder: () -> Unit = {
        if (ps2Picker != null) {
            ps2Picker.folder(I18n.get("renderer.overlayArt.importFolder")) { folderPicked(OverlayRepo.importFolder(context, it)) }
        } else {
            folder.launch(null)
        }
    }
    return remember(context, scope, files, folder, ps2Picker) {
        OverlayGet(context, scope, pickFiles, pickFolder, status, catalog, fetching)
    }
}

/**
 * The ways to get an overlay as PS2 Mode items, for its Graphics lists: libretro's list as a list
 * of its own (Cross downloads one), then the file and folder imports. How an import or download
 * went is said in PS2 Mode's own notices.
 */
@Composable
fun Ps2OverlayGetItems(get: OverlayGet, c: Ps2Collector) {
    val browseTitle = str("renderer.overlayArt.browse")
    val loading = str("renderer.overlayArt.browsing")
    val failed = str("renderer.overlayArt.browseFailed")
    LaunchedEffect(get.status.value) {
        val m = get.status.value
        if (m.isEmpty()) return@LaunchedEffect
        Ps2Notices.show(m)
        get.status.value = ""
    }
    Column {
        Ps2Collected(
            c,
            Ps2Node.Folder(
                "overlay.browse", browseTitle, live = true,
                host = { LaunchedEffect(Unit) { get.browse() } },
            ) {
                val list = get.catalog.value
                when {
                    list == null || get.fetching.value -> listOf(Ps2Node.Action("overlay.browse.loading", loading) {})
                    list.isEmpty() -> listOf(Ps2Node.Action("overlay.browse.failed", failed) { get.browse() })
                    else -> list.map { e -> Ps2Node.Action("overlay.dl.${e.path}", e.name) { get.download(e) } }
                }
            },
        )
        Ps2Collected(c, Ps2Node.Action("overlay.importFiles", str("renderer.overlayArt.importOne")) { get.importFiles() })
        Ps2Collected(c, Ps2Node.Action("overlay.importFolder", str("renderer.overlayArt.importFolder")) { get.importFolder() })
    }
}
