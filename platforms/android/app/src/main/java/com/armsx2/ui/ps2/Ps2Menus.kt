package com.armsx2.ui.ps2

import android.content.Context
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import com.armsx2.CoverRegionIndex
import com.armsx2.EnglishTitles
import com.armsx2.GameInfo
import com.armsx2.HiddenGames
import com.armsx2.HomeShortcuts
import com.armsx2.MemoryCardBackup
import com.armsx2.QuickLoadSetup
import com.armsx2.config.ConfigStore
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.memcard.MemcardCovers
import com.armsx2.navigation.AppRoute
import com.armsx2.navigation.SettingsCategory
import com.armsx2.navigation.UiNavigator
import com.armsx2.ui.home.HomeViewModel
import com.armsx2.ui.settingshub.SettingsViewModel
import com.armsx2.ui.settingshub.categoryTitle
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

/**
 * How a list is laid out: System Configuration's one item at a time, the Browser's rows of icons,
 * an item's detail, Version Information's rows, or a page to read.
 */
enum class Ps2Layout { LIST, GRID, DETAIL, ROWS, TEXT, INFO, CD, CD_PLAY, DVD, DVD_SETUP, VERSION }

/** What a Browser item shows: a game's icon, a memory card, a save on a card, or a picture. */
sealed class Ps2Art {
    class Game(val game: GameInfo) : Ps2Art()
    /** A memory card: [slot] the Browser's slot it stands in (0 for System Configuration's list), [slots] the slots it is in there. */
    class Card(val slot: Int, val file: File, val slots: List<Int> = emptyList()) : Ps2Art()
    class Save(val ref: MemcardCovers.SaveRef) : Ps2Art()

    /** A picture (a save state's screenshot, a badge, an avatar); [load] runs off the main thread. */
    class Image(val key: String, val load: suspend () -> android.graphics.Bitmap?) : Ps2Art()

    /** A folder or a file, as the file browser marks them. */
    object Dir : Ps2Art()
    object Doc : Ps2Art()

    /** A save's 3D icon, turning while chosen (the Icon Museum, Online Icons); [load] runs off the main thread. */
    class Icon(val key: String, val load: suspend () -> MemcardCovers.Loaded?) : Ps2Art()

    /** A disc in the Browser, by the BIOS's own model of it ([icon]: ICOBDISC an Audio CD, ICOBDVDD a DVD). */
    class Disc(val icon: String) : Ps2Art()
}

/** The memory cards in slots 1 and 2, as the global settings put them; a slot with no card file is left out. */
internal fun ps2SlotCards(context: Context): List<Ps2Art.Card> {
    val s = ConfigStore.loadGlobal().system
    val dir = MemoryCardBackup.cardsDir(context)
    return listOfNotNull(
        s.memoryCardSlot1Filename.takeIf { s.memoryCardSlot1Enabled && it.isNotBlank() }?.let { File(dir, it) }?.takeIf { it.exists() }?.let { Ps2Art.Card(1, it) },
        s.memoryCardSlot2Filename.takeIf { s.memoryCardSlot2Enabled && it.isNotBlank() }?.let { File(dir, it) }?.takeIf { it.exists() }?.let { Ps2Art.Card(2, it) },
    )
}

/** "Memory Card (PS2)/1", as the console names a card in a slot: its "(PS2)" the BIOS's own small mark. */
internal fun ps2CardName(slot: Int) = "${I18n.get("ps2.memoryCard")} ${Ps2ComposeFont.PS2_MARK}/$slot"

/**
 * The Browser: the memory cards in the slots, then every game the library shows, each by its
 * memory card icon. Cross plays a game; Triangle (or a long press) brings up its options.
 */
@Composable
internal fun ps2BrowserNode(home: HomeViewModel, controller: Ps2Controller, settings: SettingsViewModel): Ps2Node.Folder {
    val context = LocalContext.current
    val state = home.state.value
    val forceEn = EnglishTitles.enabled.value
    val cards = remember { mutableStateOf<List<Ps2Art.Card>>(emptyList()) }
    val changes = Ps2Saves.changes.intValue
    LaunchedEffect(changes) { cards.value = withContext(Dispatchers.IO) { ps2SlotCards(context) } }
    val cardNodes = cards.value.map { card -> ps2CardNode(card, cards.value) }
    // Beside the memory cards, as a disc in the drive stands in the console's Browser: the Audio CD
    // (the CD Player) and the DVD Video (the DVD player).
    val discNodes = listOf(ps2AudioCdNode(controller), ps2DvdVideoNode(controller))
    val games = state.visibleGames
    val gameOptions = ps2GameOptionsOpener(home, controller, settings)
    val browserSettings = ps2BrowserSettings(home, controller)
    androidx.compose.runtime.SideEffect { Ps2Ui.browserSettingsNodes = browserSettings }
    val tab = Ps2Ui.browserTab
    return Ps2Node.Folder("browser", str("ps2.browser"), layout = Ps2Layout.GRID) {
        when (tab) {
            1 -> cardNodes + discNodes
            2 -> browserSettings
            else -> games.map { game ->
                Ps2Node.Game(
                    game = game,
                    title = game.displayTitle(forceEn),
                    sub = game.serial,
                    onLaunch = { home.launch(game) },
                    onOptions = { gameOptions(game) },
                )
            }
        }
    }
}

