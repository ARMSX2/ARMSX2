package com.armsx2.ui.patches

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.scrollBy
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.Checkbox
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.viewmodel.compose.viewModel
import com.armsx2.GameInfo
import com.armsx2.PatchRepo
import com.armsx2.i18n.str
import com.armsx2.ui.common.ArmsBackdrop
import com.armsx2.ui.common.ArmsTopBar
import com.armsx2.ui.common.GlassPanel
import com.armsx2.ui.common.PadModal
import com.armsx2.ui.common.PadInput
import com.armsx2.ui.common.ConfirmOverlay
import com.armsx2.ui.common.RoundAction
import com.armsx2.ui.common.SectionTitle
import com.armsx2.ui.common.SettingSwitchRow
import com.armsx2.ui.common.StatusChip
import com.armsx2.ui.settings.controllerFocusable
import com.armsx2.ui.settings.controllerRing
import com.armsx2.ui.settings.ControllerList
import com.armsx2.ui.settings.SettingsControllerNav
import java.io.File

@Composable
fun PatchManagerScreen(onBack: () -> Unit, game: GameInfo? = null, viewModel: PatchManagerViewModel = viewModel()) {
    val state = viewModel.state.value
    val target = patchGame(game)
    // ★ Stop any online scan when this leaves the screen.
    //
    // The scan downloads and regex-scans four multi-megabyte repository trees. Left running it
    // competes with the emulator for CPU, which on a low-end device costs full speed and heats
    // the phone badly — reported on a Helio G99, where returning to the game did not stop it.
    // The ViewModel is Activity-scoped and shared with the settings tab, so it does NOT clear
    // just because the user navigated away; this is what actually ends the work.
    androidx.compose.runtime.DisposableEffect(Unit) {
        onDispose { viewModel.cancelOnlineSearch() }
    }
    var addOpen by remember(target?.uri) { mutableStateOf(false) }
    // Keyed on the game (this screen shares one Activity-scoped VM with the settings tab), and
    // resets the online browser first so a previous game's fetched results don't linger here.
    LaunchedEffect(game?.uri, target?.uri) { viewModel.openForGame(game) }
    LaunchedEffect(com.armsx2.ui.InGameOverlay.settingsScope.value) { viewModel.refresh() }
    // Options on the left, files on the right: the controller keeps to a column and crosses with
    // Left/Right.
    com.armsx2.ui.settings.ColumnControllerNav()

    ArmsBackdrop {
        Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState())) {
            ArmsTopBar(
                title = str("patches.dialog.patchesAndCheats"),
                // Reachable by the controller, so Up from the first control comes back to the top of
                // the screen; with nothing above that control, the page could not scroll back to it.
                leading = { RoundAction("←", str("action.back"), onBack, controllerId = "patches.top.back") },
                actions = {
                    RoundAction("＋", str("patches.add"), { addOpen = true }, controllerId = "patches.top.add")
                    RoundAction("↻", str("games.card.refresh"), viewModel::refresh, controllerId = "patches.top.refresh")
                },
            )
            PatchDisclaimer()
            OnlineBrowser(state, viewModel, target, Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 4.dp))
            BoxWithConstraints(Modifier.fillMaxWidth()) {
                val compact = maxWidth < 820.dp
                if (compact) {
                    Column(Modifier.fillMaxWidth().padding(horizontal = 8.dp)) {
                        PatchOptions(state, viewModel, Modifier.fillMaxWidth())
                        Spacer(Modifier.padding(top = 10.dp))
                        PatchFiles(state, viewModel, Modifier.fillMaxWidth())
                    }
                } else {
                    Row(
                        Modifier.fillMaxWidth().padding(start = 8.dp, end = 8.dp, bottom = 8.dp),
                        horizontalArrangement = Arrangement.spacedBy(14.dp),
                    ) {
                        PatchOptions(state, viewModel, Modifier.width(310.dp))
                        PatchFiles(state, viewModel, Modifier.weight(1f))
                    }
                }
            }
        }
    }
    PatchAddMenu(addOpen, target, state, viewModel) { addOpen = false }
    if (state.editorPath != null) {
        PnachEditor(state, viewModel)
    }
    (state.error ?: state.message)?.let { message ->
        androidx.compose.runtime.DisposableEffect(Unit) {
            com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.POPUP_OPEN)
            onDispose { com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.POPUP_CLOSE) }
        }
        com.armsx2.ui.common.NotifyOverlay(
            title = if (state.error == null) str("action.ok") else str("patches.dialog.patchesAndCheats"),
            message = message,
            onDismiss = viewModel::dismissMessage,
            idPrefix = "patches.message",
        )
    }
}

