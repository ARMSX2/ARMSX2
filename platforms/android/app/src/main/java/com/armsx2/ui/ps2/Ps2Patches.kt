package com.armsx2.ui.ps2

import android.content.ClipboardManager
import android.content.Context
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.viewmodel.compose.viewModel
import com.armsx2.GameInfo
import com.armsx2.i18n.str
import com.armsx2.ui.patches.PatchManagerViewModel
import com.armsx2.ui.patches.patchGame
import java.io.File

/**
 * Patches and Cheats as PS2 Mode lists: the options (cheats, widescreen and no-interlacing patches,
 * the host file system), the online search with the chosen entries installed together, the large
 * cheat database, the files installed for the game with each cheat in them switched on or off,
 * what ARMSX2's own patches do to the game, and the .pnach editor as a page to paste into. It is the
 * Patches screen's own view model, so it does exactly what that screen does.
 *
 * Returns what opens it for [GameInfo] (null: the global options, with the running game's files or, with
 * no game running, every file).
 */
@Composable
internal fun ps2PatchesOpener(controller: Ps2Controller): (GameInfo?) -> Unit {
    val vm: PatchManagerViewModel = viewModel()
    val picker = rememberPs2Picker()
    val context = LocalContext.current
    val state = vm.state.value
    var game by remember { mutableStateOf<GameInfo?>(null) }
    var globalOptions by remember { mutableStateOf(false) }
    LaunchedEffect(state.message, state.error) {
        val text = state.error ?: state.message ?: return@LaunchedEffect
        controller.tell(text, error = state.error != null)
        vm.dismissMessage()
    }
    // The online search runs while it is being looked at; leaving PS2 Mode ends it, as leaving the screen does.
    DisposableEffect(Unit) { onDispose { vm.cancelOnlineSearch() } }
    val (on, off) = ps2OnOff()
    val title = str("patches.dialog.patchesAndCheats")
    val disclaimer = str("patches.disclaimer")
    val optionsTitle = str("ra.options.header")
    val cheats = str("patches.cheats.label")
    val cheatsDesc = str("patches.pasteImportHint")
    val widescreen = str("patches.widescreen.label")
    val widescreenDesc = str("patches.widescreen.description")
    val noInterlace = str("patches.noInterlacing.label")
    val noInterlaceDesc = str("patches.applyAtBoot")
    val hostFs = str("patches.hostFs.label")
    val hostFsDesc = str("patches.hostFs.description") + "\n" + str("patches.hostFs.folder")
    val onlineTitle = str("patches.online.fetch")
    val fetch = str("patches.online.fetch")
    val loading = str("patches.online.loading")
    val otherVersion = str("patches.online.otherVersion")
    val loadingHint = str("patches.online.loading.hint")
    val install = str("patches.online.install")
    val sourceTitle = str("patches.online.sources")
    val standard = str("patches.online.standard")
    val expanded = str("patches.online.expanded")
    val largeHint = str("patches.online.large.hint")
    val largeLoading = str("patches.online.large.loading")
    val patchesWord = str("patches.section.patches")
    val cheatsWord = str("patches.section.cheats")
    val installedTitle = str("patches.installedHeader")
    val noFiles = str("patches.noFilesInstalled")
    val noCheats = str("patches.local.noCheats")
    val allOn = str("patches.action.allOn")
    val allOff = str("patches.action.allOff")
    val bundledTitle = str("patches.bundled.header")
    val bundledExplain = str("patches.bundled.explain")
    val alwaysOn = str("patches.bundled.alwaysOn")
    val extract = str("patches.bundled.extract")
    val addWord = str("patches.add")
    val importWord = str("patches.import.combined")
    val importFile = str("patches.import.file")
    val importFolder = str("patches.import.folderChoice")
    val newFile = str("patches.editor.new")
    val refresh = str("games.card.refresh")
    val edit = str("patches.editor.edit").takeIf { it != "patches.editor.edit" } ?: str("action.edit")
    val deleteWord = str("action.delete")
    val paste = str("patches.editor.paste")
    val save = str("action.save")
    val cancel = str("action.cancel")
    val typeLine = str("patches.editor.placeholder")

    val hardcoreCheats = str("patches.cheats.labelHardcore")
    val hardcoreNotice = str("patches.hardcoreNoticeCheatsDisabled")
    val targetRequired = str("patches.target.required")
    val targetUnverified = str("patches.target.unverified")
    val installConfirm = str("patches.install.confirm")
    val restartMemory = str("patches.restart.memory")
    val refreshHint = str("patches.refresh.hint")

    fun toggle(key: String, label: String, desc: String, get: () -> Boolean, set: (Boolean) -> Unit) = Ps2Node.Setting(
        key, label, Ps2Editor.Toggle(get) { v -> set(v) }, { if (get()) on else off }, description = desc,
    )

    fun options(): Ps2Node.Folder = Ps2Node.Folder("patches.options", optionsTitle, layout = Ps2Layout.ROWS, live = true) {
        val e = { vm.state.value.settings.emuCore }
        val hardcore = com.armsx2.runtime.MainActivityRuntime.eState.value != com.armsx2.EmuState.STOPPED &&
            com.armsx2.ui.InGameOverlay.hardcoreOn.value
        listOf(
            toggle("patches.cheats", if (hardcore) hardcoreCheats else cheats,
                if (hardcore) hardcoreNotice else cheatsDesc, { e().enableCheats }) { v -> vm.update { it.copy(emuCore = it.emuCore.copy(enableCheats = v)) } },
            toggle("patches.widescreen", widescreen, widescreenDesc, { e().enableWideScreenPatches }) { v -> vm.update { it.copy(emuCore = it.emuCore.copy(enableWideScreenPatches = v)) } },
            toggle("patches.noInterlace", noInterlace, noInterlaceDesc, { e().enableNoInterlacingPatches }) { v -> vm.update { it.copy(emuCore = it.emuCore.copy(enableNoInterlacingPatches = v)) } },
        ) + if (globalOptions) listOf(
            toggle("patches.hostFs", hostFs, hostFsDesc, { e().hostFs }) { v -> vm.update { it.copy(emuCore = it.emuCore.copy(hostFs = v)) } },
        ) else emptyList()
    }

    fun online(): Ps2Node.Folder = Ps2Node.Folder("patches.online", onlineTitle, sub = game?.title, layout = Ps2Layout.ROWS, live = true) {
        val s = vm.state.value
        val forThisGame = s.onlineForGameKey == (game?.uri?.toString() ?: "")
        val entries = if (forThisGame) s.onlineEntries else emptyList()
        val searching = s.onlineLoading && forThisGame
        val largeSearching = s.largeLoading && forThisGame
        buildList {
            if (game == null) {
                add(Ps2Node.Line("patches.online.noTarget", targetRequired, Ps2LineStyle.DIM))
                return@buildList
            }
            val selectedGame = game
            if (forThisGame && s.onlineSerial.isNotBlank())
                add(Ps2Node.Line("patches.online.identity", "${s.onlineSerial} ${s.onlineCrc}", Ps2LineStyle.DIM))
            if (forThisGame && s.onlineTitle.isNotBlank())
                add(Ps2Node.Line("patches.online.title", s.onlineTitle, Ps2LineStyle.DIM))
            if (searching || largeSearching) {
                add(Ps2Node.Line("patches.online.loading", if (largeSearching) largeLoading else loading, Ps2LineStyle.BODY))
                add(Ps2Node.Line("patches.online.loadingHint", loadingHint, Ps2LineStyle.DIM))
                add(Ps2Node.Action("patches.online.stop", cancel) { vm.cancelOnlineSearch() })
            } else if (!s.installing && !s.importing) {
                add(Ps2Node.Folder("patches.online.sources", sourceTitle, layout = Ps2Layout.ROWS) {
                    listOf(
                        Ps2Node.Action("patches.online.standard", standard) {
                            controller.back()
                            vm.search(selectedGame, expanded = false)
                        },
                        Ps2Node.Action("patches.online.expanded", expanded) {
                            controller.back()
                            vm.search(selectedGame, expanded = true)
                        },
                        Ps2Node.Line("patches.online.largeHint", largeHint, Ps2LineStyle.DIM),
                    )
                })
            }
            if (entries.isNotEmpty()) {
                if (vm.canInstall(selectedGame)) {
                    add(Ps2Node.Action("patches.online.install", "$install (${s.onlineSelected.size})") {
                        controller.ask(
                            "${selectedGame?.title.orEmpty()}\n${s.onlineSerial} · ${s.onlineCrc}\n" +
                                "${installConfirm} ${s.onlineSelected.size}\n${restartMemory}",
                            yes = install,
                        ) { vm.installSelected(selectedGame) }
                    })
                } else if (s.onlineCrc.isBlank()) {
                    add(Ps2Node.Line("patches.online.unverified", targetUnverified, Ps2LineStyle.DIM))
                }
                fun section(key: String, name: String, list: List<com.armsx2.PatchRepo.Entry>) {
                    if (list.isEmpty()) return
                    add(Ps2Node.Folder(key, "$name (${list.size})", layout = Ps2Layout.ROWS, live = true) {
                        list.map { entry ->
                            Ps2Node.Setting(
                                "patches.online.entry:${entry.source}:${entry.name}", entry.name,
                                Ps2Editor.Toggle({ vm.isSelected(entry) }) { want ->
                                    if (vm.isSelected(entry) != want) vm.toggleOnline(entry)
                                },
                                { if (vm.isSelected(entry)) on else off },
                                description = listOf(if (entry.otherVersion) otherVersion else "", entry.description, entry.source).filter { it.isNotBlank() }.joinToString("\n"),
                            )
                        }
                    })
                }
                section("patches.online.patches", patchesWord, entries.filter { it.source == "patches" })
                section("patches.online.cheats", cheatsWord, entries.filter { it.source != "patches" })
            }
        }
    }

    fun editorPage(): Ps2Node.Folder = Ps2Node.Folder(
        "patches.editor", vm.state.value.editorName.ifBlank { newFile }, layout = Ps2Layout.TEXT, live = true,
        onClose = { vm.closeEditor() },
    ) {
        val s = vm.state.value
        buildList {
            add(Ps2Node.Action("patches.editor.paste", paste) {
                val clip = (context.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager)?.primaryClip
                val pasted = clip?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.coerceToText(context)?.toString().orEmpty()
                if (pasted.isNotBlank()) {
                    // Added under what is there, as the editor's Paste does.
                    val text = vm.state.value.editorText
                    vm.updateEditorText(if (text.isEmpty()) pasted else text.trimEnd() + "\n" + pasted)
                }
            })
            add(Ps2Node.Action("patches.editor.type", typeLine) {
                controller.type(typeLine) { line ->
                    if (line.isNotBlank()) {
                        val text = vm.state.value.editorText
                        vm.updateEditorText(if (text.isEmpty()) line else text.trimEnd() + "\n" + line)
                    }
                }
            })
            if (s.editorPath != null && !s.editorLoading) add(Ps2Node.Action("patches.editor.save", save) {
                vm.saveEditor()
                controller.back()
            })
            add(Ps2Node.Action("patches.editor.cancel", cancel) { controller.back() })
            // The end of a long one (what was added last): a pasted file of thousands of lines was a
            // list of thousands of rows, made again on every read.
            val lines = s.editorText.replace("\r", "").split('\n')
            val from = (lines.size - EDITOR_LINES).coerceAtLeast(0)
            if (from > 0) add(Ps2Node.Line("patches.editor.more", "...", Ps2LineStyle.DIM))
            for (i in from until lines.size) add(Ps2Node.Line("patches.editor.line$i", lines[i].ifEmpty { " " }, Ps2LineStyle.DIM))
        }
    }

    fun fileNode(file: File): Ps2Node.Folder = Ps2Node.Folder(
        "patches.file:${file.absolutePath}", file.name, layout = Ps2Layout.ROWS, live = true,
        options = listOf(
            Ps2Option(edit) { vm.openEditor(file); controller.open(editorPage()) },
            Ps2Option(deleteWord) { controller.ask("$deleteWord\n${file.name}", yes = deleteWord) { vm.delete(file) } },
        ),
        host = { LaunchedEffect(file.absolutePath) { vm.expandLocal(file) } },
    ) {
        val s = vm.state.value
        val cheatsHere = if (s.localExpandedPath == file.absolutePath) s.localCheats else emptyList()
        buildList {
            if (cheatsHere.isEmpty()) add(Ps2Node.Line("patches.file.none", noCheats, Ps2LineStyle.DIM))
            else {
                add(Ps2Node.Action("patches.file.allOn", allOn) { vm.setAllLocalCheats(true) })
                add(Ps2Node.Action("patches.file.allOff", allOff) { vm.setAllLocalCheats(false) })
                cheatsHere.forEach { c ->
                    add(
                        Ps2Node.Setting(
                            "patches.cheat:${c.name}", c.name,
                            Ps2Editor.Toggle({ vm.state.value.localCheats.firstOrNull { it.name == c.name }?.enabled == true }) { want ->
                                val now = vm.state.value.localCheats.firstOrNull { it.name == c.name }?.enabled == true
                                if (now != want) vm.toggleLocalCheat(c.name)
                            },
                            { if (vm.state.value.localCheats.firstOrNull { it.name == c.name }?.enabled == true) on else off },
                            description = c.description.ifBlank { null },
                        ),
                    )
                }
            }
            add(Ps2Node.Action("patches.file.edit", edit) { vm.openEditor(file); controller.open(editorPage()) })
            add(Ps2Node.Action("patches.file.delete", deleteWord) {
                controller.ask("$deleteWord\n${file.name}", yes = deleteWord) {
                    vm.delete(file)
                    controller.back()
                }
            })
        }
    }

    fun bundled(): Ps2Node.Folder = Ps2Node.Folder("patches.bundled", bundledTitle, layout = Ps2Layout.TEXT, live = true) {
        val s = vm.state.value
        buildList {
            add(Ps2Node.Line("patches.bundled.explain", bundledExplain, Ps2LineStyle.BODY))
            add(Ps2Node.Line("patches.bundled.entry", s.bundledEntry, Ps2LineStyle.DIM))
            s.bundledCheats.forEach { c ->
                val unnamed = c.name.equals("Unlabelled", true)
                add(Ps2Node.Line("patches.bundled:${c.name}", if (unnamed) "${c.name} ($alwaysOn)" else c.name, Ps2LineStyle.BODY))
            }
            add(Ps2Node.Action("patches.bundled.extract", extract) { vm.extractBundled() })
        }
    }

    val tools = listOf(
        Ps2Option(addWord) {
            controller.open(Ps2Node.Folder("patches.add", addWord, sub = game?.title, layout = Ps2Layout.ROWS) {
                listOf(
                    Ps2Node.Folder("patches.add.import", importWord, layout = Ps2Layout.ROWS) {
                        listOf(
                            Ps2Node.Action("patches.add.file", importFile) {
                                picker.file(importFile) { vm.import(it) }
                            },
                            Ps2Node.Action("patches.add.folder", importFolder) {
                                picker.folder(importFolder) { vm.importFolder(it) }
                            },
                        )
                    },
                    Ps2Node.Action("patches.add.new", newFile) {
                        if (game == null) controller.tell(targetRequired, error = true)
                        else {
                            vm.newEditor()
                            controller.open(editorPage())
                        }
                    },
                )
            })
        },
        Ps2Option(refresh) { vm.refresh() },
    )

    return { g ->
        game = patchGame(g)
        globalOptions = g == null
        vm.openForGame(g)
        controller.open(
            Ps2Node.Folder(
                "patches.list", title, sub = g?.displayTitle(com.armsx2.EnglishTitles.enabled.value), layout = Ps2Layout.ROWS, live = true, tools = tools,
                onClose = { game = null; vm.cancelOnlineSearch() },
            ) {
                val s = vm.state.value
                buildList {
                    add(Ps2Node.Line("patches.disclaimer", disclaimer, Ps2LineStyle.DIM))
                    add(options())
                    add(online())
                    if (s.bundledEntry.isNotBlank()) add(bundled())
                    add(
                        Ps2Node.Folder("patches.installed", "$installedTitle (${s.files.size})", layout = Ps2Layout.ROWS, live = true) {
                            val files = vm.state.value.files
                            buildList {
                                add(Ps2Node.Line("patches.refresh.hint", refreshHint, Ps2LineStyle.DIM))
                                add(Ps2Node.Line("patches.restart.memory", restartMemory, Ps2LineStyle.DIM))
                                if (files.isEmpty()) add(Ps2Node.Line("patches.installed.none", noFiles, Ps2LineStyle.DIM))
                                else files.forEach { add(fileNode(it)) }
                            }
                        },
                    )
                }
            },
        )
    }
}

/** How many of the cheat editor's last lines it lists. */
private const val EDITOR_LINES = 200
