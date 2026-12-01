package com.armsx2.ui.ps2

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import com.armsx2.memcard.OnlineIcons
import com.armsx2.memcard.Ps2Icon
import com.armsx2.memcard.Ps2IconRenderer
import com.armsx2.memcard.Ps2IconSys
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.memcard.MemcardCovers
import com.armsx2.ui.home.MuseumBookmark
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/**
 * The Icon Museum as the Browser's room: every save icon the cards, the discs and Online Icons have,
 * each turning when chosen, the bookmarked one first; Cross shows one large with where it came
 * from, and Triangle bookmarks it or shuffles the room. The same icons the regular Museum shows.
 */
@Composable
internal fun ps2MuseumNode(titles: () -> Map<String, String>): Ps2Node.Folder {
    val context = LocalContext.current
    val icons by produceState<List<MemcardCovers.ShowIcon>?>(null) {
        MuseumBookmark.load()
        value = withContext(Dispatchers.IO) { runCatching { MemcardCovers.viewerIcons(context, titles()) }.getOrDefault(emptyList()) }
    }
    var shuffled by remember { mutableStateOf<List<MemcardCovers.ShowIcon>?>(null) }
    val title = str("games.overflow.iconViewer")
    val loading = str("memcard.viewer.loading")
    val empty = str("memcard.viewer.empty")
    val fromDisc = str("memcard.viewer.fromDisc")
    val online = str("memcard.viewer.online")
    val onlineBy = str("memcard.viewer.onlineBy")
    val bookmark = str("memcard.viewer.bookmark")
    val bookmarked = str("memcard.viewer.bookmarked")
    val shuffle = str("memcard.viewer.shuffle")

    fun origin(ref: MemcardCovers.ShowIcon): String = when (val o = ref.origin) {
        is MemcardCovers.FromCard -> o.card
        MemcardCovers.FromDisc -> fromDisc
        is MemcardCovers.FromOnline -> listOfNotNull(o.label.ifBlank { null }, if (o.contributors.isBlank()) online else onlineBy.replace("%s", o.contributors)).joinToString("  ")
    }

    fun iconNode(ref: MemcardCovers.ShowIcon): Ps2Node.Folder {
        val art = Ps2Art.Icon("museum:${ref.key}") { ref.load() }
        return Ps2Node.Folder(
            "museum:${ref.key}", ref.title, sub = origin(ref), art = art, layout = Ps2Layout.DETAIL, live = true,
            options = listOf(Ps2Option(bookmark) { MuseumBookmark.toggle(ref.key) }),
        ) {
            listOf(
                Ps2Node.Action("museum.bookmark", if (MuseumBookmark.key.value == ref.key) bookmarked else bookmark) { MuseumBookmark.toggle(ref.key) },
            )
        }
    }

    return Ps2Node.Folder(
        "museum", title, layout = Ps2Layout.GRID, live = true,
        tools = listOf(Ps2Option(shuffle) {
            val all = icons.orEmpty()
            shuffled = if (shuffled == null) all.shuffled() else null
        }),
    ) {
        val all = icons
        when {
            all == null -> listOf(Ps2Node.Line("museum.loading", loading, Ps2LineStyle.DIM))
            all.isEmpty() -> listOf(Ps2Node.Line("museum.empty", empty, Ps2LineStyle.DIM))
            else -> {
                val order = shuffled ?: all.sortedByDescending { it.key == MuseumBookmark.key.value }
                order.map { iconNode(it) }
            }
        }
    }
}

/**
 * Online Icons (PS2IODB) as the Browser's room: Popular Today, All, My games or Downloaded, each
 * icon turning when chosen; Cross on one gets it or takes it off the device, Triangle searches,
 * switches what is shown, or gets them all, the console's bar showing while it downloads. The same
 * OnlineIcons store and download queue as the regular browser.
 */