@Composable
private fun PatchAddMenu(
    open: Boolean,
    game: GameInfo?,
    state: PatchManagerUiState,
    viewModel: PatchManagerViewModel,
    onClose: () -> Unit,
) {
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        uri?.let(viewModel::import)
    }
    val folderPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        uri?.let(viewModel::importFolder)
    }
    var choosingImport by remember(open, game?.uri) { mutableStateOf(false) }
    if (!open) return
    PadModal(
        key = "patches.add",
        onDismiss = if (choosingImport) ({ choosingImport = false }) else onClose,
        initialFocusId = "patches.add.cancel",
    ) {
        Surface(
            Modifier.widthIn(max = 380.dp).padding(16.dp),
            shape = RoundedCornerShape(18.dp),
            color = MaterialTheme.colorScheme.surface,
        ) {
            Column(Modifier.padding(18.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(str(if (choosingImport) "patches.import.combined" else "patches.add"),
                    style = MaterialTheme.typography.titleMedium)
                Text(game?.title ?: str("patches.import.noTarget"), style = MaterialTheme.typography.bodySmall)
                if (game != null) Text(
                    listOf(state.onlineSerial, state.onlineCrc).filter { it.isNotBlank() }.joinToString(" · ")
                        .ifBlank { str("patches.target.unverified") },
                    style = MaterialTheme.typography.bodySmall,
                )
                if (choosingImport) {
                    PatchMenuAction("patches.add.file", str("patches.import.file")) {
                        onClose()
                        picker.launch(arrayOf("text/plain", "application/octet-stream", "*/*"))
                    }
                    PatchMenuAction("patches.add.folder", str("patches.import.folderChoice")) {
                        onClose()
                        folderPicker.launch(null)
                    }
                } else if (!state.importing && !state.installing) {
                    PatchMenuAction("patches.add.import", str("patches.import.combined")) {
                        choosingImport = true
                    }
                    if (game != null) PatchMenuAction("patches.add.new", str("patches.editor.new")) {
                        onClose()
                        viewModel.newEditor()
                    }
                }
                PatchMenuAction("patches.add.cancel", str(if (choosingImport) "action.back" else "action.cancel")) {
                    if (choosingImport) choosingImport = false else onClose()
                }
            }
        }
    }
}

@Composable
private fun PatchMenuAction(id: String, label: String, action: () -> Unit) {
    OutlinedButton(onClick = action,
        modifier = Modifier.fillMaxWidth().controllerFocusable(id, onConfirm = action)) {
        Text(label)
    }
}

/**
 * Raw .pnach text editor.
 *
 * A plain text buffer, not a structured code form: pnach is what people copy off the web, headers
 * and comments included, so anything that re-serialised it would mangle the paste.
 *
 * The explicit Paste button matters more than it looks — on a handheld with no touchscreen there is
 * no way to reach the long-press paste menu, which is most of why "paste a code you found" didn't
 * work here before.
 */
@Composable
private fun PnachEditor(state: PatchManagerUiState, viewModel: PatchManagerViewModel) {
    val clipboard = androidx.compose.ui.platform.LocalClipboardManager.current
    PadModal(
        key = "patches.editor",
        onDismiss = viewModel::closeEditor,
        initialFocusId = "patches.editor.cancel",
    ) {
        Surface(
            Modifier.fillMaxSize().padding(10.dp),
            shape = RoundedCornerShape(18.dp),
            color = MaterialTheme.colorScheme.surface,
            border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.5f)),
        ) {
            Column(Modifier.fillMaxSize().padding(12.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(
                        state.editorName.ifBlank { str("patches.editor.new") },
                        style = MaterialTheme.typography.titleSmall,
                        modifier = Modifier.weight(1f),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    val paste = {
                        clipboard.getText()?.text?.let { pasted ->
                            // Append rather than replace: the buffer already holds a gametitle line
                            // (new file) or the user's existing codes (edit), and clobbering either
                            // is never what "paste" is meant to do.
                            viewModel.updateEditorText(
                                if (state.editorText.isEmpty()) pasted
                                else state.editorText.trimEnd() + "\n" + pasted,
                            )
                        }
                        Unit
                    }
                    if (!state.editorLoading) TextButton(
                        onClick = paste,
                        modifier = Modifier.controllerFocusable("patches.editor.paste", onConfirm = paste),
                    ) { Text(str("patches.editor.paste")) }
                    val codePlaceholder = str("patches.editor.placeholder")
                    val typeLine = {
                        com.armsx2.ui.home.LibraryKeyboard.open(
                            "", placeholder = com.armsx2.i18n.I18n.get("patches.editor.placeholder"), punctuation = true,
                            onDone = { line ->
                                if (line.isNotBlank()) viewModel.updateEditorText(
                                    viewModel.state.value.editorText.trimEnd() + "\n" + line)
                            },
                        )
                    }
                    if (!state.editorLoading) {
                        TextButton(onClick = typeLine,
                            modifier = Modifier.controllerFocusable("patches.editor.type", onConfirm = typeLine)) {
                            Text(str("patches.editor.typeLine"))
                        }
                    }
                    TextButton(
                        onClick = viewModel::closeEditor,
                        modifier = Modifier.controllerFocusable("patches.editor.cancel", onConfirm = viewModel::closeEditor),
                    ) { Text(str("action.cancel")) }
                    TextButton(
                        onClick = viewModel::saveEditor,
                        enabled = !state.editorLoading,
                        modifier = Modifier.controllerFocusable("patches.editor.save", onConfirm = { if (!state.editorLoading) viewModel.saveEditor() }),
                    ) { Text(str("action.save")) }
                }
                Spacer(Modifier.height(6.dp))
                OutlinedTextField(
                    value = state.editorText,
                    onValueChange = viewModel::updateEditorText,
                    enabled = !state.editorLoading,
                    modifier = Modifier.fillMaxSize(),
                    textStyle = MaterialTheme.typography.bodySmall.copy(
                        fontFamily = androidx.compose.ui.text.font.FontFamily.Monospace,
                    ),
                    placeholder = { Text(str("patches.editor.placeholder")) },
                )
            }
        }
    }
}

