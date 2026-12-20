package com.armsx2.ui.ps2

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.viewmodel.compose.viewModel
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.remoteplay.RemotePlayHost
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.emulation.EmulationMenuTab
import com.armsx2.ui.emulation.EmulationMenuViewModel
import com.armsx2.ui.home.HomeViewModel
import com.armsx2.ui.settingshub.SettingsViewModel
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kr.co.iefriends.pcsx2.NativeApp
import java.io.File

/** PS2 Mode's in-game menu is up: it takes the pad while the game waits behind it. */
object Ps2InGame {
    val open = mutableStateOf(false)

    private const val BARE_KEY = "ps2.ingame.transparent"

    /** Transparent: the menu over the paused game with no background of its own (its icon, names and rows stay). */
    val bare = mutableStateOf(runCatching { MainActivityRuntime.prefs.getBoolean(BARE_KEY, false) }.getOrDefault(false))

    fun setBare(on: Boolean) {
        bare.value = on
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(BARE_KEY, on).apply() }
    }

    /** True while the menu is up with Transparent on: the rooms and backdrops it would draw are left out. */
    val bareNow: Boolean get() = open.value && bare.value

    private const val ICON_KEY = "ps2.ingame.icon"

    /** Icon: the game's memory card icon on the menu's pages, or none (the rows keep their places). */
    val icon = mutableStateOf(runCatching { MainActivityRuntime.prefs.getBoolean(ICON_KEY, true) }.getOrDefault(true))

    fun setIcon(on: Boolean) {
        icon.value = on
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(ICON_KEY, on).apply() }
    }

    /** Whether a page shows the game's icon: always outside the menu, inside it as Icon says. */
    val showsIcon: Boolean get() = !open.value || icon.value

    /**
     * While the in-game menu is up: opens PS2 Mode's own list for one of the app's in-game screens
     * (a quick-menu row asking for Settings, Memory Cards, Patches and the like), so the menu stays
     * PS2 Mode's own; true when it did.
     */
    @Volatile var route: ((com.armsx2.ui.InGameScreen) -> Boolean)? = null

    /**
     * Where the menu was left, list by list (key and chosen row), for the game it was left in: it
     * opens there again, as long as the same game is running.
     */
    internal var lastPath: List<Pair<String, Int>> = emptyList()

    /** Bumped when a state is saved or deleted from the menu: the slot lists read their slots again. */
    internal val slotRevision = androidx.compose.runtime.mutableIntStateOf(0)
    internal var lastGame: String? = null

    /**
     * Back (the system's button or gesture) while the menu is up: a question, the options or a value
     * being changed close as Circle closes them; otherwise the whole menu closes where it is, as
     * Start closes it, and opens there again. Circle (B) still steps out a list at a time.
     */
    fun backKey() {
        val c = Ps2Ui.controller
        if (c.dialog != null || c.options != null || c.editing != null || c.progress != null || c.cardTask != null) Ps2Input.dispatch(Ps2Button.CIRCLE)
        else com.armsx2.ui.InGameOverlay.toggle()
    }
}

private const val ROOT_KEY = "ingame"

/** Where the game's icon ends on the in-game menu's lists (frame x). */
private const val IN_GAME_ICON_RIGHT = 134f

/**
 * The quick menu as PS2 Mode shows it over a paused game: the game's memory card icon large at the
 * left, as the Browser shows a game's detail, and what can be done at the right: resume, save and
 * load states (each slot with its picture), fast forward, restart, the disc, the quick menu's own
 * tabs (graphics, fixes, performance, controls, options, the on-screen display), achievements,
 * friends and hosting Remote Play, the game's own settings, all of System Configuration, a GS dump,
 * a problem report, an arcade cabinet's buttons, and closing the game. Circle backs out a list at a
 * time; from the first it resumes the game.
 */