@Composable
internal fun ps2OnlineIconsNode(controller: Ps2Controller, librarySerials: () -> Collection<String>): Ps2Node.Folder {
    val generation = OnlineIcons.generation.intValue
    val status = OnlineIcons.status.value
    var synced by remember { mutableStateOf<Boolean?>(null) }
    var filter by remember { mutableIntStateOf(1) }
    var query by remember { mutableStateOf("") }
    LaunchedEffect(Unit) {
        synced = OnlineIcons.syncLists()
        OnlineIcons.refreshPopular()
    }
    // The catalog, the icons in and the library's own, read off the main thread once each time they
    // change: the list below is built again on every tick of a download's progress.
    val known by androidx.compose.runtime.produceState<IconLists?>(null, generation, synced) {
        value = withContext(Dispatchers.IO) {
            IconLists(OnlineIcons.catalog(), OnlineIcons.installedHashes(), librarySerials().mapNotNullTo(HashSet()) { OnlineIcons.hashFor(it) })
        }
    }
    // A download shows the console's bar; Circle cancels.
    LaunchedEffect(status is OnlineIcons.Status.Working) {
        if (status !is OnlineIcons.Status.Working) return@LaunchedEffect
        val p = controller.startProgress(I18n.get("onlineicons.title")) { OnlineIcons.cancel() }
        try {
            androidx.compose.runtime.snapshotFlow { OnlineIcons.status.value }.collect { st ->
                if (st !is OnlineIcons.Status.Working) throw kotlinx.coroutines.CancellationException()
                p.fraction = if (st.total > 0) st.done.toFloat() / st.total else -1f
                p.detail = if (st.bytes) I18n.get("onlineicons.progress").replace("%1\$s", Ps2Picker.sizeText(st.done)).replace("%2\$s", Ps2Picker.sizeText(st.total))
                else I18n.get("onlineicons.progressIcons").replace("%1\$s", String.format(java.util.Locale.US, "%,d", st.done)).replace("%2\$s", String.format(java.util.Locale.US, "%,d", st.total))
            }
        } finally {
            controller.finish(p)
        }
    }
    // A download that fails while PS2 Mode is up says so, once: the failure is kept app-wide, and
    // without this it was told again every time PS2 Mode set its lists up.
    var downloading by remember { mutableStateOf(false) }
    LaunchedEffect(status) {
        when (status) {
            is OnlineIcons.Status.Working -> downloading = true
            is OnlineIcons.Status.Failed -> if (downloading) {
                downloading = false
                controller.tell(I18n.get("onlineicons.failed").replace("%s", status.why))
            }
            else -> downloading = false
        }
    }
    val title = str("onlineicons.title")
    val filters = listOf(str("onlineicons.popular"), str("onlineicons.all"), str("onlineicons.myGames"), str("onlineicons.installed"))
    val searchHint = str("onlineicons.search")
    val downloadAll = str("onlineicons.downloadAll")
    val getMine = str("onlineicons.getMine")
    val removeAll = str("onlineicons.removeAll")
    val loading = str("onlineicons.loading")
    val offline = str("onlineicons.offline")
    val none = str("onlineicons.none")
    val by = str("onlineicons.by")
    val get = str("textures.online.get")
    val remove = str("action.delete")

    fun entryNode(e: OnlineIcons.Entry): Ps2Node.Folder {
        val art = Ps2Art.Icon("online:${e.hash}") {
            val bytes = OnlineIcons.preview(e.hash) ?: return@Icon null
            withContext(Dispatchers.Default) {
                val sys = Ps2IconSys.parse(bytes) ?: return@withContext null
                val icon = Ps2Icon.parse(bytes.copyOfRange(Ps2IconSys.SIZE, bytes.size)) ?: return@withContext null
                val options = Ps2IconRenderer.Options(background = false, fill = 0.9f)
                MemcardCovers.Loaded(icon, sys, Ps2IconRenderer.choosePose(icon, sys, options))
            }
        }
        val sub = listOfNotNull(e.label.ifBlank { null }, e.contributors.takeIf { it.isNotBlank() }?.let { by.replace("%s", it) }).joinToString("  ")
        return Ps2Node.Folder("online:${e.hash}", e.title, sub = sub.ifBlank { null }, art = art, layout = Ps2Layout.DETAIL, live = true) {
            val have = e.hash in (known?.installed ?: OnlineIcons.installedHashes())
            listOf(
                if (have) Ps2Node.Action("online.remove", remove) { OnlineIcons.uninstall(e.hash) }
                else Ps2Node.Action("online.get", get) { OnlineIcons.install(listOf(e.hash)) },
            )
        }
    }

    return Ps2Node.Folder(
        "onlineicons", title, layout = Ps2Layout.GRID, live = true,
        tools = buildList {
            filters.forEachIndexed { i, f -> add(Ps2Option(f) { filter = i }) }
            add(Ps2Option(searchHint) { controller.type(searchHint, query) { query = it.trim() } })
            add(Ps2Option(downloadAll) { OnlineIcons.installAll() })
            add(Ps2Option(getMine.replace(" (%s)", "")) {
                val mine = librarySerials().mapNotNullTo(HashSet()) { OnlineIcons.hashFor(it) }
                val missing = mine - OnlineIcons.installedHashes()
                if (missing.isNotEmpty()) OnlineIcons.install(missing)
            })
            add(Ps2Option(removeAll) { controller.ask(removeAll, yes = removeAll) { OnlineIcons.uninstallAll() } })
        },
    ) {
        val read = known
        val catalog = read?.catalog.orEmpty()
        val installed = read?.installed.orEmpty()
        val mine = read?.mine.orEmpty()
        val bySerial = OnlineIcons.hashFor(query.trim().uppercase().replace('_', '-').replace(".", ""))
        val q = query.trim().lowercase()
        val matches = { e: OnlineIcons.Entry ->
            q.isEmpty() || e.hash == bySerial || e.title.lowercase().contains(q) || e.label.lowercase().contains(q) || e.contributors.lowercase().contains(q)
        }
        val shown = if (filter == 0) {
            val byHash = catalog.groupBy { it.hash }
            OnlineIcons.popular.value.orEmpty().mapNotNull { byHash[it]?.first() }.filter(matches)
        } else {
            catalog.filter { e -> (filter == 1 || (filter == 2 && e.hash in mine) || (filter == 3 && e.hash in installed)) && matches(e) }
        }
        when {
            known == null || (synced == null && catalog.isEmpty()) -> listOf(Ps2Node.Line("online.loading", loading, Ps2LineStyle.DIM))
            catalog.isEmpty() -> listOf(Ps2Node.Line("online.offline", offline, Ps2LineStyle.DIM))
            shown.isEmpty() -> listOf(Ps2Node.Line("online.none", none, Ps2LineStyle.DIM))
            else -> shown.map { entryNode(it) }
        }
    }
}