// Outdated cheats/patches (built for the old 1.7 core) are our #1 cause of false "it broke
// in the new version" reports — this warning sits on both patch-screen entry points.
@Composable
private fun PatchDisclaimer() {
    Surface(
        modifier = Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 4.dp),
        shape = RoundedCornerShape(16.dp),
        color = MaterialTheme.colorScheme.surfaceVariant,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.45f)),
    ) {
        Row(
            Modifier.padding(horizontal = 14.dp, vertical = 12.dp),
            horizontalArrangement = Arrangement.spacedBy(12.dp),
            verticalAlignment = Alignment.Top,
        ) {
            Text("⚠", color = MaterialTheme.colorScheme.primary, fontWeight = FontWeight.Bold)
            Text(str("patches.disclaimer"), style = MaterialTheme.typography.bodySmall)
        }
    }
}

/**
 * Cheats/patches as a Settings-hub tab — lets users manage PNACH cheats outside a game.
 * Reuses the full PatchManager stack (per-cheat toggles + online browser); it just drops
 * the screen chrome (ArmsBackdrop / ArmsTopBar / own scroll) since the settings hub
 * already supplies those, and re-surfaces Import/Refresh as an inline action row.
 */
@Composable
fun PatchesSettingsTab(game: GameInfo? = null, viewModel: PatchManagerViewModel = viewModel()) {
    val state = viewModel.state.value
    val target = patchGame(game)
    // ★ Stop any online scan when this leaves the screen.
    //
    // The scan downloads and regex-scans four multi-megabyte repository trees. Left running it
    // competes with the emulator for CPU, which on a low-end device costs full speed and heats
    // the phone badly — reported on a Helio G99, where returning to the game did not stop it.
    // The ViewModel is Activity-scoped and shared with the settings tab, so it does NOT clear
    // just because the user navigated away; this is what actually ends the work.
    androidx.compose.runtime.DisposableEffect(Unit) {
        onDispose { viewModel.cancelOnlineSearch() }
    }
    var addOpen by remember(target?.uri) { mutableStateOf(false) }
    // Keyed on the game, not Unit: the scope switch above hands this tab a different game
    // (the game, or null for Global), and refresh() is what re-reads the tier. Keyed on
    // Unit it read once and then showed the wrong tier's values for the rest of the visit.
    // resetOnlineForGame() first, so a previous game's fetched cheats/patches don't linger in
    // this game's browser (the fetch is manual, so nothing else clears them).
    LaunchedEffect(game?.uri, target?.uri) { viewModel.openForGame(game) }
    LaunchedEffect(com.armsx2.ui.InGameOverlay.settingsScope.value) { viewModel.refresh() }

    Column(Modifier.fillMaxWidth()) {
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 4.dp),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            RoundAction("＋", str("patches.add"), { addOpen = true }, controllerId = "patches.top.add")
            RoundAction("↻", str("games.card.refresh"), viewModel::refresh, controllerId = "patches.top.refresh")
        }
        PatchDisclaimer()
        OnlineBrowser(state, viewModel, target, Modifier.fillMaxWidth().padding(horizontal = 8.dp, vertical = 4.dp))
        BoxWithConstraints(Modifier.fillMaxWidth()) {
            val compact = maxWidth < 820.dp
            if (compact) {
                Column(Modifier.fillMaxWidth().padding(horizontal = 8.dp)) {
                    PatchOptions(state, viewModel, Modifier.fillMaxWidth())
                    Spacer(Modifier.padding(top = 10.dp))
                    PatchFiles(state, viewModel, Modifier.fillMaxWidth())
                }
            } else {
                Row(
                    Modifier.fillMaxWidth().padding(start = 8.dp, end = 8.dp, bottom = 8.dp),
                    horizontalArrangement = Arrangement.spacedBy(14.dp),
                ) {
                    PatchOptions(state, viewModel, Modifier.width(310.dp))
                    PatchFiles(state, viewModel, Modifier.weight(1f))
                }
            }
        }
        HostFilesystemSection(com.armsx2.ui.InGameOverlay.settingsState)
    }
    PatchAddMenu(addOpen, target, state, viewModel) { addOpen = false }
    if (state.editorPath != null) PnachEditor(state, viewModel)
    (state.error ?: state.message)?.let { message ->
        androidx.compose.runtime.DisposableEffect(Unit) {
            com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.POPUP_OPEN)
            onDispose { com.armsx2.MenuSfx.play(com.armsx2.MenuSfx.Event.POPUP_CLOSE) }
        }
        com.armsx2.ui.common.NotifyOverlay(
            title = if (state.error == null) str("action.ok") else str("patches.dialog.patchesAndCheats"),
            message = message,
            onDismiss = viewModel::dismissMessage,
            idPrefix = "patches.message",
        )
    }
}