@Composable
internal fun Ps2InGameMenu() {
    val vm: EmulationMenuViewModel = viewModel()
    val home: HomeViewModel = viewModel()
    val settings: SettingsViewModel = viewModel()
    val c = Ps2Ui.controller
    val context = LocalContext.current
    LaunchedEffect(Unit) { Ps2Assets.load(context) }
    LaunchedEffect(Unit) { vm.load(null) }
    // Back (the system's gesture or button) closes the menu where it is ([Ps2InGame.backKey]).
    androidx.activity.compose.BackHandler(enabled = true) { Ps2InGame.backKey() }
    // The lists PS2 Mode had open before the game, kept for when it ends.
    DisposableEffect(Unit) {
        val kept = c.levels.toList()
        c.levels.clear()
        c.dialog = null
        c.options = null
        c.editing = null
        c.cardTask = null
        Ps2InGame.open.value = true
        onDispose {
            Ps2InGame.open.value = false
            // What the menu had open is closed as Back closes it: a question still asked is answered
            // no, and each list's own way out runs (a game's own settings put every game's back, so
            // later changes are not saved to that game).
            val asked = c.dialog
            c.dialog = null
            asked?.onDismiss?.invoke()
            c.options = null
            c.editing = null
            c.progress = null
            c.cardTask = null
            for (level in c.levels.asReversed().toList()) (level.node as? Ps2Node.Folder)?.onClose?.invoke()
            c.levels.clear()
            c.levels.addAll(kept)
        }
    }
    val game = MainActivityRuntime.currentGame.value
    val title = game?.displayTitle(com.armsx2.EnglishTitles.enabled.value) ?: str("games.info.inGameMenu.title")
    val sysconf = ps2SysconfNode(settings, home)
    val gameSettings = ps2GameSettingsOpener(c, settings)
    val ra = ps2AchievementsNode(c, home)
    val friends = ps2FriendsNode()
    val hosting = ps2HostingNode(c)
    val saveNode = ps2SaveSlotsNode(c, vm, save = true)
    val loadNode = ps2SaveSlotsNode(c, vm, save = false)
    val arcade = com.armsx2.ui.emulation.ps2ArcadeActions(vm)
    val cards = ps2MemoryCardsOpener(c)
    val patches = ps2PatchesOpener(c)
    val controls = ps2ControlsNode(c)
    val textures = ps2TexturesNode(c)
    val settingTabs = ps2SettingsTabs(settings, game)
    val picker = rememberPs2Picker()
    val (on, off) = ps2OnOff()
    // The disc chooser, when the library holds the game's other discs.
    val discs = com.armsx2.ui.emulation.DiscSwap.choices.value
    if (discs != null) {
        Ps2PickList(
            "discs", str("action.swapDisc"),
            discs.map { g ->
                com.armsx2.ui.emulation.DiscSwap.label(g) to com.armsx2.ui.emulation.DiscSwap.inDrive(g)
            } + (str("swapDisc.browse") to false),
            onPick = { i ->
                val g = discs.getOrNull(i)
                if (g != null) com.armsx2.ui.emulation.DiscSwap.choose(g) else {
                    com.armsx2.ui.emulation.DiscSwap.close()
                    picker.file(I18n.get("action.swapDisc")) { uri -> MainActivityRuntime.swapDiscTo(Ps2Picker.pathOf(context, uri) ?: uri.toString()) }
                }
            },
            onDismiss = { com.armsx2.ui.emulation.DiscSwap.close() },
        )
    }

    fun tab(t: EmulationMenuTab): Ps2Node.Folder {
        val collector = Ps2Collector(on, off)
        return Ps2Node.Folder(
            "ingame.tab.${t.name}", I18n.get(t.titleKey), live = true,
            host = {
                androidx.compose.runtime.CompositionLocalProvider(LocalPs2Collector provides collector) {
                    com.armsx2.ui.emulation.Ps2PauseTab(t, vm)
                }
            },
        ) { collector.nodes }
    }
    // The quick menu's tabs but its Settings one (volume, patches, cards, a few switches): all of
    // that is in System Configuration here, the one way into the settings.
    val tabs = remember(on, off) { listOf(EmulationMenuTab.Graphics, EmulationMenuTab.Fixes, EmulationMenuTab.Performance, EmulationMenuTab.Controls).map { tab(it) } }
    val onScreen = remember(on, off) {
        val collector = Ps2Collector(on, off)
        Ps2Node.Folder(
            "ingame.onscreen", I18n.get("tab.overlay"), live = true,
            host = {
                androidx.compose.runtime.CompositionLocalProvider(LocalPs2Collector provides collector) {
                    com.armsx2.ui.emulation.Ps2PauseTab(EmulationMenuTab.Session, vm)
                }
            },
        ) { collector.nodes }
    }
    val resumeWord = str("action.resume")
    val ffWord = str("action.fastForward")
    val restartWord = str("memcard.restart")
    val transparentWord = str("ps2.ingame.transparent")
    val iconWord = str("ps2.ingame.icon")
    val restartAsk = str("action.reset")
    val swapWord = str("action.swapDisc")
    val gsDumpWord = str("renderer.gsDump.label")
    val gsDumpQueued = str("gsdump.quick.queued")
    val reportWord = str("bugreport.menu.title")
    val thisGameWord = str("ps2.thisGame")
    val allGamesWord = str("games.section.allGames")
    val closeWord = str("action.close")
    val closeAsk = str("games.toolbar.exit")
    val sysconfWord = str("ps2.sysconf")
    val root = Ps2Node.Folder(ROOT_KEY, title, sub = game?.serial, layout = Ps2Layout.DETAIL, art = game?.let { Ps2Art.Game(it) }, live = true) {
        // The quick menu's first tab, in the order the player has given it there (Arrange): its rows
        // by the same keys, Load / Manage Saves as PS2 Mode's two lists, the on-screen card as its list.
        val rows = LinkedHashMap<String, List<Ps2Node>>()
        rows["resume"] = listOf(Ps2Node.Action("ingame.resume", resumeWord) { vm.resumeImmediately() })
        rows["fastForward"] = listOf(Ps2Node.Action("ingame.ff", ffWord, sub = if (MainActivityRuntime.fastForwardToggleActive) on else off) {
            MainActivityRuntime.instance?.toggleFastForward()
            vm.resumeImmediately()
        })
        rows["restart"] = listOf(Ps2Node.Action("ingame.restart", restartWord) { c.ask("$restartWord?", yes = restartAsk) { MainActivityRuntime.restart() } })
        // Under Restart (a row added after one keeps to it in an arranged order): the menu's background off or on.
        rows["transparent"] = listOf(Ps2Node.Action("ingame.transparent", transparentWord, sub = if (Ps2InGame.bare.value) on else off) { Ps2InGame.setBare(!Ps2InGame.bare.value) })
        rows["icon"] = listOf(Ps2Node.Action("ingame.icon", iconWord, sub = if (Ps2InGame.icon.value) on else off) { Ps2InGame.setIcon(!Ps2InGame.icon.value) })
        rows["swapDisc"] = listOf(Ps2Node.Action("ingame.disc", swapWord) { com.armsx2.ui.emulation.DiscSwap.open() })
        rows["gsDump"] = listOf(Ps2Node.Action("ingame.gsdump", gsDumpWord) {
            com.armsx2.ui.bugreport.askGsDumpChoice {
                runCatching { NativeApp.captureGsDump(1) }
                Ps2Notices.show(gsDumpQueued, long = true)
                vm.resumeImmediately()
            }
        })
        rows["bugReport"] = listOf(Ps2Node.Action("ingame.report", reportWord) { com.armsx2.ui.bugreport.BugReportFlow.openInGame(context) })
        for (a in arcade) rows[a.key.removePrefix("pause.action.")] = listOf(a)
        com.armsx2.arcade.ArcadeCards.ps2Node(
            ask = { title, message, yes -> c.ask("$title\n$message", yes = I18n.get("action.delete"), onYes = yes) },
            notify = { Ps2Notices.show(it, long = true) },
            done = { key -> if (c.levels.lastOrNull()?.node?.key == key) c.closeTo(c.levels.size - 1) },
        )?.let { rows["arcadeCards"] = listOf(it) }
        rows["close"] = listOf(Ps2Node.Action("ingame.close", closeWord, sub = title) { c.ask("$closeAsk?\n$title", yes = closeWord) { MainActivityRuntime.closeGame() } })
        rows["card.saveSlots"] = listOf(saveNode, loadNode)
        rows["card.onScreen"] = listOf(onScreen)
        buildList {
            for (key in com.armsx2.ui.emulation.SessionOrder.ordered(rows.keys.toList())) rows[key]?.let { addAll(it) }
            // Then the quick menu's other tabs, and PS2 Mode's own lists.
            addAll(tabs)
            add(ra)
            add(friends)
            add(hosting)
            // One way into the settings, as the console has one: this game's, or every game's.
            add(
                if (game == null) Ps2Node.Folder("ingame.sysconf", sysconfWord) { sysconf.children() }
                else Ps2Node.Folder("ingame.sysconf", sysconfWord, sub = game.serial) {
                    listOf(
                        Ps2Node.Action("ingame.sysconf.game", thisGameWord, sub = title) { gameSettings(game) },
                        Ps2Node.Folder("ingame.sysconf.all", allGamesWord) { sysconf.children() },
                    )
                },
            )
        }
    }
    // The quick menu's rows that open one of the app's screens open PS2 Mode's own list instead.
    androidx.compose.runtime.SideEffect {
        Ps2InGame.route = { screen ->
            fun tabNode(key: String) = settingTabs.firstOrNull { it.key == key }
            when (screen) {
                com.armsx2.ui.InGameScreen.Settings -> { if (game != null) gameSettings(game) else c.open(sysconf); true }
                com.armsx2.ui.InGameScreen.Achievements -> { c.open(ra); true }
                com.armsx2.ui.InGameScreen.Memcard -> { cards(game); true }
                com.armsx2.ui.InGameScreen.Patches -> { patches(game); true }
                com.armsx2.ui.InGameScreen.Controls, com.armsx2.ui.InGameScreen.ControllerPreview -> { c.open(controls); true }
                com.armsx2.ui.InGameScreen.Textures -> { c.open(textures); true }
                com.armsx2.ui.InGameScreen.SaveState -> { c.open(saveNode); true }
                com.armsx2.ui.InGameScreen.LoadState -> { c.open(loadNode); true }
                com.armsx2.ui.InGameScreen.Hotkeys -> tabNode("tab.Hotkeys")?.let { c.open(it); true } ?: false
                com.armsx2.ui.InGameScreen.Skins -> tabNode("tab.Skins")?.let { c.open(it); true } ?: false
            }
        }
    }
    DisposableEffect(Unit) { onDispose { Ps2InGame.route = null } }
    // The menu's own music, the BIOS's main theme, from its BIOS.
    LaunchedEffect(Unit) { activeBiosFile(context)?.let { Ps2Music.setBios(it) } }
    // The first list opens with the menu, where it was left in this game; closing it (Circle)
    // resumes the game.
    val opened = remember { booleanArrayOf(false) }
    val gameKey = game?.uri?.toString()
    LaunchedEffect(Unit) {
        c.roots = listOf(root)
        c.open(root, silent = true)
        val path = if (Ps2InGame.lastGame == gameKey) Ps2InGame.lastPath else emptyList()
        // Each list after the first is found by its key in the one before; the walk stops at the
        // first that is not there any more (a list that only shows in some states).
        for ((depth, step) in path.withIndex()) {
            val level = c.levels.getOrNull(depth) ?: break
            if (level.node.key != step.first) break
            // A settings tab's rows arrive as its tab is composed, a frame or two after it opens.
            var wait = 0
            while (level.children.isEmpty() && wait++ < 30) androidx.compose.runtime.withFrameNanos { }
            level.focus = step.second.coerceIn(0, (level.children.size - 1).coerceAtLeast(0))
            val next = path.getOrNull(depth + 1) ?: break
            val child = level.children.firstOrNull { it.key == next.first } as? Ps2Node.Folder ?: break
            c.open(child, silent = true)
            if (c.levels.size != depth + 2) break
        }
        opened[0] = true
    }
    // Where the menu is, kept as it moves.
    androidx.compose.runtime.SideEffect {
        if (opened[0] && c.levels.firstOrNull()?.node?.key == ROOT_KEY) {
            Ps2InGame.lastPath = c.levels.map { it.node.key to it.focus }
            Ps2InGame.lastGame = gameKey
        }
    }
    LaunchedEffect(c.levels.size) {
        if (opened[0] && c.levels.isEmpty()) vm.resumeImmediately()
    }
    c.roots = listOf(root)
    Ps2Layers(inGame = true) {
        for (level in c.levels) (level.node as? Ps2Node.Folder)?.host?.let { host -> key(level.node.key) { Ps2HiddenHost { host() } } }
        val font = Ps2Assets.font.value
        // Only the menu's own lists: until its first is open, what PS2 Mode had open before the
        // game (the Browser) is not shown for a frame.
        val level = c.levels.lastOrNull()?.takeIf { c.levels.firstOrNull()?.node?.key == ROOT_KEY }
        // The whole screen is the menu's, every list on the same backdrop: the game's own icon
        // colours, as the Icon Museum shows an icon, else the Browser's dimmed room.
        Canvas(Modifier.fillMaxSize()) { if (!Ps2InGame.bareNow) drawRect(Color.Black) }
        if (font != null && level != null) {
            val folder = level.node as? Ps2Node.Folder
            Ps2FrameBox { unit, _, _ ->
                Box(Modifier.fillMaxSize()) {
                    if (folder?.layout != Ps2Layout.DETAIL) Ps2RoomBackdrop(game?.let { Ps2Art.Game(it) }, unit)
                    when (folder?.layout) {
                        Ps2Layout.GRID -> Ps2GridView(font, unit, level, folder)
                        Ps2Layout.DETAIL -> if (folder.art is Ps2Art.Save) Ps2SavePageView(font, unit, level, folder) else Ps2DetailView(font, unit, level, folder)
                        Ps2Layout.TEXT -> Ps2TextView(font, unit, level, folder)
                        else -> {
                            // The game's icon stays on every list opened from the first page, smaller
                            // at the left edge, and the rows' names keep to the right of it.
                            Ps2RowsView(
                                font, unit, level, folder ?: Ps2Node.Folder(level.node.key, level.node.title) { emptyList() },
                                nameLeft = if (game != null && Ps2InGame.icon.value) IN_GAME_ICON_RIGHT + 8f else 0f,
                            )
                            if (game != null && Ps2InGame.icon.value) Ps2GameArt(
                                game, game.serial, title, true,
                                Modifier.offset(16f.framePx(unit), 150f.framePx(unit)).size((IN_GAME_ICON_RIGHT - 16f).framePx(unit), 164f.framePx(unit)),
                                maxWidth = 300, key = "detail:${game.serial}",
                            )
                        }
                    }
                    Ps2ResumeButton(font, unit)
                }
            }
        }
    }
}