/**
 * A memory card in the Browser: opens to its saves, newest first, each by its icon. A save opens to
 * its detail, as the console's does: its icon large at the left, Copy (to the card in the other
 * slot) and Delete at the right, each asked first.
 */
@Composable
private fun ps2CardNode(card: Ps2Art.Card, slots: List<Ps2Art.Card>): Ps2Node.Folder {
    val context = LocalContext.current
    val c = Ps2Ui.controller
    val scope = rememberCoroutineScope()
    val changes = Ps2Saves.changes.intValue
    val saves by produceState<List<MemcardCovers.SaveRef>?>(null, card.file, changes) {
        value = withContext(Dispatchers.IO) {
            runCatching { MemcardCovers.allSaves(context).filter { it.card == card.file } }.getOrDefault(emptyList())
        }
    }
    val copyWord = str("ps2.copy")
    val deleteWord = str("action.delete")
    val other = slots.firstOrNull { it.slot != card.slot && it.file != card.file }
    // The Browser's Information on a save, as Triangle shows it: read from the card when asked for.
    val infos = remember { androidx.compose.runtime.mutableStateMapOf<String, com.armsx2.memcard.Ps2MemoryCard.SaveInfo>() }
    val infoWord = str("ps2.information")
    val locationWord = str("ps2.info.location")
    val typeWord = str("ps2.info.fileType")
    val sizeWord = str("ps2.info.fileSize")
    val updatedWord = str("ps2.info.lastUpdated")
    val protectWord = str("ps2.info.protection")
    val ps2Data = str("ps2.info.ps2Data")
    val ps1Data = str("ps2.info.ps1Data")
    val kb = str("ps2.info.kb")
    val protectedWord = str("ps2.info.protected")
    val notProtectedWord = str("ps2.info.notProtected")
    val cardKey = "card${card.slot}"

    return Ps2Node.Folder(
        cardKey, ps2CardName(card.slot),
        layout = Ps2Layout.GRID, art = card, live = true,
        // A card with no file system on it is asked about as it opens, as the BIOS asks: format it now?
        onOpen = {
            if (!Ps2Saves.formatted(card.file)) c.cardTask = Ps2CardTask(
                Ps2CardTask.Kind.FORMAT, card, pageKey = cardKey,
                work = { Ps2Saves.format(context, card.file) },
                // No (or Circle) leaves the card, as the BIOS goes back to the cards.
                onFinished = { r -> if (r == null && c.levels.lastOrNull()?.node?.key == cardKey) c.back() },
            )
        },
    ) {
        saves.orEmpty().map { ref ->
            val title = ref.title.ifBlank { ref.folder }
            val key = "save:${ref.card.name}/${ref.folder}"
            val infoPage = Ps2Node.Folder("$key/info", title, sub = ref.serial, layout = Ps2Layout.INFO, art = Ps2Art.Save(ref), live = true) {
                val info = infos[key]
                listOf(
                    Ps2Node.Action("info.location", locationWord, sub = ps2CardName(card.slot)) {},
                    Ps2Node.Action("info.type", typeWord, sub = info?.let { if (it.ps1) ps1Data else ps2Data }.orEmpty()) {},
                    Ps2Node.Action("info.size", sizeWord, sub = info?.let { kb.format(String.format(java.util.Locale.US, "%,d", it.sizeKb)) }.orEmpty()) {},
                    Ps2Node.Action("info.updated", updatedWord, sub = Ps2Clock.infoStamp(ref.modified)) {},
                    Ps2Node.Action("info.protection", protectWord, sub = info?.let { if (it.protected) protectedWord else notProtectedWord }.orEmpty()) {},
                )
            }
            // Its rows and its colours are read before it opens, so the page comes up whole; it opens
            // only if the grid or the save's page it was asked from is still the one up.
            val information = Ps2Option(infoWord, direct = true) {
                scope.launch {
                    if (infos[key] == null) withContext(Dispatchers.IO) { com.armsx2.memcard.Ps2MemoryCard.saveInfo(card.file, ref.folder) }?.let { infos[key] = it }
                    withContext(Dispatchers.IO) { ps2PreloadIconSys(Ps2Art.Save(ref)) }
                    val top = c.levels.lastOrNull()?.node?.key
                    if (top == cardKey || top == key) c.open(infoPage, silent = true)
                }
            }
            // The save's page names the card it is on, as the BIOS's does ([Ps2SavePageView]).
            Ps2Node.Folder(
                key, title, sub = ps2CardName(card.slot), layout = Ps2Layout.DETAIL, art = Ps2Art.Save(ref),
                options = listOf(information), tools = listOf(information),
            ) {
                buildList {
                    if (other != null) add(Ps2Node.Action("$key/copy", copyWord) {
                        c.cardTask = Ps2CardTask(
                            Ps2CardTask.Kind.COPY, card, pageKey = key, save = ref, target = other,
                            exists = { Ps2Saves.has(other.file, ref.folder) },
                            work = { overwrite -> Ps2Saves.copy(context, card.file, ref.folder, other.file, overwrite) },
                        )
                    })
                    add(Ps2Node.Action("$key/delete", deleteWord) {
                        c.cardTask = Ps2CardTask(
                            Ps2CardTask.Kind.DELETE, card, pageKey = key, save = ref,
                            work = { Ps2Saves.delete(context, card.file, ref.folder) },
                            // Back to the card's saves, the one deleted gone from them.
                            onFinished = { r -> if (r == Ps2Saves.Result.OK && c.levels.lastOrNull()?.node?.key == key) c.closeTo(c.levels.size - 1) },
                        )
                    })
                }
            }
        }
    }
}