@Composable
private fun PatchOptions(state: PatchManagerUiState, viewModel: PatchManagerViewModel, modifier: Modifier) {
    GlassPanel(modifier) {
        Column(verticalArrangement = Arrangement.spacedBy(7.dp)) {
            val hardcore = com.armsx2.runtime.MainActivityRuntime.eState.value != com.armsx2.EmuState.STOPPED &&
                com.armsx2.ui.InGameOverlay.hardcoreOn.value
            SectionTitle(str("ra.options.header"), str(if (viewModel.editingGame()) "scope.game" else "scope.global"))
            if (hardcore) Text(str("patches.hardcoreNoticeCheatsDisabled"), style = MaterialTheme.typography.bodySmall)
            SettingSwitchRow(
                str(if (hardcore) "patches.cheats.labelHardcore" else "patches.cheats.label"), str("patches.pasteImportHint"), state.settings.emuCore.enableCheats,
                onCheckedChange = { value -> viewModel.update { it.copy(emuCore = it.emuCore.copy(enableCheats = value)) } },
                modifier = Modifier.controllerFocusable(
                    "patches.enableCheats",
                    onConfirm = { viewModel.update { it.copy(emuCore = it.emuCore.copy(enableCheats = !state.settings.emuCore.enableCheats)) } },
                ),
            )
            SettingSwitchRow(
                // Own description rather than the shared "applies at boot" line: this one silently
                // auto-applies a patch to every game that has one, which reads nothing like
                // "enable widescreen patches" and cost a long GT4 rendering hunt to track down.
                str("patches.widescreen.label"), str("patches.widescreen.description"), state.settings.emuCore.enableWideScreenPatches,
                onCheckedChange = { value -> viewModel.update { it.copy(emuCore = it.emuCore.copy(enableWideScreenPatches = value)) } },
                modifier = Modifier.controllerFocusable(
                    "patches.widescreen",
                    onConfirm = { viewModel.update { it.copy(emuCore = it.emuCore.copy(enableWideScreenPatches = !state.settings.emuCore.enableWideScreenPatches)) } },
                ),
            )
            SettingSwitchRow(
                str("patches.noInterlacing.label"), str("patches.applyAtBoot"), state.settings.emuCore.enableNoInterlacingPatches,
                onCheckedChange = { value -> viewModel.update { it.copy(emuCore = it.emuCore.copy(enableNoInterlacingPatches = value)) } },
                modifier = Modifier.controllerFocusable(
                    "patches.noInterlacing",
                    onConfirm = { viewModel.update { it.copy(emuCore = it.emuCore.copy(enableNoInterlacingPatches = !state.settings.emuCore.enableNoInterlacingPatches)) } },
                ),
            )

        }
    }
}