/**
 * The ten save state slots of the running game, each with its picture and when it was saved, as the
 * Browser shows a game's detail. Saving asks before writing over a slot; loading resumes the game
 * once the state is in. Load also offers the autosaves.
 */
@Composable
private fun ps2SaveSlotsNode(c: Ps2Controller, vm: EmulationMenuViewModel, save: Boolean): Ps2Node.Folder {
    val scope = rememberCoroutineScope()
    // One count for the Save and the Load lists: a state saved or deleted in one shows in the other.
    var revision by Ps2InGame.slotRevision
    val title = str(if (save) "savestate.title.save" else "touch.stateAction.load")
    val slotWord = str("memcard.slot1").substringBefore(' ')
    val empty = str("savestate.slot.empty")
    val autosave = str("savestate.autosave.title")
    val autosaveOlder = str("savestate.autosave.older")
    val deleteWord = str("action.delete")
    val deleteTitle = str("savestate.delete.title")
    val deleteBody = str("savestate.delete.body")
    val game = MainActivityRuntime.currentGame.value
    // Which slots hold a state and when each was written, and which autosaves there are.
    val slots by produceState(emptyMap<Int, Pair<String, Long>>(), revision) {
        value = withContext(Dispatchers.IO) {
            (0..9).mapNotNull { slot ->
                val path = runCatching { NativeApp.getGamePathSlot(slot) }.getOrNull()
                if (path.isNullOrBlank()) return@mapNotNull null
                val f = File(path)
                if (f.isFile) slot to (path to f.lastModified()) else null
            }.toMap()
        }
    }
    val autosaves by produceState(emptyList<Int>(), revision) {
        value = if (save) emptyList() else withContext(Dispatchers.IO) {
            if (!runCatching { NativeApp.hasAutosaveState() }.getOrDefault(false)) emptyList()
            else listOf(1) + (2..MainActivityRuntime.AUTOSAVE_KEEP_MAX).filter { n -> runCatching { NativeApp.getAutosavePathAt(n) }.getOrNull() != null }
        }
    }

    fun fail(load: Boolean) {
        scope.launch {
            val reason = withContext(Dispatchers.IO) {
                val busy = !load && runCatching { NativeApp.isMemcardBusy() }.getOrDefault(false)
                val hardcore = runCatching { NativeApp.isHardcoreMode() }.getOrDefault(false)
                when {
                    hardcore -> I18n.get("savestate.error.hardcore")
                    busy -> I18n.get("savestate.error.memcardBusy")
                    !load -> I18n.get("savestate.error.save")
                    else -> I18n.get("savestate.error.load") + runCatching { NativeApp.getLastStateLoadError() }.getOrNull().orEmpty().trim().let { if (it.isEmpty()) "" else "\n$it" }
                }
            }
            c.tell(reason)
        }
    }

    fun run(slot: Int) {
        scope.launch {
            val ok = withContext(Dispatchers.IO) { if (save) NativeApp.saveStateToSlot(slot) else NativeApp.loadStateFromSlot(slot) }
            revision++
            if (ok) {
                vm.setSaveSlot(slot)
                vm.resumeImmediately()
            } else fail(load = !save)
        }
    }

    return Ps2Node.Folder(if (save) "ingame.save" else "ingame.load", title, sub = game?.serial, layout = Ps2Layout.DETAIL, art = game?.let { Ps2Art.Game(it) }, live = true) {
        buildList {
            autosaves.forEach { n ->
                val path = runCatching { NativeApp.getAutosavePathAt(n) }.getOrNull()
                add(
                    Ps2Node.Action(
                        "ingame.autosave.$n", if (n <= 1) autosave else autosaveOlder.format(n),
                        art = path?.let { p -> Ps2Art.Image("state:$p:$revision") { statePicture(p) } },
                    ) {
                        scope.launch {
                            val ok = withContext(Dispatchers.IO) { if (n <= 1) NativeApp.loadAutosaveState() else NativeApp.loadAutosaveStateAt(n) }
                            if (ok) vm.resumeImmediately() else fail(load = true)
                        }
                    },
                )
            }
            for (slot in 0..9) {
                val held = slots[slot]
                add(
                    Ps2Node.Action(
                        "ingame.slot.$slot", "$slotWord ${slot + 1}",
                        sub = held?.second?.let { com.armsx2.ui.saves.formatSlotStamp(it) } ?: empty,
                        art = held?.first?.let { p -> Ps2Art.Image("state:$p:${held.second}") { statePicture(p) } },
                        options = if (held != null) listOf(Ps2Option(deleteWord) {
                            c.ask(deleteTitle + "\n" + deleteBody.format(slot + 1), yes = deleteWord) {
                                scope.launch {
                                    withContext(Dispatchers.IO) { runCatching { File(held.first).delete() } }
                                    revision++
                                }
                            }
                        }) else emptyList(),
                    ) {
                        when {
                            save && held != null -> c.ask("$title\n$slotWord ${slot + 1}", yes = title) { run(slot) }
                            save -> run(slot)
                            held != null -> run(slot)
                            else -> Ps2Sounds.play(Ps2Sounds.Sfx.ERROR)
                        }
                    },
                )
            }
        }
    }
}