/** What memory card covers are, as a page. */
internal fun ps2CoversInfoNode(): Ps2Node.Folder = Ps2Node.Folder("coversinfo", I18n.get("memcard.info.title"), layout = Ps2Layout.TEXT) {
    ps2Paragraphs("coversinfo", I18n.get("memcard.info.body"))
}

/**
 * The BIOS's own 3D icons (ICOIMAGE): the memory cards (ICOBPS2M, ICOBPS1M), the PocketStation, the
 * discs and the "?" of a save with no icon, read from the user's BIOS once each and drawn like any
 * save's icon.
 */
internal object Ps2BiosIcons {
    private val cache = HashMap<String, MemcardCovers.Loaded>()

    /** [yaw] holds the icon still at that turn (the cards face the viewer, as the BIOS stands them); null picks one. */
    suspend fun load(context: android.content.Context, name: String, yaw: Float? = null): MemcardCovers.Loaded? = withContext(Dispatchers.IO) {
        synchronized(cache) { cache[name] }?.let { return@withContext it }
        val bios = activeBiosFile(context)?.let { Ps2Bios.open(it) } ?: return@withContext null
        val icon = Ps2Icon.parse(bios.resource("ICOIMAGE", name)) ?: return@withContext null
        val pose = if (yaw != null) Ps2IconRenderer.Pose(yaw, 0f) else Ps2IconRenderer.choosePose(icon, null, MemcardCovers.COVER_OPTIONS)
        val loaded = MemcardCovers.Loaded(icon, null, pose)
        synchronized(cache) { cache[name] = loaded }
        loaded
    }
}

/** The Online Icons list's reads: the catalog, the icons installed and the library's games' icons. */
private class IconLists(val catalog: List<OnlineIcons.Entry>, val installed: Set<String>, val mine: Set<String>)