@Composable
internal fun HostFilesystemSection(state: androidx.compose.runtime.MutableState<com.armsx2.config.Settings>) {
    fun update(value: Boolean) {
        val current = state.value
        com.armsx2.ui.InGameOverlay.saveSettings(current.copy(emuCore = current.emuCore.copy(hostFs = value)))
    }
    Column(Modifier.fillMaxWidth().padding(horizontal = 8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        SectionTitle(str("patches.hostFs.section"))
            SettingSwitchRow(
                str("patches.hostFs.label"), str("patches.hostFs.description"), state.value.emuCore.hostFs,
                onCheckedChange = { value -> update(value) },
                modifier = Modifier.controllerFocusable(
                    "patches.hostFs",
                    onConfirm = { update(!state.value.emuCore.hostFs) },
                ),
            )
            // Where host: actually reads from. Worth stating outright: on Android the root
            // CANNOT be the folder holding the disc, because a SAF content:// URI has no
            // parent directory to derive one from (see Hle_SetHostRoot). Without this line
            // the natural assumption is "next to the ISO", which silently reads nothing.
            if (state.value.emuCore.hostFs) {
                Text(
                    str("patches.hostFs.folder") + "\n" + str("patches.hostFs.stateWarning"),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(start = 16.dp, end = 16.dp, bottom = 10.dp),
                )
            }
    }
}

@Composable
private fun OnlineBrowser(
    state: PatchManagerUiState,
    viewModel: PatchManagerViewModel,
    game: GameInfo?,
    modifier: Modifier,
) {
    var chooseSource by remember(game?.uri) { mutableStateOf(false) }
    var confirmInstall by remember(game?.uri, state.onlineSelected, state.onlineSerial, state.onlineCrc) { mutableStateOf(false) }
    val forThisGame = game != null && state.onlineForGameKey == game.uri.toString()
    val entries = if (forThisGame) state.onlineEntries else emptyList()
    val searching = forThisGame && (state.onlineLoading || state.largeLoading)
    val canInstall = viewModel.canInstall(game)
    GlassPanel(modifier) {
        Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
            SectionTitle(str("patches.online.fetch"), game?.title)
            if (game == null) {
                Text(str("patches.target.required"), style = MaterialTheme.typography.bodySmall)
            } else {
                if (state.onlineTitle.isNotBlank() && forThisGame)
                    Text(state.onlineTitle, style = MaterialTheme.typography.titleSmall)
                if (forThisGame && state.onlineSerial.isNotBlank()) {
                    Text(listOf(state.onlineSerial, state.onlineCrc).filter { it.isNotBlank() }.joinToString(" · "),
                        style = MaterialTheme.typography.bodySmall)
                }
                if (forThisGame && state.onlineCrc.isBlank() && entries.isNotEmpty())
                    Text(str("patches.target.unverified"), style = MaterialTheme.typography.bodySmall)
                if (searching) {
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        CircularProgressIndicator(Modifier.size(20.dp), strokeWidth = 2.dp)
                        Spacer(Modifier.width(10.dp))
                        Text(str(if (state.largeLoading) "patches.online.large.loading" else "patches.online.loading"))
                    }
                    Text(str("patches.online.loading.hint"), style = MaterialTheme.typography.bodySmall)
                    TextButton(onClick = viewModel::cancelOnlineSearch,
                        modifier = Modifier.controllerFocusable("patches.online.stop", onConfirm = viewModel::cancelOnlineSearch)) {
                        Text(str("action.cancel"))
                    }
                } else if (!state.installing && !state.importing) {
                    Button(onClick = { chooseSource = true },
                        modifier = Modifier.controllerFocusable("patches.online.fetch", onConfirm = { chooseSource = true })) {
                        Text(str("action.search"))
                    }
                }
                if (entries.isNotEmpty()) {
                    Button(
                        onClick = { confirmInstall = true },
                        enabled = canInstall,
                        modifier = if (canInstall) Modifier.controllerFocusable(
                            "patches.online.install", onConfirm = { confirmInstall = true }) else Modifier,
                    ) {
                        Text("${str("patches.online.install")} (${state.onlineSelected.size})")
                    }
                    val (patches, cheats) = remember(entries) { entries.partition { it.source == "patches" } }
                    if (patches.isNotEmpty()) {
                        CollapsibleOnlineSection("${str("patches.section.patches")} (${patches.size})", initiallyExpanded = true) {
                            OnlineEntries("patches.online.patches", patches, viewModel)
                        }
                    }
                    if (cheats.isNotEmpty()) {
                        CollapsibleOnlineSection("${str("patches.section.cheats")} (${cheats.size})", initiallyExpanded = false) {
                            OnlineEntries("patches.online.cheats", cheats, viewModel)
                        }
                    }
                }
            }
        }
    }
    if (chooseSource) {
        PadModal(key = "patches.online.sources", onDismiss = { chooseSource = false },
            initialFocusId = "patches.online.standard") {
            Surface(Modifier.widthIn(max = 400.dp).padding(16.dp), shape = RoundedCornerShape(18.dp),
                color = MaterialTheme.colorScheme.surface) {
                Column(Modifier.padding(18.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(str("patches.online.sources"), style = MaterialTheme.typography.titleMedium)
                    PatchMenuAction("patches.online.standard", str("patches.online.standard")) {
                        chooseSource = false
                        viewModel.search(game, expanded = false)
                    }
                    PatchMenuAction("patches.online.expanded", str("patches.online.expanded")) {
                        chooseSource = false
                        viewModel.search(game, expanded = true)
                    }
                    Text(str("patches.online.large.hint"), style = MaterialTheme.typography.bodySmall)
                    PatchMenuAction("patches.online.cancel", str("action.cancel")) { chooseSource = false }
                }
            }
        }
    }
    if (confirmInstall && canInstall) {
        ConfirmOverlay(
            title = str("patches.online.install"),
            message = "${game?.title.orEmpty()}\n${state.onlineSerial} · ${state.onlineCrc}\n" +
                "${str("patches.install.confirm")} ${state.onlineSelected.size}\n${str("patches.restart.memory")}",
            confirmLabel = str("patches.online.install"),
            onConfirm = { confirmInstall = false; viewModel.installSelected(game) },
            onDismiss = { confirmInstall = false },
            idPrefix = "patches.install",
        )
    }
}

