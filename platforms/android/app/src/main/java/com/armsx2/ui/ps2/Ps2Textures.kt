package com.armsx2.ui.ps2

import android.content.Context
import android.graphics.Bitmap
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.core.graphics.drawable.toBitmap
import androidx.lifecycle.viewmodel.compose.viewModel
import coil.imageLoader
import coil.request.ImageRequest
import coil.request.SuccessResult
import com.armsx2.TextureCatalog
import com.armsx2.TexturePackInstallState
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.ui.textures.TextureManagerViewModel
import com.armsx2.ui.textures.TexturePackDownloads
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/**
 * Texture packs as PS2 Mode shows them: the options, the packs installed (each with its game and
 * size; Triangle deletes one), and the community catalog as covers in the Browser's room, mine
 * first. A pack opens as a page: its cover, what it is and who made it, its description, Download
 * (with the console's bar while it runs) and its links. It is the texture screen's own view model
 * and the same catalog, installer and download queue the regular screen uses.
 */
@Composable
internal fun ps2TexturesNode(controller: Ps2Controller): Ps2Node.Folder {
    val vm: TextureManagerViewModel = viewModel()
    val picker = rememberPs2Picker()
    val context = LocalContext.current
    val state = vm.state.value
    LaunchedEffect(state.message, state.error) {
        val text = state.error ?: state.message ?: return@LaunchedEffect
        controller.tell(text, error = state.error != null)
        vm.dismissMessage()
    }
    // The catalog, read when PS2 Mode first shows it.
    var packs by remember { mutableStateOf<List<TextureCatalog.Pack>?>(null) }
    var failed by remember { mutableStateOf(false) }
    var installRevision by remember { mutableIntStateOf(0) }
    // A download under way shows the console's bar; Circle cancels it.
    val busy = TexturePackDownloads.busyPackId.value
    LaunchedEffect(busy) {
        if (busy == null) return@LaunchedEffect
        val p = controller.startProgress(I18n.get("textures.online.starting")) { TexturePackDownloads.cancel() }
        try {
            androidx.compose.runtime.snapshotFlow { TexturePackDownloads.progressFraction.floatValue to TexturePackDownloads.progressText.value }
                .collect { (f, text) ->
                    p.fraction = f
                    p.detail = text
                }
        } finally {
            controller.finish(p)
        }
    }
    // A finished download is told once: these stay set after it, and the list is composed again
    // each time it is opened.
    val installed = TexturePackDownloads.installedCount.intValue
    LaunchedEffect(installed) {
        if (installed > 0 && installed != Ps2TexturesTold.installed) {
            Ps2TexturesTold.installed = installed
            installRevision++
            vm.onPackInstalled()
        }
    }
    val status = TexturePackDownloads.status.value
    LaunchedEffect(status) {
        if (status.isBlank()) Ps2TexturesTold.status = ""
        else if (busy == null && status != Ps2TexturesTold.status) {
            Ps2TexturesTold.status = status
            controller.tell(status, error = false)
        }
    }
    val (on, off) = ps2OnOff()
    val title = str("renderer.section.texturePacks")
    val optionsTitle = str("ra.options.header")
    val load = str("renderer.loadTexturePacks.label")
    val loadDesc = str("renderer.loadTexturePacks.description")
    val async = str("renderer.asyncTextureLoading.label")
    val asyncDesc = str("renderer.asyncTextureLoading.description")
    val precache = str("renderer.precacheTexturePacks.label")
    val precacheDesc = str("renderer.precacheTexturePacks.description")
    val installedTitle = str("textures.browser.installed")
    val onlineTitle = str("textures.online.title")
    val onlineLoading = str("textures.online.loading")
    val onlineFailed = str("textures.online.failed")
    val mine = str("textures.browser.mine")
    val all = str("textures.browser.all")
    val searchHint = str("textures.online.search")
    val download = str("textures.pack.download")
    val update = str("textures.online.update")
    val alreadyInstalled = str("textures.online.installed")
    val sourceWord = str("textures.online.source").removeSuffix(" ↗")
    val tipWord = str("textures.pack.tip").removeSuffix(" ↗")
    val socialsWord = str("textures.pack.socials").removeSuffix(" ↗")
    val typeWord = str("textures.pack.type")
    val statusWord = str("textures.pack.status")
    val sizeWord = str("textures.pack.size")
    val creatorWord = str("textures.pack.creator")
    val filesWord = str("textures.pack.files")
    val credit = str("textures.browser.credit")
    val submit = str("textures.online.submitDiscord").removeSuffix(" ↗")
    val deleteWord = str("action.delete")
    val importWord = str("action.import")
    val importFolder = str("action.importFolder")
    val refresh = str("games.card.refresh")
    var query by remember { mutableStateOf("") }

    LaunchedEffect(Unit) {
        vm.refresh()
        val result = withContext(Dispatchers.IO) { runCatching { TextureCatalog.fetch(context) }.getOrNull() }
        packs = result?.packs.orEmpty()
        failed = result == null
    }

    fun owned(): Set<String> = buildSet {
        addAll(vm.state.value.librarySerials)
        vm.state.value.activeSerial?.trim()?.uppercase()?.takeIf { Regex("^[A-Z]{4}-[0-9]{5}$").matches(it) }?.let { add(it) }
    }

    fun typeName(raw: String?) = when (raw) {
        "ai_upscale" -> I18n.get("textures.pack.type.aiUpscale")
        "handcrafted" -> I18n.get("textures.pack.type.handcrafted")
        "mixed" -> I18n.get("textures.pack.type.mixed")
        "port" -> I18n.get("textures.pack.type.port")
        "button_replacement" -> I18n.get("textures.pack.type.buttons")
        else -> null
    }

    fun statusName(raw: String?) = when (raw) {
        "complete" -> I18n.get("textures.pack.status.complete")
        "in_progress" -> I18n.get("textures.pack.status.inProgress")
        "incomplete" -> I18n.get("textures.pack.status.incomplete")
        "partial" -> I18n.get("textures.pack.status.partial")
        else -> null
    }

    fun cover(pack: TextureCatalog.Pack): Ps2Art.Image? {
        val serial = pack.serials.firstOrNull() ?: return null
        val url = com.armsx2.ui.textures.packCoverUrl(serial)
        return Ps2Art.Image("cover:$serial") { netPicture(context, url) }
    }

    fun packPage(pack: TextureCatalog.Pack): Ps2Node.Folder = Ps2Node.Folder(
        "texpack:${pack.id}", pack.name.ifBlank { pack.gameTitle }, layout = Ps2Layout.TEXT, live = true,
    ) {
        @Suppress("UNUSED_EXPRESSION") installRevision
        val action = TexturePackInstallState.actionFor(TexturePackInstallState.all()[pack.id], pack)
        buildList {
            cover(pack)?.let { add(Ps2Node.Line("texpack.cover", "", Ps2LineStyle.IMAGE, it)) }
            add(Ps2Node.Line("texpack.game", pack.gameTitle + "  (" + pack.serials.joinToString(", ") + ")", Ps2LineStyle.HEADING))
            val facts = listOfNotNull(
                pack.creatorText.takeIf { it.isNotBlank() }?.let { "$creatorWord: $it" },
                typeName(pack.type)?.let { "$typeWord: $it" },
                statusName(pack.completeness)?.let { "$statusWord: $it" },
                "$sizeWord: ${com.armsx2.ui.textures.packMb(pack.sizeBytes)}  " + filesWord.replace("%d", pack.fileCount.toString()),
            )
            facts.forEachIndexed { i, f -> add(Ps2Node.Line("texpack.fact$i", f, Ps2LineStyle.DIM)) }
            when (action) {
                TexturePackInstallState.InstallAction.INSTALLED -> add(Ps2Node.Line("texpack.installed", alreadyInstalled, Ps2LineStyle.HEADING))
                else -> add(Ps2Node.Action("texpack.download", if (action == TexturePackInstallState.InstallAction.INSTALL) download else update) {
                    if (TexturePackDownloads.busyPackId.value == null) {
                        TexturePackDownloads.start(context, pack, pack.installSerialFor(vm.state.value.activeSerial, owned()))
                    }
                })
            }
            addAll(ps2Paragraphs("texpack.desc", pack.description))
            if (pack.sourceUrl.isNotBlank()) add(Ps2Node.Action("texpack.source", sourceWord) { ps2OpenUrl(context, pack.sourceUrl) })
            pack.creators.forEachIndexed { i, c ->
                c.page?.takeIf { it.isNotBlank() }?.let { add(Ps2Node.Action("texpack.creator$i", c.name) { ps2OpenUrl(context, it) }) }
                c.tip?.takeIf { it.isNotBlank() }?.let { add(Ps2Node.Action("texpack.tip$i", "$tipWord: ${c.name}") { ps2OpenUrl(context, it) }) }
                c.socials?.takeIf { it.isNotBlank() }?.let { add(Ps2Node.Action("texpack.socials$i", "$socialsWord: ${c.name}") { ps2OpenUrl(context, it) }) }
            }
            // The catalog's hosting note ("with the creator's approval") is the same on every pack; the
            // regular texture screen leaves it out, and so does this page.
        }
    }

    fun packCell(pack: TextureCatalog.Pack): Ps2Node.Folder {
        val page = packPage(pack)
        return Ps2Node.Folder(page.key + ".cell", pack.gameTitle.ifBlank { pack.name }, sub = pack.name, art = cover(pack), layout = Ps2Layout.TEXT, live = true) {
            page.children()
        }
    }

    fun catalog(onlyMine: Boolean): Ps2Node.Folder = Ps2Node.Folder(
        if (onlyMine) "textures.mine" else "textures.all", if (onlyMine) mine else all, layout = Ps2Layout.GRID, live = true,
        tools = listOf(Ps2Option(searchHint.removeSuffix("…")) {
            controller.type(searchHint) { typed -> query = typed.trim() }
        }),
    ) {
        val list = packs.orEmpty()
        val ownedNow = owned()
        val q = query.lowercase()
        list.filter { p ->
            (!onlyMine || p.serials.any { it.uppercase() in ownedNow }) &&
                (q.isEmpty() || p.name.lowercase().contains(q) || p.gameTitle.lowercase().contains(q) || p.serials.any { it.lowercase().contains(q) })
        }.map { packCell(it) }
    }

    return Ps2Node.Folder(
        "textures", title, layout = Ps2Layout.ROWS, live = true,
        tools = listOf(
            Ps2Option(importWord) { picker.file(importWord) { vm.importArchive(it) } },
            Ps2Option(importFolder) { picker.folder(importFolder) { vm.importFolder(it) } },
            Ps2Option(refresh) { vm.refresh() },
        ),
    ) {
        val s = vm.state.value
        buildList {
            add(
                Ps2Node.Folder("textures.options", optionsTitle, layout = Ps2Layout.ROWS, live = true) {
                    val g = { vm.state.value.settings.graphics }
                    listOf(
                        Ps2Node.Setting("textures.load", load, Ps2Editor.Toggle({ g().loadTextureReplacements }) { v -> vm.update { it.copy(graphics = it.graphics.copy(loadTextureReplacements = v)) } }, { if (g().loadTextureReplacements) on else off }, description = loadDesc),
                        Ps2Node.Setting("textures.async", async, Ps2Editor.Toggle({ g().loadTextureReplacementsAsync }) { v -> vm.update { it.copy(graphics = it.graphics.copy(loadTextureReplacementsAsync = v)) } }, { if (g().loadTextureReplacementsAsync) on else off }, description = asyncDesc),
                        Ps2Node.Setting("textures.precache", precache, Ps2Editor.Toggle({ g().precacheTextureReplacements }) { v -> vm.update { it.copy(graphics = it.graphics.copy(precacheTextureReplacements = v)) } }, { if (g().precacheTextureReplacements) on else off }, description = precacheDesc),
                    )
                },
            )
            add(
                Ps2Node.Folder("textures.installed", "$installedTitle (${s.packs.size})", layout = Ps2Layout.ROWS, live = true) {
                    vm.state.value.packs.map { pack ->
                        Ps2Node.Action(
                            "textures.pack:${pack.serial}", pack.gameTitle ?: pack.serial,
                            sub = "${pack.serial}  ${Ps2Picker.sizeText(pack.size)}",
                            options = listOf(Ps2Option(deleteWord) {
                                controller.ask("$deleteWord\n${pack.gameTitle ?: pack.serial}", yes = deleteWord) { vm.delete(pack) }
                            }),
                        ) {}
                    }
                },
            )
            when {
                packs == null -> add(Ps2Node.Line("textures.loading", onlineLoading, Ps2LineStyle.DIM))
                failed -> add(Ps2Node.Line("textures.failed", onlineFailed, Ps2LineStyle.DIM))
                else -> {
                    add(catalog(onlyMine = true))
                    add(catalog(onlyMine = false))
                }
            }
            add(Ps2Node.Action("textures.submit", submit) { ps2OpenUrl(context, com.armsx2.navigation.DiscordUrl) })
            add(Ps2Node.Line("textures.credit", "$onlineTitle. $credit", Ps2LineStyle.DIM))
        }
    }
}

/** A picture from the web, through the app's image cache; null when it cannot be had. */
internal suspend fun netPicture(context: Context, url: String): Bitmap? {
    val request = ImageRequest.Builder(context).data(url).allowHardware(false).size(512).build()
    return (context.imageLoader.execute(request) as? SuccessResult)?.drawable?.toBitmap()
}

/** What the Textures list has already told of the downloads, so opening it again does not tell it twice. */
private object Ps2TexturesTold {
    var installed = 0
    var status = ""
}
