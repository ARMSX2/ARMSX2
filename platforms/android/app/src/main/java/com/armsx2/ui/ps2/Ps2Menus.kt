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
enum class Ps2Layout { LIST, GRID, DETAIL, ROWS, TEXT }

/** What a Browser item shows: a game's icon, a memory card, a save on a card, or a picture. */
sealed class Ps2Art {
    class Game(val game: GameInfo) : Ps2Art()
    class Card(val slot: Int, val file: File) : Ps2Art()
    class Save(val ref: MemcardCovers.SaveRef) : Ps2Art()

    /** A picture (a save state's screenshot, a badge, an avatar); [load] runs off the main thread. */
    class Image(val key: String, val load: suspend () -> android.graphics.Bitmap?) : Ps2Art()

    /** A folder or a file, as the file browser marks them. */
    object Dir : Ps2Art()
    object Doc : Ps2Art()

    /** A save's 3D icon, turning while chosen (the Icon Museum, Online Icons); [load] runs off the main thread. */
    class Icon(val key: String, val load: suspend () -> MemcardCovers.Loaded?) : Ps2Art()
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

/** "Memory Card (PS2)/1", as the console names a card in a slot. */
internal fun ps2CardName(slot: Int) = "${I18n.get("ps2.memoryCard")} (PS2)/$slot"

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
    val games = state.visibleGames
    val gameOptions = ps2GameOptionsOpener(home, controller, settings)
    val tab = Ps2Ui.browserTab
    return Ps2Node.Folder("browser", str("ps2.browser"), layout = Ps2Layout.GRID) {
        if (tab == 1) cardNodes else games.map { game ->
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
    val dates = remember { java.text.DateFormat.getDateTimeInstance(java.text.DateFormat.MEDIUM, java.text.DateFormat.SHORT) }

    /** Runs a change to the cards with the console's progress and its word on how it went. */
    fun change(busy: String, done: String, target: Ps2Art.Card, work: () -> Ps2Saves.Result, after: () -> Unit) {
        val p = c.startProgress(busy)
        scope.launch {
            val r = withContext(Dispatchers.IO) { work() }
            c.finish(p)
            when (r) {
                Ps2Saves.Result.OK -> { after(); c.tell(done, error = false) }
                Ps2Saves.Result.NO_SPACE -> c.tell(I18n.get("ps2.noSpace").format(ps2CardName(target.slot)))
                Ps2Saves.Result.EXISTS -> c.tell(I18n.get("ps2.exists").format(ps2CardName(target.slot)))
                Ps2Saves.Result.UNFORMATTED -> c.tell(I18n.get("ps2.unformatted").format(ps2CardName(target.slot)))
                Ps2Saves.Result.UNSUPPORTED -> c.tell(I18n.get("ps2.cardUnsupported"))
                Ps2Saves.Result.FAILED -> c.tell(I18n.get("ps2.saveFailed"))
            }
        }
    }

    return Ps2Node.Folder(
        "card${card.slot}", ps2CardName(card.slot),
        layout = Ps2Layout.GRID, art = card, live = true,
    ) {
        saves.orEmpty().map { ref ->
            val title = ref.title.ifBlank { ref.folder }
            val key = "save:${ref.card.name}/${ref.folder}"
            Ps2Node.Folder(key, title, sub = ref.serial ?: dates.format(java.util.Date(ref.modified)), layout = Ps2Layout.DETAIL, art = Ps2Art.Save(ref)) {
                buildList {
                    if (other != null) add(Ps2Node.Action("$key/copy", copyWord, sub = ps2CardName(other.slot)) {
                        c.ask(I18n.get("ps2.copyAsk").format(ps2CardName(other.slot))) {
                            change(I18n.get("ps2.copying"), I18n.get("ps2.copied"), other, { Ps2Saves.copy(context, card.file, ref.folder, other.file) }) {}
                        }
                    })
                    add(Ps2Node.Action("$key/delete", deleteWord) {
                        c.ask(I18n.get("ps2.deleteAsk")) {
                            change(I18n.get("ps2.deleting"), I18n.get("ps2.deleted"), card, { Ps2Saves.delete(context, card.file, ref.folder) }) {
                                // Back to the card's saves, the one deleted gone from them.
                                c.closeTo(c.levels.size - 1)
                            }
                        }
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
            actions += Ps2Node.Action("coverregion", I18n.get("games.overflow.coverRegion"), sub = coverRegionName(serial)) {
                // Library -> Disc -> USA -> EUR -> Japan -> Library, as the library's menu cycles it.
                val pinned = CoverRegionIndex.regionFor(serial)
                val next = when (pinned) { null -> 0; 3 -> null; else -> pinned + 1 }
                CoverRegionIndex.setFor(serial, next)
                if (next != null && next != 0) CoverRegionIndex.ensureBuilt(context)
            }
        }
        actions += Ps2Node.Action("pin", I18n.get("games.addToHome")) {
            scope.launch {
                if (!HomeShortcuts.pin(context, game)) controller.tell(I18n.get("games.addToHome.unsupported"))
            }
        }
        // No Remove from Recently Played: PS2 Mode has no Recently Played row to take a game from.
        val isElf = game.uri.toString().endsWith(".elf", ignoreCase = true) || game.extension.equals("ELF", ignoreCase = true)
        if (!isElf && game.extension != com.armsx2.arcade.Arcade.BADGE) {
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

/** Library -> Disc -> USA -> EUR -> Japan, the cover region pinned for [serial]. */
private fun coverRegionName(serial: String): String = I18n.get(
    when (CoverRegionIndex.regionFor(serial)) {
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

/** Whether a game has save states, read once per serial while PS2 Mode is up. */
private object SaveCatalogCache {
    private val known = HashMap<String, Boolean>()
    fun hasSaves(context: Context, serial: String?): Boolean {
        val key = serial.orEmpty()
        return known.getOrPut(key) { runCatching { com.armsx2.ui.saves.SaveCatalog.hasSaves(context, serial) }.getOrDefault(false) }
    }
}

/**
 * The settings tabs PS2 Mode lists: each composed out of sight while its list is open, so its rows
 * save as they do on the settings screen, in the same scope. [game] null is the global settings.
 */
@Composable
internal fun ps2SettingsTabs(settings: SettingsViewModel, game: GameInfo?): List<Ps2Node> {
    val (on, off) = ps2OnOff()
    val collectors = remember(game?.uri, on, off) { HashMap<SettingsCategory, Ps2Collector>() }
    fun tab(category: SettingsCategory, title: String): Ps2Node {
        val collector = collectors.getOrPut(category) { Ps2Collector(on, off) }
        return Ps2Node.Folder(
            key = "tab.${category.name}",
            title = title, live = true,
            host = {
                androidx.compose.runtime.CompositionLocalProvider(LocalPs2Collector provides collector) {
                    ps2TabContent(category, settings)
                }
            },
        ) { collector.nodes }
    }
    val categories = buildList {
        if (game == null) add(SettingsCategory.General) else add(SettingsCategory.Info)
        add(SettingsCategory.Performance)
        add(SettingsCategory.Graphics)
        add(SettingsCategory.Audio)
        add(SettingsCategory.Controls)
        add(SettingsCategory.Hotkeys)
        add(SettingsCategory.Network)
        add(SettingsCategory.OnScreen)
        add(SettingsCategory.Skins)
        add(SettingsCategory.Advanced)
        add(SettingsCategory.Patches)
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
    val tabs = ps2SettingsTabs(settings, game)
    val title = str("action.settings")
    return { g ->
        game = g
        settings.load(SettingsCategory.Performance, g)
        controller.open(
            Ps2Node.Folder(
                "gamesettings:${g.uri}", title, sub = g.displayTitle(EnglishTitles.enabled.value),
                onClose = { game = null; settings.load(SettingsCategory.General, null) },
            ) { tabs },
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
    val tabs = ps2SettingsTabs(settings, null)
    val library = ps2LibraryNode(home)
    val cards = ps2MemoryCardsOpener(c)
    val states = ps2SaveStatesOpener(c)
    val bios = ps2BiosOpener(c)
    val patches = ps2PatchesOpener(c)
    val controls = ps2ControlsNode(c)
    val arcade = ps2ArcadeNode(c) { bios(null) }
    val launch = ps2LaunchGameAction()
    val exit = ps2ExitAppAction(c)
    val textures = ps2TexturesNode(c)
    val ra = ps2AchievementsNode(c)
    val friends = ps2FriendsNode()
    val remotePlay = ps2RemotePlayNode(c)
    val news = ps2NewsNode()
    val about = ps2AboutNode()
    val report = ps2ReportAction(c)
    val gameSettings = ps2GameSettingsOpener(c, settings)
    Ps2Open.memoryCards = cards
    Ps2Open.saveStates = states
    Ps2Open.bios = bios
    Ps2Open.patches = patches
    // A sysconf item by its key (the routes the app navigates to land here).
    Ps2Open.node = { key ->
        (c.roots.getOrNull(1) as? Ps2Node.Folder)?.children()?.firstOrNull { it.key == key }?.let { c.open(it) }
    }
    Ps2Open.settings = { category, game -> if (game == null) Ps2Open.node("tab.${category.name}") else gameSettings(game) }
    val biosTitle = str("setup.step.bios.title")
    val cardsTitle = str("memcard.title")
    val statesTitle = str("savestate.title.loadManage")
    val patchesTitle = str("patches.dialog.patchesAndCheats")
    val bootBios = str("bios.boot.title")
    val screens = listOf(
        Ps2Node.Action("bios", biosTitle) { bios(null) },
        Ps2Node.Action("memcards", cardsTitle) { cards(null) },
        Ps2Node.Action("states", statesTitle) { states(null) },
        controls,
        Ps2Node.Action("patches", patchesTitle) { patches(null) },
        textures,
        arcade,
        ra,
        friends,
        remotePlay,
        news,
        ps2LanguageNode(),
        about,
        report,
        Ps2Node.Action("bootbios", bootBios) { com.armsx2.runtime.MainActivityRuntime.startBios() },
        launch,
        exit,
    )
    return Ps2Node.Folder("sysconf", str("ps2.sysconf")) { listOf(library) + tabs + screens }
}

/**
 * The library's own options, as its menu has them: scanning the folders again, the order, the
 * titles shown, hidden and arcade-only games, how icons move, and the icon screens. How the
 * regular library looks (cover style, covers' region, its background) is left to it.
 */
@Composable
private fun ps2LibraryNode(home: HomeViewModel): Ps2Node.Folder {
    val (on, off) = ps2OnOff()
    val titles = {
        home.state.value.allGames.mapNotNull { g ->
            g.serial?.uppercase()?.let { it to g.displayTitle(EnglishTitles.enabled.value) }
        }.toMap()
    }
    val museum = ps2MuseumNode(titles)
    val online = ps2OnlineIconsNode(Ps2Ui.controller) { titles().keys }
    fun toggle(key: String, title: String, get: () -> Boolean, set: (Boolean) -> Unit) = Ps2Node.Setting(
        key = key, title = title,
        editor = Ps2Editor.Toggle(get, set),
        value = { if (get()) on else off },
    )
    val sortBy = str("textures.online.sort.label")
    val sortLabels = listOf(str("games.overflow.sortTitle"), str("games.overflow.sortRecent"))
    val spinLabels = listOf(str("games.overflow.iconMotion.spin"), str("games.overflow.iconMotion.noSpin"))
    val artLabels = listOf(str("ps2.browserArt.icons"), str("ps2.browserArt.covers2d"), str("ps2.browserArt.covers3d"))
    val nodes = listOf(
        Ps2Node.Action("library.rescan", str("games.card.rescanRomsFolder")) { home.refresh() },
        Ps2Node.Setting(
            key = "library.sort", title = sortBy,
            editor = Ps2Editor.Choice(sortLabels, { if (home.state.value.sort == com.armsx2.ui.home.HomeSort.RecentlyPlayed) 1 else 0 }) { i ->
                home.setSort(if (i == 1) com.armsx2.ui.home.HomeSort.RecentlyPlayed else com.armsx2.ui.home.HomeSort.Title)
            },
            value = { sortLabels[if (home.state.value.sort == com.armsx2.ui.home.HomeSort.RecentlyPlayed) 1 else 0] },
        ),
        toggle("library.english", str("games.overflow.englishTitles"), { EnglishTitles.enabled.value }) { EnglishTitles.set(it) },
        toggle("library.names", str("games.overflow.customNames"), { com.armsx2.CustomNames.enabled.value }) { com.armsx2.CustomNames.set(it) },
        toggle("library.hidden", str("games.overflow.showHidden"), { HiddenGames.showHidden.value }) { home.setShowHidden(it) },
        toggle("library.arcade", str("games.overflow.arcadeOnly"), { com.armsx2.ArcadeOnly.enabled.value }) { home.setArcadeOnly(it) },
        Ps2Node.Setting(
            key = "library.spin", title = str("games.overflow.iconMotion"),
            editor = Ps2Editor.Choice(spinLabels, { if (MemcardCovers.spin.value) 0 else 1 }) { i -> MemcardCovers.setSpin(i == 0) },
            value = { spinLabels[if (MemcardCovers.spin.value) 0 else 1] },
        ),
        // The BIOS's own music (the main theme, System Configuration's), with its own switch and volume.
        toggle("library.music", str("ps2.music"), { Ps2Music.enabled.value }) { Ps2Music.setEnabled(it) },
        Ps2Node.Setting(
            key = "library.musicVolume", title = str("ps2.musicVolume"),
            editor = Ps2Editor.Range(0f, 100f, 5f, { Ps2Music.volumePercent.intValue.toFloat() }, { Ps2Music.setVolume(Math.round(it)) }, { "${Math.round(it)}%" }),
            value = { "${Ps2Music.volumePercent.intValue}%" },
        ),
        // What the Browser shows each game by: its memory card icon, or its cover, flat or as a case.
        Ps2Node.Setting(
            key = "library.browserArt", title = str("ps2.browserArt"),
            editor = Ps2Editor.Choice(artLabels, { Ps2BrowserArt.mode.intValue }) { i -> Ps2BrowserArt.set(i) },
            value = { artLabels[Ps2BrowserArt.mode.intValue.coerceIn(0, artLabels.size - 1)] },
        ),
        online,
        museum,
        ps2CoversInfoNode(),
    )
    return Ps2Node.Folder("library", str("games.section.library")) { nodes }
}

/**
 * Version Information, as Triangle on the main menu shows it: ARMSX2's version where the console
 * lists its own parts, the BIOS it booted, and About.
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
    return Ps2Node.Folder("version", title) {
        listOf(
            Ps2Node.Action("version.app", "ARMSX2", sub = version) {},
            Ps2Node.Action("version.bios", biosWord, sub = bios) {},
            Ps2Node.Action("version.about", about) { UiNavigator.navigate(AppRoute.About) },
        )
    }
}