/** The surrounding settings page scrolls too. Leave room to scroll it outside the list. */
@Composable
private fun PatchList(
    id: String,
    count: Int,
    onToggle: (Int) -> Unit,
    row: @Composable (Int) -> Unit,
) {
    if (count == 0) return
    val cursor = remember(id, count) { ControllerList(count) }
    val state = rememberLazyListState()
    val selected = SettingsControllerNav.isSelected(id)
    val index = if (selected && PadInput.active.value) cursor.index else -1
    LaunchedEffect(cursor, selected, index) {
        if (!selected) return@LaunchedEffect
        if (index < 0) {
            // A swipe must not leave Confirm pointing at a row that scrolled away.
            snapshotFlow { state.layoutInfo }.collect { layout ->
                val visible = layout.visibleItemsInfo
                val first = visible.firstOrNull { it.offset >= layout.viewportStartOffset } ?: return@collect
                val last = visible.lastOrNull { it.offset + it.size <= layout.viewportEndOffset } ?: return@collect
                if (first.index <= last.index && last.index < count) cursor.keepVisible(first.index, last.index)
            }
            return@LaunchedEffect
        }
        val layout = state.layoutInfo
        val item = layout.visibleItemsInfo.firstOrNull { it.index == index }
        when {
            item == null -> state.scrollToItem(index)
            item.offset < layout.viewportStartOffset -> state.scrollBy((item.offset - layout.viewportStartOffset).toFloat())
            item.offset + item.size > layout.viewportEndOffset ->
                state.scrollBy((item.offset + item.size - layout.viewportEndOffset).toFloat())
        }
    }
    LazyColumn(
        modifier = Modifier.fillMaxWidth()
            .heightIn(max = (LocalConfiguration.current.screenHeightDp.dp * 0.6f).coerceAtMost(400.dp))
            .controllerFocusable(id, ring = false, list = cursor, onConfirm = { onToggle(cursor.index) }),
        state = state,
        verticalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        items(count) { i ->
            Box(if (i == index) Modifier.controllerRing() else Modifier) { row(i) }
        }
    }
}

@Composable
private fun OnlineEntries(id: String, entries: List<PatchRepo.Entry>, viewModel: PatchManagerViewModel) {
    PatchList(id, entries.size, { viewModel.toggleOnline(entries[it]) }) { i ->
        val entry = entries[i]
        OnlineEntryRow(entry, viewModel.isSelected(entry)) { viewModel.toggleOnline(entry) }
    }
}

