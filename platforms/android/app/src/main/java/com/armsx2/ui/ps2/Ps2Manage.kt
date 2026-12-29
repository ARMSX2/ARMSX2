package com.armsx2.ui.ps2

import android.content.Context
import android.content.Intent
import android.net.Uri
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.lifecycle.viewmodel.compose.viewModel
import com.armsx2.GameInfo
import com.armsx2.i18n.I18n
import com.armsx2.i18n.str
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.arcade.ArcadeViewModel
import com.armsx2.ui.bios.BiosClashPrompt
import com.armsx2.ui.bios.BiosManagerViewModel
import com.armsx2.ui.bios.InstalledBios

/**
 * The BIOS files as Version Information's rows: each by its file name with its version and region
 * beside it, the one in use marked. Cross uses a BIOS (for the game it was opened for, or for every
 * game); Triangle offers the rest (deleting it, the game going back to the global BIOS) and the
 * imports. It is the BIOS screen's own view model, so it does what that screen does.
 */
@Composable
internal fun ps2BiosOpener(controller: Ps2Controller): (GameInfo?) -> Unit {
    val vm: BiosManagerViewModel = viewModel()
    val picker = rememberPs2Picker()
    val state = vm.state.value
    LaunchedEffect(state.error) {
        val text = state.error ?: return@LaunchedEffect
        controller.tell(text)
        vm.dismissError()
    }
    BiosClashPrompt(vm)
    var game by remember { mutableStateOf<GameInfo?>(null) }
    val title = str("setup.step.bios.title")
    val active = str("backend.driver.active")
    val thisGame = str("bios.thisGame")
    val useGlobal = str("bios.useGlobal")
    val arcadeBadge = str("bios.arcade.badge")
    val importWord = str("action.import")
    val importFolder = str("action.importFolder")
    val refresh = str("games.card.refresh")
    val deleteWord = str("action.delete")
    val useWord = str("setup.bios.useSelected")
    val none = str("setup.bios.error.noneFound")
    val boot = str("bios.boot.title")

    fun row(item: InstalledBios): Ps2Node.Action {
        val s = vm.state.value
        val perGame = s.gameKey != null && s.perGameBios.equals(item.file.name, true)
        val value = when {
            item.arcade -> arcadeBadge
            perGame -> "$thisGame: $active"
            item.selected -> active
            else -> listOf(item.info.versionString, item.info.zone).filter { it.isNotBlank() }.joinToString("  ")
        }
        val options = buildList {
            if (s.gameKey != null) {
                add(Ps2Option(useWord) { vm.select(item.file) })
                if (s.perGameBios != null) add(Ps2Option(useGlobal) { vm.clearGameBios() })
            }
            if (!item.selected) add(Ps2Option(deleteWord) {
                val deletion = vm.deletion(item)
                controller.ask("$deleteWord\n${deletion.question}", yes = deleteWord) { vm.delete(deletion) }
            })
        }
        return Ps2Node.Action("bios:${item.file.name}", item.file.name, sub = value, options = options) {
            if (vm.state.value.gameKey != null) vm.assignToGame(item) else vm.select(item.file)
        }
    }

    val tools = listOf(
        Ps2Option(importWord) { picker.file(importWord) { vm.import(it) } },
        Ps2Option(importFolder) { picker.folder(importFolder) { vm.importFolder(it) } },
        Ps2Option(refresh) { vm.refresh() },
    )
    return { g ->
        game = g
        vm.setGameContext(g?.settingsKey)
        controller.open(
            Ps2Node.Folder(
                "biosfiles", if (g != null) "$title  ($thisGame)" else title, layout = Ps2Layout.ROWS, live = true, tools = tools,
                onClose = { game = null; vm.setGameContext(null) },
            ) {
                val items = vm.state.value.items
                buildList {
                    items.forEach { add(row(it)) }
                    if (items.isEmpty() && !vm.state.value.busy) add(Ps2Node.Line("bios.none", none, Ps2LineStyle.DIM))
                    if (game == null) add(Ps2Node.Action("bios.boot", boot) { MainActivityRuntime.startBios() })
                }
            },
        )
    }
}

/** The app's languages as rows: each in its own words with its English name beside it; Cross switches. */
internal fun ps2LanguageNode(): Ps2Node.Folder {
    val title = I18n.get("app.language")
    return Ps2Node.Folder("language", title, layout = Ps2Layout.ROWS, live = true) {
        val active = I18n.get("backend.driver.active")
        I18n.languages.map { language ->
            val system = language.code == I18n.SYSTEM_CODE
            val name = if (system) I18n.get("app.language.system") else language.nativeName
            val value = when {
                language.code == I18n.selected -> active
                system || language.nativeName == language.englishName -> ""
                else -> language.englishName
            }
            Ps2Node.Action("language:${language.code}", name, sub = value.ifEmpty { null }) {
                val app = MainActivityRuntime.instance ?: return@Action
                I18n.setLanguage(app, language.code)
            }
        }
    }
}

/**
 * NAMCO System 246/256 as rows, the arcade screen's three steps: the boot files (downloaded with a
 * bar), the arcade BIOS, looking for the games again; then the games found, each with what still
 * keeps it from starting.
 */