/**
 * Hosting Remote Play over this game, as the in-game menu's Friends overlay offers it: on this
 * Wi-Fi or by an invite online; the code to give, the friend's reply to paste, letting them in or
 * not, and stopping.
 */
@Composable
private fun ps2HostingNode(c: Ps2Controller): Ps2Node.Folder {
    val context = LocalContext.current
    val status by RemotePlayHost.status
    val localNetwork = com.armsx2.remoteplay.rememberLocalNetworkAccess()
    val title = str("remoteplay.title")
    val explain = str("remoteplay.host.explain")
    val wifi = str("remoteplay.host.wifi")
    val invite = str("remoteplay.host.invite")
    val waiting = str("remoteplay.host.waiting")
    val address = str("remoteplay.host.address")
    val connecting = str("remoteplay.host.connecting")
    val playing = str("remoteplay.host.playing")
    val stop = str("remoteplay.host.stop")
    val lobbyCode = str("remoteplay.invite.lobbyCode")
    val lobbyWaiting = str("remoteplay.invite.lobbyWaiting")
    val share = str("remoteplay.code.share")
    val copy = str("remoteplay.code.copy")
    val paste = str("remoteplay.code.paste")
    val preparing = str("remoteplay.invite.preparing")
    val step1 = str("remoteplay.invite.step1")
    val step2 = str("remoteplay.invite.step2")
    val badReply = str("remoteplay.invite.badReply")
    val cancel = str("remoteplay.invite.cancel")
    val requestTitle = str("remoteplay.request.title")
    val accept = str("remoteplay.request.accept")
    val decline = str("remoteplay.request.decline")
    // Someone asking to join: the console's dialog asks the host, once nothing else is being asked
    // (it never takes another question's place); it goes when the request does, so Accept never
    // answers a viewer who has given up.
    val request = remember { arrayOfNulls<Ps2Controller.Dialog>(1) }
    LaunchedEffect(status) {
        val asking = status as? RemotePlayHost.Status.Asking
        if (asking == null) {
            request[0]?.let { if (c.dialog === it) c.dialog = null }
            request[0] = null
            return@LaunchedEffect
        }
        kotlinx.coroutines.delay(700)
        while (c.dialog != null) kotlinx.coroutines.delay(100)
        val d = Ps2Controller.Dialog(
            requestTitle.format(asking.viewer),
            listOf(Ps2Option(accept) { RemotePlayHost.accept() }, Ps2Option(decline) { RemotePlayHost.decline() }),
            focus = 1,
            onDismiss = { RemotePlayHost.decline() },
        )
        request[0] = d
        c.dialog = d
    }
    val hostWifi = { localNetwork { allowed -> if (allowed) RemotePlayHost.startWifi(context) else RemotePlayHost.refuseLocalNetwork() } }
    val hostInvite = { localNetwork { RemotePlayHost.createInvite(context) } }
    return Ps2Node.Folder("ingame.hosting", title, layout = Ps2Layout.ROWS, live = true) {
        buildList {
            when (val s = RemotePlayHost.status.value) {
                RemotePlayHost.Status.Off -> {
                    add(Ps2Node.Line("rp.host.explain", explain, Ps2LineStyle.DIM))
                    add(Ps2Node.Action("rp.host.wifi", wifi) { hostWifi() })
                    add(Ps2Node.Action("rp.host.invite", invite) { hostInvite() })
                }
                is RemotePlayHost.Status.Waiting -> {
                    add(Ps2Node.Line("rp.host.waiting", waiting, Ps2LineStyle.BODY))
                    s.address?.let { add(Ps2Node.Line("rp.host.address", address.format(it), Ps2LineStyle.DIM)) }
                    add(Ps2Node.Action("rp.host.invite", invite) { hostInvite() })
                    add(Ps2Node.Action("rp.host.stop", stop) { RemotePlayHost.stop() })
                }
                is RemotePlayHost.Status.Inviting -> {
                    val lobby = s.lobbyCode
                    when {
                        lobby != null -> {
                            val shown = com.armsx2.remoteplay.RemotePlayLobby.display(lobby)
                            add(Ps2Node.Action("rp.host.code", lobbyCode, sub = shown) {})
                            add(Ps2Node.Action("rp.host.share", share) { com.armsx2.remoteplay.shareText(context, I18n.get("remoteplay.invite.lobbyShare").format(shown)) })
                            add(Ps2Node.Action("rp.host.copy", copy) { com.armsx2.remoteplay.copyText(context, shown) })
                            add(Ps2Node.Line("rp.host.lobbyWaiting", lobbyWaiting, Ps2LineStyle.DIM))
                        }
                        s.code == null -> add(Ps2Node.Line("rp.host.preparing", preparing, Ps2LineStyle.BODY))
                        else -> {
                            val code = s.code
                            add(Ps2Node.Line("rp.host.step1", step1, Ps2LineStyle.DIM))
                            add(Ps2Node.Action("rp.host.share", share) { com.armsx2.remoteplay.shareText(context, I18n.get("remoteplay.invite.share").format(code)) })
                            add(Ps2Node.Action("rp.host.copy", copy) { com.armsx2.remoteplay.copyText(context, code) })
                            add(Ps2Node.Line("rp.host.step2", step2, Ps2LineStyle.DIM))
                            add(Ps2Node.Action("rp.host.paste", paste) {
                                val reply = com.armsx2.remoteplay.clipboardText(context).orEmpty()
                                if (!RemotePlayHost.acceptReply(reply)) c.tell(badReply)
                            })
                        }
                    }
                    add(Ps2Node.Action("rp.host.cancel", cancel) { RemotePlayHost.stop() })
                }
                is RemotePlayHost.Status.Connecting -> {
                    add(Ps2Node.Line("rp.host.connecting", connecting.format(s.viewer), Ps2LineStyle.BODY))
                    add(Ps2Node.Action("rp.host.stop", stop) { RemotePlayHost.stop() })
                }
                is RemotePlayHost.Status.Asking -> {
                    add(Ps2Node.Action("rp.host.accept", accept, sub = s.viewer) { RemotePlayHost.accept() })
                    add(Ps2Node.Action("rp.host.decline", decline) { RemotePlayHost.decline() })
                }
                is RemotePlayHost.Status.Playing -> {
                    add(Ps2Node.Line("rp.host.playing", playing.format(s.viewer), Ps2LineStyle.BODY))
                    add(Ps2Node.Action("rp.host.stop", stop) { RemotePlayHost.stop() })
                }
                is RemotePlayHost.Status.Failed -> {
                    add(Ps2Node.Line("rp.host.failed", s.message, Ps2LineStyle.BODY))
                    add(Ps2Node.Action("rp.host.wifi", wifi) { hostWifi() })
                    add(Ps2Node.Action("rp.host.invite", invite) { hostInvite() })
                }
            }
        }
    }
}

