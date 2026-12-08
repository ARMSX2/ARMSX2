package com.armsx2.ui.ps2

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.viewmodel.compose.viewModel
import com.armsx2.EnglishTitles
import com.armsx2.GameInfo
import com.armsx2.PlayTime
import com.armsx2.RaLibrary
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.ui.achievements.AchievementItem
import com.armsx2.ui.achievements.AchievementsViewModel
import com.armsx2.ui.home.HomeViewModel

/**
 * RetroAchievements as PS2 Mode lists: signing in on the keyboard (name, then password), the
 * account with its points, every option of the achievements screen, the game's achievements as
 * their badges in the Browser's room (each opening as a page), and library progress with its Web
 * API key. With no game loaded, the games of the library with progress stand in the game's place,
 * each opening to its whole set. It is the achievements screen's own view model, so it signs in,
 * saves and polls as that screen does.
 */
@Composable
internal fun ps2AchievementsNode(controller: Ps2Controller, home: HomeViewModel): Ps2Node.Folder {
    val vm: AchievementsViewModel = viewModel()
    val context = LocalContext.current
    val picker = rememberPs2Picker()
    val state = vm.state.value
    LaunchedEffect(state.error) {
        val text = state.error ?: return@LaunchedEffect
        controller.tell(text)
        vm.dismissError()
    }
    // Hardcore asks first, as the achievements screen does.
    LaunchedEffect(state.pendingHardcore) {
        val enabling = state.pendingHardcore ?: return@LaunchedEffect
        controller.dialog = Ps2Controller.Dialog(
            I18n.get(if (enabling) "ra.hardcore.enable.title" else "ra.hardcore.disable.title") + "\n" +
                I18n.get(if (enabling) "ra.hardcore.enable.body" else "ra.hardcore.disable.body"),
            listOf(
                Ps2Option(I18n.get(if (enabling) "ra.hardcore.enable.confirm" else "ra.hardcore.disable.confirm")) { vm.confirmToggleHardcore() },
                Ps2Option(I18n.get("action.cancel")) { vm.cancelToggleHardcore() },
            ),
            focus = 1,
            onDismiss = { vm.cancelToggleHardcore() },
        )
    }
    // 0 every achievement, 1 unlocked, 2 locked, 3 missable.
    var filter by remember { mutableIntStateOf(0) }
    val (on, off) = ps2OnOff()
    val title = str("ra.title")
    val signIn = str("ralogin.signIn")
    val signingIn = str("ralogin.signingIn")
    val userLabel = str("ralogin.username.label")
    val passLabel = str("ralogin.password.label")
    val notSignedIn = str("ra.status.notSignedIn.body")
    val serverReset = str("ra.server.reset")
    val serverResetDesc = str("ra.server.reset.desc")
    val website = str("ra.website.open")
    val logout = str("ra.account.logout")
    val optionsTitle = str("ra.options.header")
    val listTitle = str("scope.game")
    val noAchievements = str("ra.status.noAchievements.title")
    val filters = listOf(str("ra.filter.all"), str("ra.filter.unlocked"), str("ra.filter.locked"), str("ra.filter.missable"))
    val positions9 = listOf(
        str("overlay.osdPosition.topLeft"), str("app.toolbarPosition.top"), str("overlay.osdPosition.topRight"),
        str("overlay.quickMenuSide.left"), str("renderer.portraitPosition.center"), str("overlay.quickMenuSide.right"),
        str("overlay.osdPosition.bottomLeft"), str("app.toolbarPosition.bottom"), str("overlay.osdPosition.bottomRight"),
    )
    val typeNames = mapOf(1 to str("ra.typeChip.missable"), 2 to str("ra.typeChip.progression"), 3 to str("ra.typeChip.win"))
    val libHeader = str("ra.library.header")
    val libDesc = str("ra.library.desc")
    val libKey = str("ra.library.apiKey")
    val libSync = str("ra.library.sync")
    val libSyncing = str("ra.library.syncing")
    val libHelp = str("ra.library.keyHelp").format(str("ra.library.keyHelp.link"))
    val libHelpLink = str("ra.library.keyHelp.link")
    val libEmpty = str("ra.library.empty.body")
    val libNeedKey = str("ra.library.needKey")
    val libFailed = str("ra.library.loadFailed")
    val libLoading = str("ra.status.loading.title")
    val unlockSound = str("ra.options.unlockSound")
    val unlockSoundDefault = str("ra.options.unlockSound.default")
    val resetWord = str("action.reset")

    fun toggle(key: String, label: String, desc: String, get: () -> Boolean, set: (Boolean) -> Unit) =
        Ps2Node.Setting(key, label, Ps2Editor.Toggle(get, set), { if (get()) on else off }, description = desc)

    fun range(key: String, label: String, desc: String, min: Int, max: Int, get: () -> Int, unit: String = "", set: (Int) -> Unit) =
        Ps2Node.Setting(
            key, label,
            Ps2Editor.Range(min.toFloat(), max.toFloat(), ps2IntStep(min, max), { get().toFloat() }, { set(it.toInt()) }) { "${it.toInt()}$unit" },
            { "${get()}$unit" },
            description = desc,
        )

    fun positionChoice(key: String, label: String, values: List<Int>, get: () -> Int, set: (Int) -> Unit) = Ps2Node.Setting(
        key, label,
        Ps2Editor.Choice(positions9, { values.indexOf(get()).coerceAtLeast(0) }) { i -> set(values[i]) },
        { positions9.getOrElse(values.indexOf(get())) { "" } },
    )

    fun options(): Ps2Node.Folder = Ps2Node.Folder("ra.options", optionsTitle, layout = Ps2Layout.ROWS, live = true) {
        val s = vm.state.value
        buildList {
            add(Ps2Node.Line("ra.scope", if (s.perGame) I18n.get("ra.scope.game").format(s.scopeTitle.ifBlank { I18n.get("ra.scope.thisGame") }) else I18n.get("ra.scope.global"), Ps2LineStyle.DIM))
            if (s.perGame && s.hasGameOverrides) add(Ps2Node.Action("ra.useGlobal", I18n.get("ra.scope.useGlobal")) { vm.useGlobalSettings() })
            add(toggle("ra.enabled", I18n.get("ra.enable.label"), I18n.get("ra.enable.description"), { vm.state.value.enabled }) { vm.setEnabled(it) })
            add(toggle("ra.hardcore", I18n.get("ra.mode.hardcore"), I18n.get("patches.hardcoreNoticeCheatsDisabled"), { vm.state.value.hardcore }) { vm.requestToggleHardcore() })
            add(toggle("ra.notifications", I18n.get("ra.options.unlockNotifications"), I18n.get("ra.options.unlockNotifications.desc"), { vm.state.value.notifications }) { vm.setOption("notifications", it) })
            if (s.notifications) add(range("ra.notifDuration", I18n.get("ra.options.notifDuration"), I18n.get("ra.options.notifDuration.desc"), 3, 30, { vm.state.value.notificationsDuration }, " s") { vm.setOptionInt("notificationsDuration", it) })
            add(toggle("ra.lbNotifications", I18n.get("ra.options.leaderboardNotifications"), I18n.get("ra.options.leaderboardNotifications.desc"), { vm.state.value.leaderboardNotifications }) { vm.setOption("leaderboardNotifications", it) })
            if (s.leaderboardNotifications) add(range("ra.lbDuration", I18n.get("ra.options.lbDuration"), I18n.get("ra.options.lbDuration.desc"), 3, 30, { vm.state.value.leaderboardsDuration }, " s") { vm.setOptionInt("leaderboardsDuration", it) })
            if (s.notifications || s.leaderboardNotifications) add(positionChoice("ra.notifPos", I18n.get("ra.options.notifLocation"), listOf(1, 2, 3, 4, 5, 6, 7, 8, 9), { vm.state.value.notificationPosition }) { vm.setOptionInt("notificationPosition", it) })
            add(range("ra.notifScale", I18n.get("ra.options.notifSize"), I18n.get("ra.options.notifSize.desc"), 50, 250, { vm.state.value.notificationScale }, "%") { vm.setOptionInt("notificationScale", it) })
            add(toggle("ra.overlays", I18n.get("ra.options.inGameIndicators"), I18n.get("ra.options.inGameIndicators.desc"), { vm.state.value.overlays }) { vm.setOption("overlays", it) })
            add(toggle("ra.lbOverlays", I18n.get("ra.options.leaderboardTrackers"), I18n.get("ra.options.leaderboardTrackers.desc"), { vm.state.value.lbOverlays }) { vm.setOption("lbOverlays", it) })
            if (s.overlays || s.lbOverlays) add(positionChoice("ra.overlayPos", I18n.get("ra.options.indicatorLocation"), listOf(0, 1, 2, 3, 4, 5, 6, 7, 8), { vm.state.value.overlayPosition }) { vm.setOptionInt("overlayPosition", it) })
            add(toggle("ra.sounds", I18n.get("ra.options.soundEffects"), I18n.get("ra.options.soundEffects.desc"), { vm.state.value.soundEffects }) { vm.setOption("soundEffects", it) })
            if (s.soundEffects) add(range("ra.volume", I18n.get("ra.options.soundVolume"), I18n.get("ra.options.soundVolume.desc"), 0, 100, { vm.state.value.soundVolume }, "%") { vm.setSoundVolume(it) })
            add(
                Ps2Node.Action(
                    "ra.unlockSound", unlockSound, sub = s.unlockSoundName ?: unlockSoundDefault,
                    options = if (s.unlockSoundName != null) listOf(Ps2Option(resetWord) { vm.clearUnlockSound() }) else emptyList(),
                ) { picker.file(unlockSound, setOf("wav", "ogg", "mp3", "flac", "m4a", "aac", "opus")) { vm.setUnlockSound(it) } },
            )
            add(toggle("ra.encore", I18n.get("ra.options.encoreMode"), I18n.get("ra.options.encoreMode.desc"), { vm.state.value.encoreMode }) { vm.setOption("encoreMode", it) })
            add(toggle("ra.spectator", I18n.get("ra.options.spectatorMode"), I18n.get("ra.options.spectatorMode.desc"), { vm.state.value.spectatorMode }) { vm.setOption("spectatorMode", it) })
            add(toggle("ra.unofficial", I18n.get("ra.options.unofficialTestMode"), I18n.get("ra.options.unofficialTestMode.desc"), { vm.state.value.unofficialTestMode }) { vm.setOption("unofficialTestMode", it) })
            add(toggle("ra.bonusSets", I18n.get("ra.options.bonusSets"), I18n.get("ra.options.bonusSets.desc"), { vm.state.value.bonusSets }) { vm.setOption("bonusSets", it) })
        }
    }

    fun badge(item: AchievementItem): Ps2Art.Image? =
        item.iconUrl.takeIf { it.isNotBlank() }?.let { url -> Ps2Art.Image("ra:$url") { netPicture(context, url) } }

    fun achievementPage(item: AchievementItem): Ps2Node.Folder = Ps2Node.Folder(
        "ra.ach:${item.id}", item.title, sub = "${item.points}", art = badge(item), layout = Ps2Layout.TEXT,
    ) {
        buildList {
            badge(item)?.let { add(Ps2Node.Line("ra.ach.badge", "", Ps2LineStyle.IMAGE, it)) }
            add(Ps2Node.Line("ra.ach.title", item.title, Ps2LineStyle.HEADING))
            add(Ps2Node.Line("ra.ach.desc", item.description, Ps2LineStyle.BODY))
            val facts = listOfNotNull(
                "${item.points} pts",
                typeNames[item.type],
                item.progress.takeIf { it.isNotBlank() },
                item.unlockedOn.ifBlank { I18n.get(if (item.unlocked) "ra.filter.unlocked" else "ra.filter.locked") },
            )
            add(Ps2Node.Line("ra.ach.facts", facts.joinToString("   "), Ps2LineStyle.DIM))
        }
    }

    fun filtered(items: List<AchievementItem>): List<AchievementItem> = when (filter) {
        1 -> items.filter { it.unlocked }
        2 -> items.filter { !it.unlocked }
        3 -> items.filter { it.type == 1 }
        else -> items
    }

    /**
     * The game's achievements; with bonus sets loaded beside the game's own (RetroAchievements'
     * subsets), [set]'s alone: each set is its own list, as RetroAchievements lists them.
     */
    fun achievements(title: String = listTitle, set: Int? = null): Ps2Node.Folder = Ps2Node.Folder(
        if (set == null) "ra.list" else "ra.list:$set", title, layout = Ps2Layout.GRID, live = true,
        tools = filters.mapIndexed { i, name -> Ps2Option(name) { filter = i } },
    ) {
        val s = vm.state.value
        filtered(if (set == null) s.items else s.items.filter { it.subsetId == set }).map { achievementPage(it) }
    }

    /** "12/40", or "10/40 HC +2 SC" with hardcore unlocks: the library's count, in PS2 Mode's letters. */
    fun progressText(p: PlayTime.Progress): String = when {
        p.hardcore <= 0 -> "${p.softcore}/${p.total}"
        p.softcore > p.hardcore -> "${p.hardcore}/${p.total} HC +${p.softcore - p.hardcore} SC"
        else -> "${p.hardcore}/${p.total} HC"
    }

    /**
     * A library game's whole set, fetched from RetroAchievements as its list opens. With Bonus Sets
     * on and its bonus sets fetched, the game's own set first and then each bonus set by its name,
     * each its own list, as a running game's are.
     */
    fun librarySet(game: GameInfo, progress: PlayTime.Progress): Ps2Node.Folder {
        val serial = game.serial.orEmpty()
        val title = game.displayTitle(EnglishTitles.enabled.value)
        val refresh = Ps2Option(I18n.get("games.card.refresh")) { RaLibrary.loadGameSet(game, vm.state.value.bonusSets, force = true) }
        val open = { RaLibrary.loadGameSet(game, vm.state.value.bonusSets) }
        val loaded = RaLibrary.gameSets[serial] as? RaLibrary.GameSet.Loaded
        val sets = loaded?.bonus?.subsets.orEmpty()
        val withBonus = loaded?.withBonus?.takeIf { vm.state.value.bonusSets }
        if (withBonus != null) {
            return Ps2Node.Folder(
                "ra.libset:$serial", title, sub = progressText(progress), art = Ps2Art.Game(game),
                layout = Ps2Layout.ROWS, live = true, tools = listOf(refresh), onOpen = open,
            ) {
                sets.mapIndexed { k, sub ->
                    val set = withBonus.filter { it.subsetId == sub.id }
                    val name = if (k == 0) listTitle else sub.title.ifBlank { listTitle }
                    Ps2Node.Folder(
                        "ra.libset:$serial:${sub.id}", "$name (${set.count { it.unlocked }}/${set.size})",
                        layout = Ps2Layout.GRID, live = true,
                        tools = filters.mapIndexed { i, filterName -> Ps2Option(filterName) { filter = i } },
                    ) {
                        filtered(set).map { achievementPage(it) }
                            .ifEmpty { listOf(Ps2Node.Line("ra.libset.note", noAchievements, Ps2LineStyle.DIM)) }
                    }
                }
            }
        }
        return Ps2Node.Folder(
            "ra.libset:$serial", title, sub = progressText(progress),
            art = Ps2Art.Game(game), layout = Ps2Layout.GRID, live = true,
            tools = filters.mapIndexed { i, name -> Ps2Option(name) { filter = i } } + refresh,
            onOpen = open,
        ) {
            // Anything but the set is a note, which the grid shows where the badges would be.
            fun note(text: String) = listOf(Ps2Node.Line("ra.libset.note", text, Ps2LineStyle.DIM))
            when (val set = RaLibrary.gameSets[serial]) {
                is RaLibrary.GameSet.Loaded ->
                    if (set.items.isEmpty()) note(noAchievements)
                    else filtered(set.items).map { achievementPage(it) }.ifEmpty { note(noAchievements) }
                RaLibrary.GameSet.NeedKey -> note(libNeedKey)
                RaLibrary.GameSet.Failed -> note(libFailed)
                else -> note(libLoading)
            }
        }
    }

    /** With no game loaded: the library's games with progress, as the achievements screen lists them. */
    fun libraryGames(): Ps2Node.Folder {
        val rows = RaLibrary.libraryProgress(home.state.value.allGames)
        return Ps2Node.Folder("ra.libgames", "$libHeader (${rows.size})", layout = Ps2Layout.GRID, live = true) {
            val now = RaLibrary.libraryProgress(home.state.value.allGames)
            if (now.isEmpty()) listOf(Ps2Node.Line("ra.libgames.none", libEmpty, Ps2LineStyle.DIM))
            else now.map { (game, progress) -> librarySet(game, progress) }
        }
    }

    // The Web API key and the sync. Named for the sync, since the progress itself is listed apart.
    fun library(): Ps2Node.Folder = Ps2Node.Folder("ra.library", libSync, layout = Ps2Layout.ROWS, live = true) {
        val syncing = RaLibrary.syncing.value
        val result = RaLibrary.lastResult.value
        buildList {
            add(Ps2Node.Line("ra.library.desc", libDesc, Ps2LineStyle.DIM))
            add(
                Ps2Node.Setting(
                    "ra.library.key", libKey,
                    Ps2Editor.Text({ RaLibrary.webApiKey }, { typed ->
                        RaLibrary.webApiKey = typed.trim()
                        RaLibrary.refreshRetroPoints(force = true)
                    }, password = true),
                    { if (RaLibrary.webApiKey.isBlank()) "" else "*".repeat(8) },
                    description = libHelp,
                ),
            )
            add(Ps2Node.Action("ra.library.sync", if (syncing) libSyncing else libSync) {
                if (!syncing && !RaLibrary.syncNow()) RaLibrary.lastResult.value = I18n.get("ra.library.notReady")
            })
            if (result.isNotEmpty() && !syncing) add(Ps2Node.Line("ra.library.result", result, Ps2LineStyle.DIM))
            add(Ps2Node.Action("ra.library.help", libHelpLink) { ps2OpenUrl(context, "https://retroachievements.org/controlpanel.php") })
        }
    }

    return Ps2Node.Folder("ra", title, layout = Ps2Layout.ROWS, live = true, host = { LaunchedEffect(Unit) { vm.refresh(); RaLibrary.refreshRetroPoints() } }) {
        val s = vm.state.value
        buildList {
            if (!s.loggedIn) {
                add(Ps2Node.Line("ra.notSignedIn", notSignedIn, Ps2LineStyle.DIM))
                add(Ps2Node.Action("ra.signIn", if (s.loading) signingIn else signIn) {
                    if (vm.state.value.loading) return@Action
                    controller.type(userLabel) { user ->
                        if (user.isBlank()) return@type
                        controller.type(passLabel, password = true) { pass -> if (pass.isNotEmpty()) vm.login(user.trim(), pass) }
                    }
                })
                add(Ps2Node.Action("ra.serverReset", serverReset) { runCatching { kr.co.iefriends.pcsx2.NativeApp.clearAchievementsHostOverride() } })
                add(Ps2Node.Line("ra.serverResetDesc", serverResetDesc, Ps2LineStyle.DIM))
                add(Ps2Node.Action("ra.website", website) { ps2OpenUrl(context, "https://retroachievements.org") })
            } else {
                val points = buildList {
                    add("${s.score} HC")
                    add("${s.softcoreScore} SC")
                    RaLibrary.retroPoints.longValue.takeIf { it >= 0 }?.let { add("$it RetroPoints") }
                }.joinToString("  ")
                add(Ps2Node.Action("ra.account", s.userName, sub = points) {})
                if (s.richPresence.isNotBlank()) add(Ps2Node.Line("ra.presence", s.richPresence, Ps2LineStyle.DIM))
                if (s.gameLoaded) {
                    if (s.subsets.size > 1) {
                        // The game's own set first, then each bonus set by its name, each its own list.
                        for ((k, sub) in s.subsets.withIndex()) {
                            val set = s.items.filter { it.subsetId == sub.id }
                            val name = if (k == 0) listTitle else sub.title.ifBlank { listTitle }
                            add(achievements("$name (${set.count { it.unlocked }}/${set.size})", sub.id))
                        }
                    } else {
                        add(achievements("$listTitle (${s.items.count { it.unlocked }}/${s.items.size})"))
                    }
                    if (s.items.isEmpty()) add(Ps2Node.Line("ra.none", noAchievements, Ps2LineStyle.DIM))
                } else {
                    add(libraryGames())
                }
                add(options())
                add(library())
                add(Ps2Node.Action("ra.refresh", I18n.get("games.card.refresh")) { vm.refresh(); RaLibrary.refreshRetroPoints(force = true) })
                add(Ps2Node.Action("ra.logout", logout) { controller.ask(logout, yes = logout) { vm.logout() } })
            }
        }
    }
}