@Composable
internal fun ps2ArcadeNode(controller: Ps2Controller, openBios: () -> Unit): Ps2Node.Folder {
    val vm: ArcadeViewModel = viewModel()
    val state = vm.state.value
    val nativeReady = MainActivityRuntime.nativeReady.value
    LaunchedEffect(nativeReady) { vm.refresh() }
    LaunchedEffect(state.error) {
        val text = state.error ?: return@LaunchedEffect
        controller.tell(text)
        vm.dismissMessage()
    }
    // The download's bar, while it runs.
    LaunchedEffect(state.downloading) {
        if (!state.downloading) return@LaunchedEffect
        val p = controller.startProgress(I18n.get("arcade.boot.downloading"))
        try {
            androidx.compose.runtime.snapshotFlow { vm.downloadProgress.floatValue }.collect { f ->
                p.fraction = f
                if (!vm.state.value.downloading) throw kotlinx.coroutines.CancellationException()
            }
        } finally {
            controller.finish(p)
        }
    }
    val title = str("arcade.title")
    val intro = str("arcade.intro")
    val bootStep = str("arcade.step.boot")
    val biosStep = str("arcade.step.bios")
    val addStep = str("arcade.step.add")
    val gamesStep = str("arcade.step.games")
    val ready = str("arcade.games.ready")
    val missing = str("arcade.games.missing")
    val attract = str("arcade.games.attract")
    return Ps2Node.Folder("arcade", title, layout = Ps2Layout.ROWS, live = true) {
        val s = vm.state.value
        val bootReady = s.bootGames > 0
        buildList {
            add(Ps2Node.Line("arcade.intro", intro, Ps2LineStyle.DIM))
            add(
                Ps2Node.Action(
                    "arcade.boot", bootStep,
                    sub = when {
                        s.downloading -> I18n.get("arcade.boot.downloading") + " ${(vm.downloadProgress.floatValue * 100).toInt()}%"
                        bootReady -> I18n.get("arcade.boot.ready").format(s.bootGames)
                        else -> I18n.get("arcade.boot.none")
                    },
                ) { if (!s.downloading) vm.downloadBootFiles() },
            )
            add(
                Ps2Node.Action("arcade.bios", biosStep, sub = s.bios?.let { I18n.get("arcade.bios.found").format(it) } ?: I18n.get("arcade.bios.none")) {
                    openBios()
                },
            )
            add(
                Ps2Node.Action(
                    "arcade.look", addStep,
                    sub = when {
                        s.looking -> I18n.get("arcade.games.looking")
                        s.games.isEmpty() -> I18n.get("arcade.games.none")
                        else -> I18n.get("arcade.games.found").format(s.games.size)
                    },
                ) { if (!s.looking) vm.lookAgain() },
            )
            if (s.games.isNotEmpty()) {
                add(
                    Ps2Node.Folder("arcade.games", gamesStep, layout = Ps2Layout.ROWS, live = true) {
                        vm.state.value.games.map { g ->
                            Ps2Node.Action(
                                "arcade.game:${g.id}", g.title,
                                sub = when {
                                    g.missing.isNotEmpty() -> missing.format(g.missing.joinToString(", "))
                                    g.attractOnly -> attract
                                    else -> ready
                                },
                            ) {}
                        }
                    },
                )
            }
        }
    }
}

/** Open [url] in the phone's browser; PS2 Mode says so if nothing can open it. */
internal fun ps2OpenUrl(context: Context, url: String) {
    try {
        context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
    } catch (_: android.content.ActivityNotFoundException) {
        ps2Toast(context, I18n.get("about.openFailed"), long = true)
    }
}

/** Start a file that is not in the library, picked in PS2 Mode's own browser, as Launch Game does. */
@Composable
internal fun ps2LaunchGameAction(): Ps2Node.Action {
    val picker = rememberPs2Picker()
    val context = androidx.compose.ui.platform.LocalContext.current
    val title = str("action.launchGame")
    return Ps2Node.Action("launchgame", title) {
        // The core opens a path as it is; a document as its content Uri.
        picker.file(title, com.armsx2.data.library.LaunchFiles.pickerExtensions) { uri ->
            MainActivityRuntime.launchPickedGame(Ps2Picker.pathOf(context, uri)?.let { Uri.fromFile(java.io.File(it)) } ?: uri)
        }
    }
}

/** Close the app, asked first as the drawer's Exit does. */
@Composable
internal fun ps2ExitAppAction(controller: Ps2Controller): Ps2Node.Action {
    val title = str("games.toolbar.exit")
    val ask = str("games.exit.message")
    return Ps2Node.Action("exitapp", title) {
        controller.ask(ask, yes = title) { MainActivityRuntime.exitApp() }
    }
}

/** Report a problem, as the drawer starts it; the flow shows in PS2 Mode's own screens. */
@Composable
internal fun ps2ReportAction(): Ps2Node.Action {
    val context = androidx.compose.ui.platform.LocalContext.current
    val title = str("bugreport.menu.title")
    return Ps2Node.Action("report", title) { com.armsx2.ui.bugreport.BugReportFlow.openGeneral(context) }
}