/**
 * What a game offers, as the library's long-press menu has it: play, its saves, its own settings,
 * BIOS and memory cards, its cover's region, a home-screen shortcut, Quick Load, an ELF's disc, its
 * categories, hiding and a bug report. Opened as the game's detail, the way the console shows a save.
 */
@Composable
internal fun ps2GameOptionsOpener(home: HomeViewModel, controller: Ps2Controller, settings: SettingsViewModel): (GameInfo) -> Unit {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val picker = rememberPs2Picker()
    // An ELF's disc, picked in PS2 Mode's browser: the core keeps the Uri it is given.
    val setElfDisc = { elf: GameInfo, picked: android.net.Uri ->
        if (picked.scheme == "content") {
            runCatching {
                context.contentResolver.takePersistableUriPermission(picked, android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
        }
        val target = Ps2Picker.pathOf(context, picked) ?: picked.toString()
        val ok = runCatching { kr.co.iefriends.pcsx2.NativeApp.setElfDiscOverride(elf.uri.toString(), target) }.getOrDefault(false)
        controller.tell(I18n.get(if (ok) "games.elfDisc.set" else "games.elfDisc.failed"), error = !ok)
    }
    val quickLoad = { iso: GameInfo, picked: android.net.Uri ->
        scope.launch {
            val p = controller.startProgress(I18n.get("games.quickLoad.working"))
            val outcome = withContext(Dispatchers.IO) { QuickLoadSetup.run(context, iso, picked) }
            controller.finish(p)
            controller.tell(outcome, error = false)
            home.refresh()
        }
        Unit
    }
    val gameSettings = ps2GameSettingsOpener(controller, settings)
    return { game ->
        val forceEn = EnglishTitles.enabled.value
        val title = game.displayTitle(forceEn)
        val actions = ArrayList<Ps2Node>()
        actions += Ps2Node.Action("play", I18n.get("action.play")) { home.launch(game) }
        if (SaveCatalogCache.hasSaves(context, game.serial)) {
            actions += Ps2Node.Action("loadstate", I18n.get("games.loadState")) { Ps2Open.saveStates(game.serial) }
        }
        actions += Ps2Node.Action("settings", I18n.get("action.settings")) { gameSettings(game) }
        actions += Ps2Node.Action("bios", I18n.get("bios.perGame.menu")) { Ps2Open.bios(game) }
        actions += Ps2Node.Action("memcard", I18n.get("memcard.perGame.menu")) { Ps2Open.memoryCards(game) }
        actions += Ps2Node.Action("patches", I18n.get("patches.dialog.patchesAndCheats")) { Ps2Open.patches(game) }
        game.serial?.takeIf { it.isNotBlank() }?.let { serial ->
            actions += Ps2Node.Action("coverregion", I18n.get("games.overflow.coverRegion"), subNow = { coverRegionName(serial) }) {
                // Library -> Disc -> USA -> EUR -> Japan -> Library, as the library's menu cycles it.
                val pinned = CoverRegionIndex.regionFor(serial)
                val next = when (pinned) { null -> 0; 3 -> null; else -> pinned + 1 }
                CoverRegionIndex.setFor(serial, next)
                if (next != null && next != 0) CoverRegionIndex.ensureBuilt(context)
            }
        }
        if (HomeShortcuts.hasLauncher) {
            actions += Ps2Node.Action("pin", I18n.get("games.addToHome")) {
                scope.launch {
                    if (!HomeShortcuts.pin(context, game)) controller.tell(I18n.get("games.addToHome.unsupported"))
                }
            }
        }
        // No Remove from Recently Played: PS2 Mode has no Recently Played row to take a game from.
        val isElf = game.uri.toString().endsWith(".elf", ignoreCase = true) || game.extension.equals("ELF", ignoreCase = true)
        // Not for a playlist: it sets up one disc, and a playlist is a set of them.
        if (!isElf && game.extension != com.armsx2.arcade.Arcade.BADGE && game.discs.isEmpty()) {
            actions += Ps2Node.Action("quickload", I18n.get("games.quickLoad")) {
                val need = android.text.format.Formatter.formatShortFileSize(context, QuickLoadSetup.estimatedBytes(context, game))
                val free = android.text.format.Formatter.formatShortFileSize(context, QuickLoadSetup.freeBytes())
                controller.ask(
                    I18n.get("games.quickLoad.confirmTitle") + "\n" + String.format(I18n.get("games.quickLoad.confirmBody"), need, free),
                    yes = I18n.get("games.quickLoad.continue"),
                    no = I18n.get("action.cancel"),
                ) {
                    picker.file(I18n.get("games.quickLoad")) { picked -> quickLoad(game, picked) }
                }
            }
        }
        if (isElf) {
            actions += Ps2Node.Action("elfdisc", I18n.get("games.elfDisc")) {
                picker.file(I18n.get("games.elfDisc")) { picked -> setElfDisc(game, picked) }
            }
        }
        if (QuickLoadSetup.isInstalledElf(game)) {
            actions += Ps2Node.Action("quickloadremove", I18n.get("games.quickLoad.remove")) {
                controller.ask(I18n.get("games.quickLoad.removeConfirm"), yes = I18n.get("games.quickLoad.remove")) {
                    scope.launch {
                        val ok = withContext(Dispatchers.IO) { QuickLoadSetup.remove(game) }
                        controller.tell(I18n.get(if (ok) "games.quickLoad.removed" else "games.quickLoad.removeFailed"), error = !ok)
                        home.refresh()
                    }
                }
            }
        }
        actions += ps2CategoriesNode(game)
        val hidden = HiddenGames.isHidden(game)
        actions += Ps2Node.Action("hide", I18n.get(if (hidden) "games.unhide" else "games.hide")) {
            home.setHidden(game, !hidden)
            controller.back()
        }
        actions += Ps2Node.Action("report", I18n.get("bugreport.menu.game")) {
            scope.launch { com.armsx2.ui.bugreport.BugReportFlow.openForGame(context, game) }
        }
        controller.open(Ps2Node.Folder("game:${game.uri}", title, sub = game.serial, layout = Ps2Layout.DETAIL, art = Ps2Art.Game(game)) { actions })
    }
}

/** Library -> Disc -> USA -> EUR -> Japan, the cover region pinned for [serial] (read as state, so its row follows a change). */
private fun coverRegionName(serial: String): String = I18n.get(
    when (CoverRegionIndex.perGameGeneration.intValue.let { CoverRegionIndex.regionFor(serial) }) {
        1 -> "games.overflow.coverRegion.usa"
        2 -> "games.overflow.coverRegion.eur"
        3 -> "games.overflow.coverRegion.jpn"
        0 -> "games.overflow.coverRegion.disc"
        else -> "games.coverRegion.library"
    },
)

/** A game's categories: each one switched on or off for it, as the library's category sheet does. */
private fun ps2CategoriesNode(game: GameInfo): Ps2Node.Folder {
    val key = game.settingsKey
    return Ps2Node.Folder("categories", I18n.get("games.categories")) {
        com.armsx2.GameCategories.names().map { name ->
            Ps2Node.Setting(
                key = "category:$name",
                title = name,
                editor = Ps2Editor.Toggle({ com.armsx2.GameCategories.contains(name, key) }) { on ->
                    com.armsx2.GameCategories.setMembership(name, key, on)
                },
                value = { I18n.get(if (com.armsx2.GameCategories.contains(name, key)) "common.on" else "common.off") },
            )
        }
    }
}

/**
 * Whether a game has save states, read once per serial while PS2 Mode's screen is up: forgotten each
 * time it comes back (from a game, where states are made), so Load State shows once there is one.
 */
internal object SaveCatalogCache {
    private val known = HashMap<String, Boolean>()
    fun hasSaves(context: Context, serial: String?): Boolean {
        val look = { runCatching { com.armsx2.ui.saves.SaveCatalog.hasSaves(context, serial) }.getOrDefault(false) }
        if (serial.isNullOrBlank()) return look()
        return known.getOrPut(serial) { look() }
    }

    fun clear() = known.clear()
}

/**
 * The settings tabs PS2 Mode lists: each composed out of sight while its list is open, so its rows
 * save as they do on the settings screen, in the same scope. [game] null is the global settings.
 * [mapping], when given, is the Controls tab's first item (System Configuration's Controller mapping).
 */
@Composable
internal fun ps2SettingsTabs(settings: SettingsViewModel, game: GameInfo?, mapping: Ps2Node? = null): List<Ps2Node> {
    val (on, off) = ps2OnOff()
    val collectors = remember(game?.uri, on, off) { HashMap<SettingsCategory, Ps2Collector>() }
    // The Controls tab ends with the Controller Preview, as the Controls screen has it.
    val preview = ps2PreviewNode()
    fun tab(category: SettingsCategory, title: String): Ps2Node {
        val collector = collectors.getOrPut(category) { Ps2Collector(on, off) }
        val lead = if (category == SettingsCategory.Controls) mapping else null
        val extra = if (category == SettingsCategory.Controls) preview else null
        return Ps2Node.Folder(
            key = "tab.${category.name}",
            title = title, live = true,
            host = {
                androidx.compose.runtime.CompositionLocalProvider(LocalPs2Collector provides collector) {
                    ps2TabContent(category, settings)
                }
            },
        ) { collector.nodes.let { rows -> if (rows.isEmpty()) rows else listOfNotNull(lead) + rows + listOfNotNull(extra) } }
    }
    val categories = buildList {
        if (game == null) add(SettingsCategory.General) else add(SettingsCategory.Info)
        add(SettingsCategory.Performance)
        add(SettingsCategory.Underclocking)
        add(SettingsCategory.Graphics)
        add(SettingsCategory.Audio)
        add(SettingsCategory.Controls)
        add(SettingsCategory.Hotkeys)
        add(SettingsCategory.Network)
        add(SettingsCategory.OnScreen)
        add(SettingsCategory.Skins)
        add(SettingsCategory.Advanced)
        // System Configuration lists Patches & cheats once, among its screens.
        if (game != null) add(SettingsCategory.Patches)
    }
    // Patches and cheats are PS2 Mode's own list, for the game these settings are for.
    return categories.map { c ->
        if (c == SettingsCategory.Patches) Ps2Node.Action("tab.Patches", categoryTitle(c)) { Ps2Open.patches(game) }
        else tab(c, categoryTitle(c))
    }
}

/** A settings tab's own content, as the settings screen shows it for [category]. */
@Composable
private fun ps2TabContent(category: SettingsCategory, viewModel: SettingsViewModel) {
    when (category) {
        SettingsCategory.General -> com.armsx2.ui.settings.AppTab()
        SettingsCategory.Info -> com.armsx2.ui.settings.InfoTab(viewModel.uiState.value.game)
        SettingsCategory.Performance -> com.armsx2.ui.settings.PerformanceTab(viewModel.settings)
        SettingsCategory.Underclocking -> com.armsx2.ui.underclock.UnderclockingTab()
        SettingsCategory.Graphics -> com.armsx2.ui.settings.RendererTab(viewModel.settings)
        SettingsCategory.Audio -> com.armsx2.ui.settings.AudioTab(viewModel.settings)
        SettingsCategory.Controls -> com.armsx2.ui.settings.PadTab(viewModel.settings)
        SettingsCategory.Hotkeys -> com.armsx2.ui.settings.HotkeysTab(viewModel.settings)
        SettingsCategory.Network -> com.armsx2.ui.settings.NetworkTab(viewModel.settings)
        SettingsCategory.OnScreen -> com.armsx2.ui.settings.OverlayTab(viewModel.settings)
        SettingsCategory.Skins -> com.armsx2.ui.settings.SkinsTab(viewModel.settings)
        SettingsCategory.Advanced -> com.armsx2.ui.settings.FixesTab(viewModel.settings)
        SettingsCategory.Patches -> com.armsx2.ui.patches.PatchesSettingsTab(viewModel.uiState.value.game)
        SettingsCategory.About -> Unit
    }
}

/**
 * A game's own settings: the settings tabs in that game's scope, as the library's Settings opens
 * them. Leaving the list puts the global scope back.
 */
@Composable
internal fun ps2GameSettingsOpener(controller: Ps2Controller, settings: SettingsViewModel): (GameInfo) -> Unit {
    var game by remember { mutableStateOf<GameInfo?>(null) }
    // Read live: the list opens before the game is set here, and its tabs (Info in place of General,
    // the game's own patches) are the ones composed once it is.
    val tabs = androidx.compose.runtime.rememberUpdatedState(ps2SettingsTabs(settings, game))
    val title = str("action.settings")
    return { g ->
        game = g
        settings.load(SettingsCategory.Performance, g)
        controller.open(
            Ps2Node.Folder(
                "gamesettings:${g.uri}", title, sub = g.displayTitle(EnglishTitles.enabled.value), live = true,
                onClose = { game = null; settings.load(SettingsCategory.General, null) },
            ) { tabs.value },
        )
    }
}

/**
 * System Configuration: the library's options, every settings tab, then every screen of the app's
 * own, as the regular UI's drawer and settings have them, each as PS2 Mode's own lists.
 */
@Composable
internal fun ps2SysconfNode(settings: SettingsViewModel, home: HomeViewModel): Ps2Node.Folder {
    val c = Ps2Ui.controller
    // Controller mapping (the app's Controls screen) is the first item of the Controls tab, so
    // System Configuration lists Controls once.
    val controls = ps2ControlsNode(c)
    val tabs = ps2SettingsTabs(settings, null, mapping = controls)
    val cards = ps2MemoryCardsOpener(c)
    val states = ps2SaveStatesOpener(c)
    val bios = ps2BiosOpener(c)
    val patches = ps2PatchesOpener(c)
    val arcade = ps2ArcadeNode(c) { bios(null) }
    val launch = ps2LaunchGameAction()
    val exit = ps2ExitAppAction(c)
    val ra = ps2AchievementsNode(c, home)
    val friends = ps2FriendsNode()
    val remotePlay = ps2RemotePlayNode(c)
    val news = ps2NewsNode()
    val about = ps2AboutNode()
    val report = ps2ReportAction()
    val gameSettings = ps2GameSettingsOpener(c, settings)
    Ps2Open.memoryCards = cards
    Ps2Open.saveStates = states
    Ps2Open.bios = bios
    Ps2Open.patches = patches
    // A sysconf item by its key (the routes the app navigates to land here), Controller mapping (the
    // app's Controls screen, inside the Controls tab), else one of the Browser's settings page
    // (Texture Packs).
    Ps2Open.node = { key ->
        ((c.roots.getOrNull(1) as? Ps2Node.Folder)?.children()?.firstOrNull { it.key == key }
            ?: controls.takeIf { it.key == key }
            ?: Ps2Ui.browserSettingsNodes.firstOrNull { it.key == key })?.let { c.open(it) }
    }
    Ps2Open.settings = { category, game ->
        when {
            game != null -> gameSettings(game)
            category == SettingsCategory.Patches -> patches(null)
            else -> Ps2Open.node("tab.${category.name}")
        }
    }
    val biosTitle = str("setup.step.bios.title")
    val patchesTitle = str("patches.dialog.patchesAndCheats")
    val bootBios = str("bios.boot.title")
    val notation = ps2NotationNodes()
    val clock = ps2ClockNodes()
    // Memory Cards, Load / Manage Saves, the icon screens and Texture Packs are the Browser's own
    // (its settings page): they show what it shows, in its room.
    val screens = listOf(
        Ps2Node.Action("bios", biosTitle) { bios(null) },
        Ps2Node.Action("memcards", str("memcard.title")) { cards(null) },
        Ps2Node.Action("patches", patchesTitle) { patches(null) },
        arcade,
        ra,
        friends,
        remotePlay,
        news,
    ) + listOf(
        about,
        report,
        Ps2Node.Action("bootbios", bootBios) { com.armsx2.runtime.MainActivityRuntime.startBios() },
        launch,
        exit,
    )
    // Menu Style first, so how the lists look is chosen before anything else; then Clock Adjustment, as
    // the console lists it, with how the time and the date read and the screen's shape under it.
    val style = ps2MenuStyleNode()
    val shape = ps2AspectNode("sysconf.aspect")
    return Ps2Node.Folder("sysconf", str("ps2.sysconf")) { listOf(style) + clock + notation + shape + tabs + screens }
}

/** Menu Style: System Configuration's lists several settings at a time (List, the default) or one (Original). */
@Composable
private fun ps2MenuStyleNode(): Ps2Node {
    val styles = listOf(str("ps2.menuStyle.list"), str("ps2.menuStyle.original"))
    return Ps2Node.Setting(
        "sysconf.menuStyle", str("ps2.menuStyle"),
        Ps2Editor.Choice(styles, { if (Ps2ListStyle.list.value) 0 else 1 }) { Ps2ListStyle.set(it == 0) },
        { styles[if (Ps2ListStyle.list.value) 0 else 1] },
        description = str("ps2.menuStyle.desc"),
    )
}

/**
 * Clock Adjustment, the first of the console's System Configuration: the date and time PS2 Mode
 * shows (its top bars, and this room's clock with its hour rod), set field by field and running on
 * from there; and Use Device Time, which goes back to the device's own (as PS2 Mode starts).
 */
@Composable
private fun ps2ClockNodes(): List<Ps2Node> {
    val sources = listOf(str("library.clockDevice"), str("library.clockManual"))
    val adjust = str("library.clockSet")
    val sourceLabel = str("library.clockSource")
    val description = str("ps2.clockAdjust.desc")
    return listOf(
        Ps2Node.Folder("sysconf.clock", str("ps2.clockAdjust"), live = true) {
            buildList {
                add(Ps2Node.Setting(
                    "sysconf.clock.source", sourceLabel,
                    Ps2Editor.Choice(sources, { if (Ps2Clock.deviceTime.value) 0 else 1 }) { Ps2Clock.useDeviceTime(it == 0) },
                    { sources[if (Ps2Clock.deviceTime.value) 0 else 1] },
                ))
                if (!Ps2Clock.deviceTime.value) add(Ps2Node.Setting(
                    "sysconf.clock.manual", adjust,
                    Ps2Editor.Clock({ Ps2Clock.now().let { it - Math.floorMod(it, 60_000L) } }) { Ps2Clock.set(it) },
                    { Ps2Clock.dateTime(Ps2Now.millis.longValue) },
                    description = description,
                ))
            }
        },
    )
}

/** PS2 Mode's shape ([Ps2Aspect]): Full Screen, Widescreen (the BIOS's strips kept) or 4:3, in that order. */
@Composable
internal fun ps2AspectNode(key: String): Ps2Node.Setting {
    val labels = listOf(str("ps2.aspect.full"), str("ps2.aspect.wide"), "4:3")
    return Ps2Node.Setting(
        key, str("ps2.aspect"),
        Ps2Editor.Choice(labels, { Ps2Aspect.mode.intValue }) { i -> Ps2Aspect.set(i) },
        { labels[Ps2Aspect.mode.intValue.coerceIn(0, labels.lastIndex)] },
        description = str("ps2.aspect.desc"),
    )
}

/**
 * Time Notation and Date Notation, as the console's System Configuration lists them: a 12 or 24
 * hour clock, and the order of the date, for every date and time PS2 Mode shows ([Ps2Clock]).
 */
@Composable
private fun ps2NotationNodes(): List<Ps2Node> {
    val clocks = listOf(str("ps2.clock12"), str("ps2.clock24"))
    val dates = listOf("YYYY/MM/DD", "MM/DD/YYYY", "DD/MM/YYYY")
    return listOf(
        Ps2Node.Setting(
            "sysconf.timeNotation", str("ps2.timeNotation"),
            Ps2Editor.Choice(clocks, { Ps2Clock.time.intValue }) { Ps2Clock.setTime(it) },
            { clocks[Ps2Clock.time.intValue.coerceIn(0, 1)] },
        ),
        Ps2Node.Setting(
            "sysconf.dateNotation", str("ps2.dateNotation"),
            Ps2Editor.Choice(dates, { Ps2Clock.date.intValue }) { Ps2Clock.setDate(it) },
            { dates[Ps2Clock.date.intValue.coerceIn(0, 2)] },
        ),
    )
}

/**
 * The Browser's settings page (its third, after the memory cards): what it shows each game by and
 * in what colour, the library's own options as its menu has them (the order, the titles shown,
 * hidden and arcade-only games, how icons move, scanning the folders again), the BIOS's music, and
 * the screens that show what the Browser shows: Memory Cards, Load / Manage Saves, the icon screens
 * and Texture Packs. How the regular library looks (its cover style, its background) is left to it.
 */
@Composable
private fun ps2BrowserSettings(home: HomeViewModel, controller: Ps2Controller): List<Ps2Node> {
    val (on, off) = ps2OnOff()
    val titles = {
        home.state.value.allGames.mapNotNull { g ->
            g.serial?.uppercase()?.let { it to g.displayTitle(EnglishTitles.enabled.value) }
        }.toMap()
    }
    val museum = ps2MuseumNode(titles)
    val online = ps2OnlineIconsNode(controller) { titles().keys }
    val textures = ps2TexturesNode(controller)
    fun toggle(key: String, title: String, get: () -> Boolean, set: (Boolean) -> Unit) = Ps2Node.Setting(
        key = key, title = title,
        editor = Ps2Editor.Toggle(get, set),
        value = { if (get()) on else off },
    )
    val sortBy = str("textures.online.sort.label")
    val sortLabels = listOf(str("games.overflow.sortTitle"), str("games.overflow.sortRecent"), str("library.sortCompatibility"))
    val spinLabels = listOf(str("games.overflow.iconMotion.spin"), str("games.overflow.iconMotion.noSpin"))
    val artLabels = listOf(str("ps2.browserArt.icons"), str("ps2.browserArt.covers2d"), str("ps2.browserArt.covers3d"))
    val colourLabels = listOf(str("ps2.color.default"), str("ps2.color.dynamic"), str("ps2.color.cycle"), str("app.theme.custom"))
    val colourTitle = str("ps2.browserColor")
    val channels = listOf(16 to str("app.theme.custom.r"), 8 to str("app.theme.custom.g"), 0 to str("app.theme.custom.b"))
    val english = str("games.overflow.englishTitles")
    val names = str("games.overflow.customNames")
    val hidden = str("games.overflow.showHidden")
    val arcadeOnly = str("games.overflow.arcadeOnly")
    val motion = str("games.overflow.iconMotion")
    val music = str("ps2.music")
    val musicVolume = str("ps2.musicVolume")
    val browserArt = str("ps2.browserArt")
    val rescan = str("games.card.rescanRomsFolder")
    val cardsTitle = str("memcard.title")
    val statesTitle = str("savestate.title.loadManage")
    val custom = Ps2BrowserColor.mode.intValue == Ps2BrowserColor.CUSTOM
    return buildList {
        // Where everything else is, so no one looks for the emulator's own settings here.
        add(Ps2Node.Line("browser.note", str("ps2.settingsNote"), Ps2LineStyle.DIM))
        // Whether Circle out of the Browser asks first; the question says this is where it is turned off.
        add(Ps2Node.Setting(
            key = "browser.askLeave", title = str("ps2.browser.askLeave"),
            editor = Ps2Editor.Toggle({ Ps2BrowserLeave.ask.value }) { Ps2BrowserLeave.set(it) },
            value = { if (Ps2BrowserLeave.ask.value) on else off },
            description = str("ps2.browser.askLeave.desc"),
        ))
        // What the Browser shows each game by: its memory card icon, or its cover, flat or as a case.
        add(Ps2Node.Setting(
            key = "library.browserArt", title = browserArt,
            editor = Ps2Editor.Choice(artLabels, { Ps2BrowserArt.mode.intValue }) { i -> Ps2BrowserArt.set(i) },
            value = { artLabels[Ps2BrowserArt.mode.intValue.coerceIn(0, artLabels.size - 1)] },
            description = str("memcard.info.body"),
            options = listOf(Ps2Option(str("memcard.info.title")) { controller.open(ps2CoversInfoNode()) }),
        ))
        // Its room's colour, and with Custom, the colour's red, green and blue.
        add(Ps2Node.Setting(
            key = "browser.color", title = colourTitle,
            editor = Ps2Editor.Choice(colourLabels, { Ps2BrowserColor.mode.intValue }) { i -> Ps2BrowserColor.set(i) },
            value = { colourLabels[Ps2BrowserColor.mode.intValue.coerceIn(0, colourLabels.size - 1)] },
        ))
        if (custom) for ((shift, label) in channels) add(Ps2Node.Setting(
            key = "browser.color.$shift", title = label,
            editor = Ps2Editor.Range(0f, 255f, 5f, { Ps2BrowserColor.channel(shift).toFloat() }, { Ps2BrowserColor.setChannel(shift, Math.round(it)) }, { "${Math.round(it)}" }),
            value = { "${Ps2BrowserColor.channel(shift)}" },
        ))
        // Where covers come from (#1086): typed on the keyboard; Triangle goes back to xlenore's.
        add(Ps2Node.Setting(
            key = "library.coverSource", title = str("covers.source"),
            editor = Ps2Editor.Text(
                get = { com.armsx2.CoverSource.custom.value },
                set = { v ->
                    if (com.armsx2.CoverSource.valid(v)) com.armsx2.CoverSource.set(v)
                    else controller.tell(I18n.get("covers.source.invalid"), error = true)
                },
            ),
            value = { com.armsx2.CoverSource.custom.value.ifEmpty { I18n.get("covers.source.default") } },
            description = str("covers.source.desc"),
            options = listOf(Ps2Option(str("covers.source.default")) { com.armsx2.CoverSource.set("") }),
        ))
        add(Ps2Node.Setting(
            key = "library.spin", title = motion,
            editor = Ps2Editor.Choice(spinLabels, { if (MemcardCovers.spin.value) 0 else 1 }) { i -> MemcardCovers.setSpin(i == 0) },
            value = { spinLabels[if (MemcardCovers.spin.value) 0 else 1] },
        ))
        add(Ps2Node.Setting(
            key = "library.sort", title = sortBy,
            editor = Ps2Editor.Choice(sortLabels, { home.state.value.sort.ordinal }) { i ->
                home.setSort(com.armsx2.ui.home.HomeSort.entries[i])
            },
            value = { sortLabels[home.state.value.sort.ordinal] },
        ))
        add(toggle("library.english", english, { EnglishTitles.enabled.value }) { EnglishTitles.set(it) })
        add(toggle("library.names", names, { com.armsx2.CustomNames.enabled.value }) { com.armsx2.CustomNames.set(it) })
        add(toggle("library.hidden", hidden, { HiddenGames.showHidden.value }) { home.setShowHidden(it) })
        add(toggle("library.arcade", arcadeOnly, { com.armsx2.ArcadeOnly.enabled.value }) { home.setArcadeOnly(it) })
        // The BIOS's own music (the main theme, System Configuration's), with its own switch and volume.
        add(toggle("library.music", music, { Ps2Music.enabled.value }) { Ps2Music.setEnabled(it) })
        if (Ps2Music.enabled.value) add(Ps2Node.Setting(
            key = "library.musicVolume", title = musicVolume,
            editor = Ps2Editor.Range(0f, 100f, 5f, { Ps2Music.volumePercent.intValue.toFloat() }, { Ps2Music.setVolume(Math.round(it)) }, { "${Math.round(it)}%" }),
            value = { "${Ps2Music.volumePercent.intValue}%" },
        ))
        add(Ps2Node.Action("library.rescan", rescan) { home.refresh() })
        if (home.state.value.recentGames.isNotEmpty()) {
            val clear = str("games.recent.clearAll")
            val confirm = str("games.recent.clearAll.message")
            add(Ps2Node.Action("library.clearRecents", clear) { controller.ask(confirm, yes = clear) { home.clearRecent() } })
        }
        add(Ps2Node.Action("memcards", cardsTitle) { Ps2Open.memoryCards(null) })
        add(Ps2Node.Action("states", statesTitle) { Ps2Open.saveStates(null) })
        add(online)
        add(museum)
        add(textures)
    }
}

/**
 * Version Information, as Triangle on the main menu shows it, laid out as the BIOS's beside the orbs
 * ([Ps2VersionView]): ARMSX2's own parts where the console lists its own (the console itself, the BIOS
 * it booted), and About.
 */
@Composable
internal fun ps2VersionNode(): Ps2Node.Folder {
    val context = LocalContext.current
    val version = remember {
        runCatching { context.packageManager.getPackageInfo(context.packageName, 0).versionName }.getOrNull().orEmpty()
    }
    val bios = remember { activeBiosFile(context)?.name.orEmpty() }
    val about = str("about.title")
    val title = str("ps2.version")
    val biosWord = str("ps2.bios")
    val consoleWord = str("ps2.console")
    return Ps2Node.Folder("version", title, layout = Ps2Layout.VERSION) {
        listOf(
            Ps2Node.Action("version.app", consoleWord, sub = "ARMSX2 $version") {},
            Ps2Node.Action("version.bios", biosWord, sub = bios) {},
            Ps2Node.Action(VERSION_ABOUT, about) { UiNavigator.navigate(AppRoute.About) },
        )
    }
}