/**
 * A way back to the game that asks for no button to be known: START Resume in the room's top left,
 * on every list, closing the menu where it is when tapped (the pad's Start does the same).
 */
@Composable
private fun Ps2ResumeButton(font: Ps2ComposeFont, unit: Float) {
    val label = str("action.resume")
    val badge = "START"
    val badgeW = font.width(badge, RESUME_BADGE_SCALE) + 10f
    val w = resumeButtonWidth(font)
    val left = RESUME_LEFT; val top = 62f; val h = 30f
    val mid = top + h / 2f
    Canvas(Modifier.fillMaxSize()) {
        drawRoundRect(
            Color(0xFF9A9A9A),
            topLeft = Offset((left + 6f) * unit, (mid - 8f) * unit),
            size = androidx.compose.ui.geometry.Size(badgeW * unit, 16f * unit),
            cornerRadius = androidx.compose.ui.geometry.CornerRadius(8f * unit),
            style = androidx.compose.ui.graphics.drawscope.Stroke(1.5f * unit),
        )
        // A cell's capitals sit about 19.5 of its 40 rows down: each word centred on the button's middle.
        ps2Text(font, badge, left + 11f, mid - 19.5f * RESUME_BADGE_SCALE, unit, Ps2Colors.Text, RESUME_BADGE_SCALE)
        ps2Text(font, label, left + 6f + badgeW + 8f, mid - 19.5f * RESUME_SCALE, unit, Ps2Colors.Text, RESUME_SCALE)
    }
    Box(
        Modifier
            .offset(left.framePx(unit), top.framePx(unit))
            .size(w.framePx(unit), h.framePx(unit))
            .pointerInput(Unit) { detectTapGestures { com.armsx2.ui.InGameOverlay.toggle() } },
    )
}

private const val RESUME_SCALE = 0.7f
private const val RESUME_BADGE_SCALE = 0.45f
private const val RESUME_LEFT = 16f

private fun resumeButtonWidth(font: Ps2ComposeFont): Float =
    6f + font.width("START", RESUME_BADGE_SCALE) + 10f + 8f + font.width(I18n.get("action.resume"), RESUME_SCALE) + 8f

/**
 * Where the in-game menu's START Resume button ends, in frame pixels: a list that names itself at
 * the top left (a grid: the achievements, a card's saves) starts its name after it.
 */
internal fun ps2ResumeButtonRight(font: Ps2ComposeFont): Float = RESUME_LEFT + resumeButtonWidth(font)