@Composable
private fun OnlineEntryRow(entry: PatchRepo.Entry, checked: Boolean, onToggle: () -> Unit) {
    Surface(
        onClick = onToggle,
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(14.dp),
        color = if (checked) MaterialTheme.colorScheme.primaryContainer else MaterialTheme.colorScheme.surface,
        border = BorderStroke(
            1.dp,
            if (checked) MaterialTheme.colorScheme.primary.copy(alpha = 0.5f) else MaterialTheme.colorScheme.outline.copy(alpha = 0.42f),
        ),
    ) {
        Row(Modifier.padding(horizontal = 10.dp, vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
            Checkbox(checked = checked, onCheckedChange = { onToggle() })
            Spacer(Modifier.width(6.dp))
            Column(Modifier.weight(1f)) {
                Text(entry.name, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                if (entry.otherVersion)
                    Text(str("patches.online.otherVersion"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
                if (entry.description.isNotBlank()) {
                    Text(entry.description, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
                }
            }
            Spacer(Modifier.width(8.dp))
            StatusChip(entry.source)
        }
    }
}

/** Unlike the shared section header, this drops the list when collapsed. */
@Composable
private fun CollapsibleOnlineSection(
    title: String,
    initiallyExpanded: Boolean,
    content: @Composable () -> Unit,
) {
    var expanded by remember { mutableStateOf(initiallyExpanded) }
    Surface(
        onClick = { expanded = !expanded },
        shape = RoundedCornerShape(12.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.45f),
        modifier = Modifier.fillMaxWidth().controllerFocusable(
            "patches.online.section.$title", RoundedCornerShape(12.dp), onConfirm = { expanded = !expanded },
        ),
    ) {
        Row(Modifier.padding(horizontal = 12.dp, vertical = 10.dp), verticalAlignment = Alignment.CenterVertically) {
            Text(
                if (expanded) "▾" else "▸",
                style = MaterialTheme.typography.titleMedium,
                color = MaterialTheme.colorScheme.primary,
            )
            Spacer(Modifier.width(10.dp))
            Text(title, style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
        }
    }
    if (expanded) {
        Column(verticalArrangement = Arrangement.spacedBy(8.dp)) { content() }
    }
}

@Composable
private fun PatchFiles(state: PatchManagerUiState, viewModel: PatchManagerViewModel, modifier: Modifier) {
    // The whole installed list folds away. A pnach pulled from the downloader can carry hundreds of
    // codes, and with the list open there was no way past it to the rest of the screen.
    var listOpen by androidx.compose.runtime.saveable.rememberSaveable { mutableStateOf(true) }
    Column(modifier) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable { listOpen = !listOpen }
                .controllerFocusable("patches.installed", onConfirm = { listOpen = !listOpen }),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            SectionTitle(
                str("patches.installedHeader"),
                state.files.size.toString(),
                Modifier.weight(1f),
            )
            if (state.files.isNotEmpty()) {
                Text(
                    if (listOpen) "▾" else "▸",
                    style = MaterialTheme.typography.titleLarge,
                    color = MaterialTheme.colorScheme.primary,
                    modifier = Modifier.padding(horizontal = 8.dp),
                )
            }
        }
        Text(str("patches.refresh.hint"), style = MaterialTheme.typography.bodySmall)
        Text(str("patches.restart.memory"), style = MaterialTheme.typography.bodySmall)
        if (state.bundledEntry.isNotBlank()) {
            BundledPatchCard(
                entry = state.bundledEntry,
                cheats = state.bundledCheats,
                unlabelled = state.bundledUnlabelled,
                onExtract = viewModel::extractBundled,
            )
            Spacer(Modifier.height(8.dp))
        }
        if (state.files.isEmpty()) {
            PatchFilesEmptyState()
        } else if (listOpen) {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                state.files.forEach { file ->
                    val expanded = state.localExpandedPath == file.absolutePath
                    PatchFileRow(
                        file = file,
                        expanded = expanded,
                        cheats = if (expanded) state.localCheats else emptyList(),
                        onExpand = { viewModel.expandLocal(file) },
                        onToggleCheat = viewModel::toggleLocalCheat,
                        onSetAllCheats = viewModel::setAllLocalCheats,
                        onEdit = { viewModel.openEditor(file) },
                        onDelete = { viewModel.delete(file) },
                    )
                }
            }
        }
    }
}

/**
 * What ARMSX2's own patches.zip is doing to this game.
 *
 * Exists because that was previously invisible: the OSD would say "3 game patches are active" and
 * the manager showed an empty list, because it only knows about files on disk. Reported by Rei
 * Ayanami, who correctly concluded there was nothing to find.
 */
@Composable
private fun BundledPatchCard(
    entry: String,
    cheats: List<PatchRepo.LocalCheat>,
    unlabelled: Int,
    onExtract: () -> Unit,
) {
    Surface(
        Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(16.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.6f),
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.46f)),
    ) {
        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(
                str("patches.bundled.header"),
                style = MaterialTheme.typography.titleSmall,
                fontWeight = FontWeight.SemiBold,
            )
            Text(
                str("patches.bundled.explain"),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            Text(entry, style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            cheats.forEach { cheat ->
                val unnamed = cheat.name.equals("Unlabelled", true)
                Text(
                    if (unnamed) "• ${cheat.name} (${str("patches.bundled.alwaysOn")})" else "• ${cheat.name}",
                    style = MaterialTheme.typography.bodySmall,
                    color = if (unnamed) MaterialTheme.colorScheme.primary
                            else MaterialTheme.colorScheme.onSurface,
                )
            }
            TextButton(
                onClick = onExtract,
                modifier = Modifier.controllerFocusable("patches.bundled.extract", onConfirm = onExtract),
            ) { Text(str("patches.bundled.extract")) }
        }
    }
}

@Composable
private fun PatchFilesEmptyState() {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(20.dp),
        color = MaterialTheme.colorScheme.surface,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.42f)),
        tonalElevation = 1.dp,
    ) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 18.dp, vertical = 18.dp),
            horizontalArrangement = Arrangement.spacedBy(14.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Surface(
                shape = RoundedCornerShape(14.dp),
                color = MaterialTheme.colorScheme.primaryContainer,
            ) {
                BoxWithConstraints(
                    modifier = Modifier.size(48.dp),
                    contentAlignment = Alignment.Center,
                ) {
                    Text(
                        text = "✦",
                        style = MaterialTheme.typography.headlineSmall,
                        color = MaterialTheme.colorScheme.onPrimaryContainer,
                    )
                }
            }
            Column(Modifier.weight(1f)) {
                Text(
                    text = str("patches.noFilesInstalled"),
                    style = MaterialTheme.typography.titleMedium,
                    fontWeight = FontWeight.Bold,
                )
                Spacer(Modifier.height(4.dp))
                Text(
                    text = str("patches.pasteImportHint"),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}

@Composable
private fun PatchFileRow(
    file: File,
    expanded: Boolean,
    cheats: List<PatchRepo.LocalCheat>,
    onExpand: () -> Unit,
    onToggleCheat: (Int) -> Unit,
    onSetAllCheats: (Boolean) -> Unit,
    onEdit: () -> Unit,
    onDelete: () -> Unit,
) {
    Surface(
        Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(16.dp),
        color = MaterialTheme.colorScheme.surface,
        border = BorderStroke(1.dp, MaterialTheme.colorScheme.outline.copy(alpha = 0.46f)),
    ) {
        Column {
            Row(
                Modifier.fillMaxWidth().clickable(onClick = onExpand).controllerFocusable("patches.file.${file.absolutePath}", onConfirm = onExpand).padding(14.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(if (expanded) "▾" else "▸", color = MaterialTheme.colorScheme.primary)
                Spacer(Modifier.width(12.dp))
                Column(Modifier.weight(1f)) {
                    Text(file.name, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text(file.parentFile?.name.orEmpty(), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
            if (expanded) {
                var confirmDelete by remember(file.absolutePath) { mutableStateOf(false) }
                Row(Modifier.fillMaxWidth().padding(horizontal = 14.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    TextButton(onClick = onEdit, modifier = Modifier.controllerFocusable("patches.file.${file.absolutePath}.edit", onConfirm = onEdit)) { Text(str("action.edit")) }
                    TextButton(onClick = { confirmDelete = true }, modifier = Modifier.controllerFocusable("patches.file.${file.absolutePath}.delete", onConfirm = { confirmDelete = true })) { Text(str("action.delete")) }
                }
                if (confirmDelete) ConfirmOverlay(
                    title = str("action.delete"),
                    message = file.name,
                    confirmLabel = str("action.delete"),
                    destructive = true,
                    onConfirm = { confirmDelete = false; onDelete() },
                    onDismiss = { confirmDelete = false },
                    idPrefix = "patches.delete",
                )
                if (cheats.isEmpty()) {
                    Text(
                        str("patches.local.noCheats"),
                        Modifier.padding(start = 42.dp, end = 14.dp, bottom = 12.dp),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                } else {
                    Column(Modifier.padding(start = 34.dp, end = 12.dp, bottom = 8.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                        // Above the list, not below it: a community pnach can run to a hundred
                        // entries, and a control you have to scroll past all of them to reach is
                        // no better than flipping them one at a time.
                        if (cheats.size > 1) {
                            Row(
                                Modifier.fillMaxWidth().padding(bottom = 4.dp),
                                horizontalArrangement = Arrangement.spacedBy(8.dp),
                            ) {
                                val anyOff = cheats.any { !it.enabled }
                                val anyOn = cheats.any { it.enabled }
                                TextButton(
                                    onClick = { onSetAllCheats(true) },
                                    enabled = anyOff,
                                    modifier = Modifier.controllerFocusable(
                                        "patches.allOn.${file.absolutePath}",
                                        onConfirm = { if (anyOff) onSetAllCheats(true) },
                                    ),
                                ) { Text(str("patches.action.allOn")) }
                                TextButton(
                                    onClick = { onSetAllCheats(false) },
                                    enabled = anyOn,
                                    modifier = Modifier.controllerFocusable(
                                        "patches.allOff.${file.absolutePath}",
                                        onConfirm = { if (anyOn) onSetAllCheats(false) },
                                    ),
                                ) { Text(str("patches.action.allOff")) }
                            }
                        }
                        PatchList("patches.cheats.${file.absolutePath}", cheats.size, onToggleCheat) { i ->
                            LocalCheatRow(cheats[i]) { onToggleCheat(i) }
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun LocalCheatRow(cheat: PatchRepo.LocalCheat, onToggle: () -> Unit) {
    Row(
        Modifier.fillMaxWidth().clickable(onClick = onToggle).padding(vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f)) {
            Text(cheat.name, style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (cheat.description.isNotBlank()) {
                Text(cheat.description, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant, maxLines = 2, overflow = TextOverflow.Ellipsis)
            }
        }
        Spacer(Modifier.width(8.dp))
        Switch(checked = cheat.enabled, onCheckedChange = { onToggle() })
    }
}
