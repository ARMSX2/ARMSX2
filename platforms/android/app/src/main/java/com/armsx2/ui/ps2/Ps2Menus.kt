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

/** How a list is laid out: System Configuration's one item at a time, the Browser's rows of icons, or an item's detail. */
enum class Ps2Layout { LIST, GRID, DETAIL }

/** What a Browser item shows: a game's icon, a memory card, or a save on a card. */
sealed class Ps2Art {
    class Game(val game: GameInfo) : Ps2Art()
    class Card(val slot: Int, val file: File) : Ps2Art()
    class Save(val ref: MemcardCovers.SaveRef) : Ps2Art()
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
    LaunchedEffect(Unit) { cards.value = withContext(Dispatchers.IO) { ps2SlotCards(context) } }
    val cardNodes = cards.value.map { card -> ps2CardNode(card) }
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

/** A memory card in the Browser: opens to its saves, newest first, each by its icon. */
@Composable
private fun ps2CardNode(card: Ps2Art.Card): Ps2Node.Folder {
    val context = LocalContext.current
    val saves by produceState<List<MemcardCovers.SaveRef>?>(null, card.file) {
        value = withContext(Dispatchers.IO) {
            runCatching { MemcardCovers.allSaves(context).filter { it.card == card.file } }.getOrDefault(emptyList())
        }
    }
    return Ps2Node.Folder(
        "card${card.slot}", ps2CardName(card.slot),
        layout = Ps2Layout.GRID, art = card, live = true,
    ) {
        saves.orEmpty().map { ref ->
            Ps2Node.Action("save:${ref.card.name}/${ref.folder}", ref.title.ifBlank { ref.folder }, sub = ref.serial, art = Ps2Art.Save(ref)) {}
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
    var elfFor by remember { mutableStateOf<GameInfo?>(null) }
    var quickLoadFor by remember { mutableStateOf<GameInfo?>(null) }
    val picker = androidx.activity.compose.rememberLauncherForActivityResult(
        androidx.activity.result.contract.ActivityResultContracts.OpenDocument(),
    ) { picked ->
        val elf = elfFor
        val iso = quickLoadFor
        elfFor = null
        quickLoadFor = null
        if (picked == null) return@rememberLauncherForActivityResult
        if (elf != null) {
            runCatching {
                context.contentResolver.takePersistableUriPermission(picked, android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            val ok = runCatching { kr.co.iefriends.pcsx2.NativeApp.setElfDiscOverride(elf.uri.toString(), picked.toString()) }.getOrDefault(false)
            controller.tell(I18n.get(if (ok) "games.elfDisc.set" else "games.elfDisc.failed"), error = !ok)
        } else if (iso != null) {
            controller.tell(I18n.get("games.quickLoad.working"), error = false)
            scope.launch {
                val outcome = withContext(Dispatchers.IO) { QuickLoadSetup.run(context, iso, picked) }
                controller.tell(outcome, error = false)
                home.refresh()
            }
        }
    }
    val gameSettings = ps2GameSettingsOpener(controller, settings)
    return { game ->
        val forceEn = EnglishTitles.enabled.value
        val title = game.displayTitle(forceEn)
        val actions = ArrayList<Ps2Node>()
        actions += Ps2Node.Action("play", I18n.get("action.play")) { home.launch(game) }
        if (SaveCatalogCache.hasSaves(context, game.serial)) {
            actions += Ps2Node.Action("loadstate", I18n.get("games.loadState")) {
                UiNavigator.navigate(AppRoute.SaveManager(focusSerial = game.serial))
            }
        }
        actions += Ps2Node.Action("settings", I18n.get("action.settings")) { gameSettings(game) }
        actions += Ps2Node.Action("bios", I18n.get("bios.perGame.menu")) { UiNavigator.navigate(AppRoute.BiosManager(game)) }
        actions += Ps2Node.Action("memcard", I18n.get("memcard.perGame.menu")) { UiNavigator.navigate(AppRoute.MemoryCardManager(game)) }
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
        if (home.state.value.recentGames.any { it.uri == game.uri }) {
            actions += Ps2Node.Action("recent", I18n.get("games.removeRecent")) {
                home.removeFromRecent(game)
                controller.back()
            }
        }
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
                    quickLoadFor = game
                    picker.launch(arrayOf("*/*"))
                }
            }
        }
        if (isElf) {
            actions += Ps2Node.Action("elfdisc", I18n.get("games.elfDisc")) {
                elfFor = game
                picker.launch(arrayOf("*/*"))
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
    return categories.map { c -> tab(c, categoryTitle(c)) }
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
 * System Configuration: every settings tab, then every screen of the app's own, as the regular UI's
 * drawer and settings have them. A screen that is more than a list opens as itself, in a panel.
 */
@Composable
internal fun ps2SysconfNode(settings: SettingsViewModel, home: HomeViewModel): Ps2Node.Folder {
    val tabs = ps2SettingsTabs(settings, null)
    val library = ps2LibraryNode(home)
    fun screen(key: String, title: String, route: AppRoute) = Ps2Node.Action(key, title) { UiNavigator.navigate(route) }
    val screens = listOf(
        screen("bios", str("setup.step.bios.title"), AppRoute.BiosManager()),
        screen("memcards", str("memcard.title"), AppRoute.MemoryCardManager()),
        screen("states", str("savestate.title.loadManage"), AppRoute.SaveManager()),
        screen("controllers", str("tab.controls"), AppRoute.ControllerManager),
        screen("patches", str("patches.dialog.patchesAndCheats"), AppRoute.PatchManager),
        screen("textures", str("renderer.section.texturePacks"), AppRoute.TextureManager),
        screen("arcade", str("arcade.title"), AppRoute.Arcade),
        screen("ra", str("ra.title"), AppRoute.Achievements),
        screen("friends", str("friends.title"), AppRoute.Friends),
        screen("remoteplay", str("remoteplay.title"), AppRoute.RemotePlay),
        screen("news", str("news.title"), AppRoute.News),
        screen("language", str("app.language"), AppRoute.Language),
        screen("about", str("about.title"), AppRoute.About),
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
    fun toggle(key: String, title: String, get: () -> Boolean, set: (Boolean) -> Unit) = Ps2Node.Setting(
        key = key, title = title,
        editor = Ps2Editor.Toggle(get, set),
        value = { if (get()) on else off },
    )
    val sortBy = str("textures.online.sort.label")
    val sortLabels = listOf(str("games.overflow.sortTitle"), str("games.overflow.sortRecent"))
    val spinLabels = listOf(str("games.overflow.iconMotion.spin"), str("games.overflow.iconMotion.noSpin"))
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
        Ps2Node.Action("library.online", str("games.overflow.onlineIcons")) { com.armsx2.ui.home.MemcardIconViewerState.online.value = true },
        Ps2Node.Action("library.museum", str("games.overflow.iconViewer")) { com.armsx2.ui.home.MemcardIconViewerState.open.value = true },
        Ps2Node.Action("library.coversInfo", str("games.overflow.memcardInfo")) { com.armsx2.ui.home.MemcardIconViewerState.info.value = true },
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
