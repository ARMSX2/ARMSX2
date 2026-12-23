package com.armsx2.ui.patches

import android.app.Application
import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.armsx2.GameInfo
import com.armsx2.PatchRepo
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.config.ConfigStore
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.i18n.I18n
import com.armsx2.DiscIdentity
import com.armsx2.ui.InGameOverlay
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kr.co.iefriends.pcsx2.NativeApp

data class PatchManagerUiState(
    val settings: Settings = Settings(),
    val files: List<File> = emptyList(),
    // Online patch/cheat browser (backed by PatchRepo — GitHub PNACH repos by serial).
    val onlineLoading: Boolean = false,
    val onlineTitle: String = "",
    val onlineEntries: List<PatchRepo.Entry> = emptyList(),
    val onlineSelected: Set<String> = emptySet(),
    val onlineSerial: String = "",
    val onlineCrc: String = "",
    // Which game these online results were fetched for (its uri, or "" for none). The whole
    // patch UI shares ONE Activity-scoped ViewModel, so without this a previous game's results
    // linger into the next game's tab. The browser only renders onlineEntries when this equals
    // the game currently on screen — a hard guard that survives any missed lifecycle reset.
    val onlineForGameKey: String = "",
    // The large cheat database's own search ([PatchManagerViewModel.fetchLargeCheats]).
    val largeLoading: Boolean = false,
    val standardSearched: Boolean = false,
    val installing: Boolean = false,
    val importing: Boolean = false,
    // Local per-cheat manager: the expanded file's parsed cheats (name/enabled).
    val localExpandedPath: String? = null,
    val localCheats: List<PatchRepo.LocalCheat> = emptyList(),
    // What the BUNDLED patches.zip applies to this game. Invisible until now: the manager only
    // ever listed files on disk, so the patches we ship applied with nothing to show for them.
    val bundledEntry: String = "",
    val bundledCheats: List<PatchRepo.LocalCheat> = emptyList(),
    val bundledUnlabelled: Int = 0,
    // Raw .pnach text editor (#hanafuda: "add the cheat editor back so I can paste codes I grabbed
    // from the web"). Null path = closed. editorNew distinguishes "create" from "edit" so Save
    // knows whether it has to invent a filename.
    val editorPath: String? = null,
    val editorName: String = "",
    val editorText: String = "",
    val editorNew: Boolean = false,
    val editorLoading: Boolean = false,
    val message: String? = null,
    val error: String? = null,
)

/** The game that files, searches and single cheats are for on a screen opened for [game]. Opened for
 *  none (the Global settings, the library's menu), that is the [running] game, if there is one. */
internal fun patchGame(
    game: GameInfo?,
    running: GameInfo? = MainActivityRuntime.currentGame.value
        ?.takeIf { MainActivityRuntime.eState.value != com.armsx2.EmuState.STOPPED },
): GameInfo? = game ?: running

class PatchManagerViewModel(application: Application) : AndroidViewModel(application) {
    init {
        // Point the repository-tree cache at app storage. Until this runs the caches are
        // memory-only, which is what made every cold start re-download and re-parse megabytes.
        com.armsx2.PatchRepo.setCacheDir(java.io.File(application.cacheDir, "patch-trees"))
    }

    /** The in-flight online scan, if any. See searchOnline for why this is tracked. */
    private var onlineSearchJob: kotlinx.coroutines.Job? = null

    /**
     * Stop any online scan in progress.
     *
     * Called when the browser leaves the screen. Cancellation is cooperative and PatchRepo now
     * checks between every repository and every file, so this takes effect within one request
     * rather than at the end of the whole scan.
     */
    fun cancelOnlineSearch() {
        onlineSearchJob?.cancel()
        onlineSearchJob = null
        if (state.value.onlineLoading || state.value.largeLoading)
            state.value = state.value.copy(onlineLoading = false, largeLoading = false)
    }

    /** See [patchGame]. */
    private var selectedGame: GameInfo? = null

    /** The game whose settings the options (cheats, widescreen, no-interlacing) show and change.
     *  Null: the global ones, also while [selectedGame] is the running game. */
    private var optionsGame: GameInfo? = null

    private data class Target(val serial: String?, val crc: String?)

    // The running VM is authoritative only for the actual image it is running.
    // Otherwise probe the selected image; a database filename is not proof of its CRC.
    private suspend fun targetFor(game: GameInfo?): Target = withContext(Dispatchers.IO) {
        if (game == null) return@withContext Target(null, null)
        val running = MainActivityRuntime.eState.value != com.armsx2.EmuState.STOPPED &&
            MainActivityRuntime.currentGame.value?.uri == game.uri
        val liveCrc = if (running) runCatching { NativeApp.getGameCRC() }.getOrNull()
            ?.takeIf { DiscIdentity.CRC_PATTERN.matches(it) && it != "00000000" } else null
        val identity = if (liveCrc != null) null else DiscIdentity.of(game.uri)
        val serial = (if (liveCrc != null) runCatching { NativeApp.getGameSerial() }.getOrNull() else identity?.serial)
            ?.takeIf { it.isNotBlank() } ?: game.serial
        val crc = liveCrc ?: identity?.crc
        Target(serial?.trim()?.uppercase()?.takeIf { Regex("[A-Z]{4}-[0-9]{5}").matches(it) },
            crc?.uppercase()?.takeIf { DiscIdentity.CRC_PATTERN.matches(it) && it != "00000000" })
    }

    private fun stillSelected(game: GameInfo?): Boolean = selectedGame?.uri == game?.uri

    private fun sourceKey(entry: PatchRepo.Entry): String = "${entry.source}:${entry.name}"
    fun isSelected(entry: PatchRepo.Entry): Boolean = sourceKey(entry) in state.value.onlineSelected
    fun toggleOnline(entry: PatchRepo.Entry) = toggleOnline(sourceKey(entry))


    private companion object {
        /** A user can hand us a storage root by accident; an unbounded SAF walk of that is a hang. */
        const val MAX_IMPORT_DEPTH = 4
        const val MAX_IMPORT_FILES = 200
    }

    var state = androidx.compose.runtime.mutableStateOf(PatchManagerUiState())
        private set

    fun refresh() {
        val game = selectedGame
        val cached = game != null && state.value.onlineForGameKey == game.uri.toString()
        val serial = if (cached && state.value.onlineSerial.isNotBlank()) state.value.onlineSerial
            else game?.serial?.trim()?.uppercase()?.takeIf { Regex("[A-Z]{4}-[0-9]{5}").matches(it) }
        val liveCrc = if (game != null && MainActivityRuntime.eState.value != com.armsx2.EmuState.STOPPED &&
            MainActivityRuntime.currentGame.value?.uri == game.uri)
            runCatching { NativeApp.getGameCRC() }.getOrNull()?.uppercase()
                ?.takeIf { DiscIdentity.CRC_PATTERN.matches(it) && it != "00000000" }
            else null
        val crc = liveCrc ?: if (cached) state.value.onlineCrc.takeIf { it.isNotBlank() } else null
        val files = patchDirectories().flatMap { directory ->
            if (!directory.isDirectory) emptyList() else directory.walkTopDown().filter { it.isFile && it.extension.equals("pnach", true) }.toList()
        }.filter { f ->
            game == null || PatchRepo.loadsFor(f, serial, crc) ||
                (crc == null && serial != null && f.name.uppercase().startsWith("${serial}_"))
        }.distinctBy { it.absolutePath }.sortedBy { it.name.lowercase() }
        state.value = state.value.copy(settings = scopedSettings(), files = files)
        // Only a file in the patches folder replaces the bundled patches (Patch::EnumeratePnachFiles).
        loadBundled(serial, crc, files.any { it.parentFile?.name == "patches" })
        // NOTHING IS ENABLED HERE. This used to call syncAllEnableLists(files), which walked every
        // .pnach on disk and persisted every uncommented group in it as "enabled" — so merely
        // OPENING this screen armed patches the user had never touched. Community pnach files ship
        // with their patch= lines uncommented, so that meant names like "60 FPS" and
        // "Widescreen 16:9" went into the enable list wholesale; and because the core matches
        // enabled patches purely BY NAME, those names then armed the identically-named group in
        // any of the ~4000 bundled pnach files, for games the user had never opened this screen
        // for. That is the "patches apply with all patch settings off, and won't turn off" bug
        // (KH2's bundled [60 FPS], and 16:9 appearing uninvited).
        //
        // Import still registers its own file (see import's syncEnableListForFile call), which was
        // the only legitimate reason this existed. Reading a screen must never persist state.
    }

    /**
     * The settings tier this tab is being shown for — per-game when opened for a game,
     * else global.
     *
     * This tab used to `loadGlobal()` here and `saveGlobal()` in [update], hard-wired to
     * the global tier at BOTH ends. Every other tab routes through
     * [InGameOverlay.saveSettings], so it was the only one that ignored the Global/Game
     * switch above it: the switch appeared to do nothing on this page, and a patch setting
     * meant for one game was written globally (while the pause menu's own patch rows,
     * which DO honour the scope, wrote per-game — the two then contradicted each other,
     * which is the reported "individual patch settings overwrite global and vice versa").
     */
    private fun managerScope(): Pair<SettingsScope, String?> {
        val serial = optionsGame?.settingsKey
        return when {
            serial == null -> SettingsScope.Global to null
            InGameOverlay.currentSerial.value == serial -> InGameOverlay.settingsScope.value to serial
            else -> SettingsScope.Game to serial
        }
    }

    private fun scopedSettings(): Settings {
        val (scope, serial) = managerScope()
        return settingsIn(scope, serial)
    }

    private fun settingsIn(scope: SettingsScope, serial: String?): Settings =
        if (scope == SettingsScope.Game && serial != null) ConfigStore.resolveForDisplay(serial)
        else ConfigStore.loadGlobal()

    fun update(transform: (Settings) -> Settings) {
        val (scope, serial) = managerScope()
        updateIn(scope, serial, transform)
        state.value = state.value.copy(settings = scopedSettings())
    }

    private fun updateIn(scope: SettingsScope, serial: String?, transform: (Settings) -> Settings) {
        val previousScope = InGameOverlay.settingsScope.value
        val previousSerial = InGameOverlay.currentSerial.value
        val previousSettings = InGameOverlay.settingsState.value
        val before = settingsIn(scope, serial)
        val updated = transform(before)
        val temporary = scope != previousScope || serial != previousSerial
        if (temporary) {
            InGameOverlay.settingsScope.value = scope
            InGameOverlay.currentSerial.value = serial
            InGameOverlay.settingsState.value = before
        }
        try {
            InGameOverlay.saveSettings(updated)
        } finally {
            if (temporary) {
                InGameOverlay.settingsScope.value = previousScope
                InGameOverlay.currentSerial.value = previousSerial
                InGameOverlay.settingsState.value = previousSettings
            }
        }
    }

    fun editingGame(): Boolean = managerScope().first == SettingsScope.Game

    private fun bestSerial(): String? =
        selectedGame?.serial?.trim()?.uppercase()?.takeIf { Regex("[A-Z]{4}-[0-9]{5}").matches(it) }
            ?: state.value.onlineSerial.takeIf { selectedGame != null &&
                state.value.onlineForGameKey == selectedGame?.uri.toString() && it.isNotBlank() }

    /**
     * Import every .pnach in a picked folder, recursively.
     *
     * People keep their cheats as a folder of files, not one file at a time, and the single-file
     * picker made adding a set a repetitive chore. Reuses [import] per file so each one still gets
     * the canonical-name treatment and the cheats/patches routing — a folder import must not be a
     * second, subtly different code path.
     *
     * Requested by Fun (SD712).
     */
    fun importFolder(tree: Uri) = importFolder(DocumentFile.fromTreeUri(getApplication<Application>(), tree))

    /** [importFolder] for a folder already open (a tree, or a path from PS2 Mode's own browser). */
    fun importFolder(root: DocumentFile?) = importSelection { collectPnachFiles(root) }

    fun import(uri: Uri) = importSelection { listOf(uri) }

    private fun importSelection(uris: () -> List<Uri>) {
        if (state.value.importing || state.value.installing) return
        val game = selectedGame
        state.value = state.value.copy(importing = true, error = null, message = null)
        viewModelScope.launch {
            val target = targetFor(game)
            val candidates = withContext(Dispatchers.IO) { runCatching(uris).getOrDefault(emptyList()) }
            if (candidates.isEmpty()) {
                state.value = state.value.copy(importing = false, error = I18n.get("patches.import.noneFound"))
                return@launch
            }
            if (!stillSelected(game)) {
                state.value = state.value.copy(importing = false, error = I18n.get("patches.target.changed"))
                return@launch
            }
            val imported = withContext(Dispatchers.IO) { candidates.mapNotNull { importFile(it, target) } }
            val matching = imported.filter { PatchRepo.loadsFor(it, target.serial, target.crc) }
            if (stillSelected(game) && matching.isNotEmpty() && targetFor(game) == target) {
                matching.forEach { syncEnableListForFile(it, target.serial) }
                reloadCore()
            }
            val summary = buildString {
                append(I18n.get("patches.import.result"))
                append(" ${imported.size}/${candidates.size}")
                if (game != null) {
                    append("\n${game.title} · ${target.serial.orEmpty()} ${target.crc.orEmpty()}")
                    append("\n${I18n.get("patches.import.applicable")} ${matching.size}")
                } else append("\n${I18n.get("patches.import.noTarget")}")
                if (imported.size == 1) append("\n${imported.single().name}")
                if (matching.size < imported.size && game != null)
                    append("\n${I18n.get("patches.import.otherFiles")}")
                append("\n${I18n.get("patches.restart.memory")}")
            }
            if (stillSelected(game)) {
                state.value = state.value.copy(importing = false,
                    message = summary.takeIf { imported.isNotEmpty() },
                    error = I18n.get("patches.import.failed").takeIf { imported.isEmpty() })
                refresh()
            } else state.value = state.value.copy(importing = false)
        }
    }

    /** Depth-limited walk of a SAF tree for .pnach files. Bounded because a user can hand us their
     *  whole storage root by accident, and an unbounded walk of that is a hang. */
    private fun collectPnachFiles(root: DocumentFile?): List<Uri> {
        root ?: return emptyList()
        val out = ArrayList<Uri>()
        fun walk(dir: DocumentFile, depth: Int) {
            if (depth > MAX_IMPORT_DEPTH || out.size >= MAX_IMPORT_FILES) return
            dir.listFiles().forEach { f ->
                if (out.size >= MAX_IMPORT_FILES) return
                when {
                    f.isDirectory -> walk(f, depth + 1)
                    f.name?.endsWith(".pnach", ignoreCase = true) == true -> out.add(f.uri)
                    // .txt too: the packs people are handed often ship cheats named that way, and
                    // import() already renames to the canonical form.
                    f.name?.endsWith(".txt", ignoreCase = true) == true -> out.add(f.uri)
                }
            }
        }
        walk(root, 0)
        return out
    }

    private fun importFile(uri: Uri, target: Target): File? = runCatching {
        val context = getApplication<Application>()
        val original = (if (uri.scheme == "file") uri.lastPathSegment else DocumentFile.fromSingleUri(context, uri)?.name)
            ?.takeIf(String::isNotBlank) ?: "imported.pnach"
        val stem = original.substringBeforeLast('.').replace('/', '_').replace('\\', '_')
        val up = stem.uppercase()
        val serialCrc = Regex("^[A-Z]{4}-[0-9]{5}_[0-9A-F]{8}").find(up)?.value
        val crcOnly = Regex("^[0-9A-F]{8}(?![0-9A-F])").find(up)?.value
        val prefix = serialCrc ?: crcOnly
        // Preserve already canonical names even when they refer to another game/revision.
        val requested = when {
            prefix != null -> prefix + stem.drop(prefix.length) + ".pnach"
            target.serial != null && target.crc != null -> "${target.serial}_${target.crc} $stem.pnach"
            else -> "$stem.pnach"
        }
        val text = context.contentResolver.openInputStream(uri)?.bufferedReader()?.use { it.readText() }
            ?: return@runCatching null
        if (text.isBlank()) return@runCatching null
        val patch = Regex("(?i)\\[(widescreen|no-?interlacing)|gsaspectratio=|gsinterlacemode=")
            .containsMatchIn(text)
        val directory = patchDirectories()[if (patch) 1 else 0].apply { mkdirs() }
        val file = uniqueFile(directory, requested)
        try {
            file.writeText(text)
            file
        } catch (e: Exception) {
            file.delete()
            throw e
        }
    }.getOrNull()

    fun delete(file: File) {
        // Disarm before deleting. The enable list is a list of NAMES, not of files, so deleting the
        // file left its names armed forever — and the core would then satisfy them from the
        // identically-named bundled group, meaning "I deleted the patch and it still applies".
        // Read the names off disk while the file still exists.
        val names = runCatching {
            PatchRepo.parseInstalled(file.readText(), file.parentFile?.name ?: "cheats").second
                .mapNotNull { it.name.takeIf(String::isNotBlank) }.distinct()
        }.getOrDefault(emptyList())
        val success = runCatching { file.delete() }.getOrDefault(false)
        state.value = if (success) state.value.copy(message = "Deleted ${file.name}.") else state.value.copy(error = "Unable to delete ${file.name}.")
        if (success) {
            if (names.isNotEmpty() && MainActivityRuntime.nativeReady.value) {
                val cheatsSection = file.parentFile?.name == "cheats"
                // all = the names to drop, enabled = nothing to re-add.
                runCatching {
                    NativeApp.setEnabledPatches(cheatsSection, names.toTypedArray(), emptyArray(), bestSerial())
                }
            }
            reloadCore()
        }
        refresh()
    }

    // -- Online browser: fetch PNACH patch/cheat entries for the current game from
    //    the community GitHub repos (all logic already in PatchRepo), let the user
    //    tick the ones they want, then assemble + install a .pnach. --

    /** Drop the online browser's results. The browser is manual-fetch (nothing repopulates
     *  it until the user taps Search), so on a GAME SWITCH the previous game's fetched
     *  cheats/patches would otherwise linger in the next game's tab — the reported "GT4 shows
     *  GTA:SA's cheats". refresh() deliberately doesn't touch these (it's also called after
     *  import/delete, where wiping a fresh fetch would be wrong), so game-change clearing is
     *  its own call. Also collapses any expanded local file for the same reason. */
    private fun resetOnlineForGame(game: GameInfo? = null) {
        cancelOnlineSearch()
        closeEditor()
        selectedGame = game
        state.value = state.value.copy(
            onlineLoading = false,
            largeLoading = false,
            standardSearched = false,
            onlineTitle = "",
            onlineEntries = emptyList(),
            onlineSelected = emptySet(),
            onlineSerial = "",
            onlineCrc = "",
            onlineForGameKey = "",
            localExpandedPath = null,
            localCheats = emptyList(),
            message = null,
            error = null,
        )
    }

    fun search(game: GameInfo?, expanded: Boolean) {
        if (game == null || !stillSelected(game)) {
            state.value = state.value.copy(error = I18n.get("patches.target.required"))
            return
        }
        if (state.value.installing || state.value.importing) return
        val gameKey = game.uri.toString()
        val extend = expanded && state.value.standardSearched && state.value.onlineForGameKey == gameKey
        cancelOnlineSearch()
        val previous = state.value
        state.value = previous.copy(
            onlineLoading = !extend, largeLoading = extend, error = null, message = null,
            onlineEntries = if (extend) previous.onlineEntries else emptyList(),
            onlineSelected = if (extend) previous.onlineSelected else emptySet(),
            onlineForGameKey = gameKey,
            standardSearched = extend,
        )
        onlineSearchJob = viewModelScope.launch {
            val target = targetFor(game)
            val serial = target.serial
            if (serial == null) {
                state.value = state.value.copy(onlineLoading = false, largeLoading = false,
                    error = I18n.get("patches.target.required"))
                return@launch
            }
            // Only a CRC read from the selected image may be used as an installation target.
            // Serial-only search remains useful for browsing when a disc cannot be identified.
            if (extend && (previous.onlineSerial != serial || previous.onlineCrc != target.crc.orEmpty())) {
                state.value = state.value.copy(largeLoading = false, standardSearched = false,
                    onlineEntries = emptyList(), onlineSelected = emptySet(), error = I18n.get("patches.target.changed"))
                return@launch
            }
            if (!extend) {
                val quick = withContext(Dispatchers.IO) { PatchRepo.bundledForSerial(serial, target.crc) }
                if (!stillSelected(game)) return@launch
                if (quick.entries.isNotEmpty()) state.value = state.value.copy(
                    onlineTitle = quick.gametitle,
                    onlineEntries = quick.entries,
                    onlineSerial = serial,
                    onlineCrc = target.crc.orEmpty(),
                )
                val result = withContext(Dispatchers.IO) {
                    if (target.crc != null) PatchRepo.fetchForGame(serial, target.crc)
                    else PatchRepo.fetchForSerial(serial)
                }
                if (!stillSelected(game)) return@launch
                state.value = state.value.copy(
                    onlineLoading = false, largeLoading = expanded, standardSearched = true,
                    onlineEntries = result.entries, onlineTitle = result.gametitle,
                    onlineSelected = state.value.onlineSelected.filterTo(HashSet()) { key ->
                        result.entries.any { sourceKey(it) == key }
                    },
                    onlineSerial = serial, onlineCrc = target.crc.orEmpty(),
                    error = if (!expanded && result.entries.isEmpty()) {
                        if (PatchRepo.listingsUnavailable()) I18n.get("patches.online.unreachable") else result.error
                    } else null,
                )
            }
            if (expanded) {
                val found = withContext(Dispatchers.IO) { PatchRepo.fetchLargeCheats(serial, target.crc) }
                if (!stillSelected(game)) return@launch
                val current = state.value
                val seen = current.onlineEntries.filter { it.source != "patches" }
                    .mapTo(HashSet()) { PatchRepo.cheatKey(it.name) }
                val added = found.entries.filter { seen.add(PatchRepo.cheatKey(it.name)) }
                state.value = current.copy(
                    largeLoading = false,
                    onlineEntries = current.onlineEntries + added,
                    onlineTitle = current.onlineTitle.ifBlank { found.gametitle },
                    error = when {
                        added.isNotEmpty() -> null
                        PatchRepo.largeListingUnavailable() -> I18n.get("patches.online.large.unreachable")
                        else -> I18n.get("patches.online.large.none")
                    },
                )
            }
            refresh()
        }
    }

    /** Show [options]' settings, or the global ones for null, and the files of its [patchGame]. */
    fun openForGame(options: GameInfo?) {
        val game = patchGame(options)
        optionsGame = options
        resetOnlineForGame(game)
        refresh()
        if (game != null) viewModelScope.launch {
            val target = targetFor(game)
            if (stillSelected(game) && !state.value.onlineLoading && !state.value.largeLoading &&
                !state.value.standardSearched) {
                state.value = state.value.copy(onlineForGameKey = game.uri.toString(),
                    onlineSerial = target.serial.orEmpty(), onlineCrc = target.crc.orEmpty())
                refresh()
            }
        }
    }

    fun fetchOnline(game: GameInfo?) = search(game, expanded = false)
    fun fetchLargeCheats(game: GameInfo?) = search(game, expanded = true)

    fun canInstall(game: GameInfo?): Boolean {
        val s = state.value
        return game != null && stillSelected(game) && s.onlineForGameKey == game.uri.toString() &&
            s.onlineSerial.isNotBlank() && s.onlineCrc.isNotBlank() && s.onlineSelected.isNotEmpty() &&
            !s.onlineLoading && !s.largeLoading && !s.installing && !s.importing
    }

    private fun toggleOnline(name: String) {
        if (state.value.installing) return
        val selected = state.value.onlineSelected.toMutableSet()
        if (!selected.add(name)) selected.remove(name)
        state.value = state.value.copy(onlineSelected = selected)
    }

    fun installSelected(game: GameInfo? = selectedGame) {
        val snapshot = state.value
        if (!canInstall(game)) {
            state.value = snapshot.copy(error = I18n.get("patches.target.unverified"))
            return
        }
        val chosen = snapshot.onlineEntries.filter { sourceKey(it) in snapshot.onlineSelected }
        if (chosen.isEmpty()) return
        state.value = snapshot.copy(installing = true)
        viewModelScope.launch {
            val target = targetFor(game)
            val matches = stillSelected(game) && target.serial == snapshot.onlineSerial &&
                target.crc == snapshot.onlineCrc
            if (!matches) {
                state.value = state.value.copy(installing = false, error = I18n.get("patches.target.changed"))
                return@launch
            }
            val dirs = patchDirectories()
            var installed = 0
            var addedCheats = false
            var failed = false
            for ((cheats, entries) in chosen.groupBy { it.source != "patches" }) {
                val added = withContext(Dispatchers.IO) {
                    runCatching {
                        PatchRepo.installOnline(dirs[if (cheats) 0 else 1], snapshot.onlineSerial, snapshot.onlineCrc, snapshot.onlineTitle, entries)
                    }.getOrNull()
                }
                if (added == null) {
                    failed = true
                    continue
                }
                if (added.isEmpty()) continue
                installed += added.size
                if (cheats) addedCheats = true
                val names = added.map { it.name }.toTypedArray()
                runCatching { NativeApp.setEnabledPatches(cheats, names, names, target.serial) }
            }
            if (stillSelected(game) && targetFor(game) == target) {
                if (addedCheats) switchCheatsOn(game)
                if (installed > 0) reloadCore()
                state.value = if (failed) state.value.copy(installing = false, error = I18n.get("patches.install.failed"))
                else state.value.copy(installing = false, onlineSelected = emptySet(),
                    message = "${I18n.get("patches.install.done")} $installed · ${target.serial} ${target.crc}\n${I18n.get("patches.restart.memory")}")
                refresh()
            } else state.value = state.value.copy(installing = false)
        }
    }

    /** Installed cheats do nothing while the Cheats option is off for [game]. It goes on for that game
     *  alone, also from the Global settings: the cheats are that game's. */
    private fun switchCheatsOn(game: GameInfo?) {
        val key = game?.settingsKey ?: return
        if (!ConfigStore.resolveForGame(key).emuCore.enableCheats)
            updateIn(SettingsScope.Game, key) { it.copy(emuCore = it.emuCore.copy(enableCheats = true)) }
    }

    // -- Local manager: expand an installed .pnach to reveal its individual cheats and
    //    toggle each one. A toggle rewrites just that cheat's `patch=` lines on disk
    //    (comment out to disable, uncomment to enable), then asks the core to reload.
    //    Rewriting the file — rather than a runtime enable-list call keyed to the loaded
    //    game — keeps the change persistent AND avoids clobbering a different game's
    //    active cheats when the browsed file isn't the one currently running. --

    fun expandLocal(file: File) {
        if (state.value.localExpandedPath == file.absolutePath) {
            state.value = state.value.copy(localExpandedPath = null, localCheats = emptyList())
            return
        }
        // Show the row immediately; fill in cheats once parsed.
        state.value = state.value.copy(localExpandedPath = file.absolutePath, localCheats = emptyList())
        viewModelScope.launch {
            val cheats = withContext(Dispatchers.IO) {
                runCatching {
                    val source = file.parentFile?.name ?: "cheats"
                    PatchRepo.parseInstalled(file.readText(), source).second
                }.getOrDefault(emptyList())
            }
            // Ignore if the user collapsed/switched files while we were parsing.
            if (state.value.localExpandedPath == file.absolutePath) {
                state.value = state.value.copy(localCheats = cheats)
            }
        }
    }

    /**
     * Turn every labelled cheat in the open file on or off in one pass.
     *
     * Requested by Rei: a big community pnach can hold a hundred entries, and disabling them one
     * switch at a time means scrolling the whole list twice. Files like that are exactly the ones
     * you most want to switch off wholesale when a game starts misbehaving.
     *
     * Rewrites the file once rather than per cheat: the same read-modify-write repeated a hundred
     * times is a hundred chances to half-apply, and the enable list only needs pushing once.
     */
    fun setAllLocalCheats(enable: Boolean) {
        val path = state.value.localExpandedPath ?: return
        val before = state.value.localCheats
        if (before.isEmpty() || before.all { it.enabled == enable }) return

        // Optimistic, and carry each new body forward so a later single toggle still finds its
        // block on disk — same reason toggleLocalCheat advances `body`.
        val after = before.map { it.copy(enabled = enable, body = setBodyEnabled(it.body, enable)) }
        state.value = state.value.copy(localCheats = after)

        viewModelScope.launch {
            val ok = withContext(Dispatchers.IO) {
                runCatching {
                    val file = File(path)
                    // Normalise line endings first: the parser builds each body from
                    // lines()+"\n", so a CRLF file never matches verbatim.
                    var text = file.readText().replace("\r\n", "\n").replace("\r", "\n")
                    var changed = 0
                    before.forEachIndexed { i, cheat ->
                        val newBody = after[i].body
                        if (newBody == cheat.body) return@forEachIndexed
                        val replaced = text.replaceFirst(cheat.body, newBody)
                        if (replaced != text) { text = replaced; changed++ }
                    }
                    if (changed == 0) return@runCatching false
                    file.writeText(text)
                    true
                }.getOrDefault(false)
            }
            if (ok) {
                pushEnableList(path)
                reloadCore()
            } else {
                // Nothing was rewritten — put the switches back rather than leave the UI lying.
                state.value = state.value.copy(
                    localCheats = before,
                    error = "Couldn't update ${File(path).name} (unusual formatting). Edit it as text instead.",
                )
            }
        }
    }

    fun toggleLocalCheat(name: String) {
        val path = state.value.localExpandedPath ?: return
        val target = state.value.localCheats.firstOrNull { it.name == name } ?: return
        val nowEnabled = !target.enabled
        val newBody = setBodyEnabled(target.body, nowEnabled)
        // Optimistic UI — flip the switch AND advance the in-memory body so a second
        // toggle of the same cheat still finds its (now-rewritten) block on disk.
        state.value = state.value.copy(
            localCheats = state.value.localCheats.map { if (it.name == name) it.copy(enabled = nowEnabled, body = newBody) else it },
        )
        // ★ The body being unchanged does NOT mean there is nothing to do.
        //
        // setBodyEnabled only comments or uncomments the patch= lines, and community pnach files
        // ship UNCOMMENTED -- so enabling one of those produces an identical body. This used to
        // return here, which skipped pushEnableList entirely. Patch.cpp applies a NAMED group only
        // when its name is in the [Patches]/[Cheats] Enable list (unlabelled groups auto-enable),
        // so the switch flipped on screen, the file was already correct, and the patch still never
        // applied. That is "I enabled HostFS and it is still off" -- the enable list was never
        // written, and the game INI ended up with no [Patches] section at all.
        //
        // The two writes are independent: rewrite the body only when it actually differs, but
        // always push the enable list.
        if (newBody == target.body) {
            viewModelScope.launch {
                pushEnableList(path)
                reloadCore()
            }
            return
        }
        viewModelScope.launch {
            val ok = withContext(Dispatchers.IO) {
                runCatching {
                    val file = File(path)
                    // The parser builds each cheat's `body` from pnach.lines()+"\n" (always
                    // LF), so a file saved with CRLF/CR line endings never matched verbatim —
                    // that's the "unusual formatting" toggle failure. Normalize the file the
                    // same way before locating the block, then write it back (PCSX2 reads LF).
                    val original = file.readText().replace("\r\n", "\n").replace("\r", "\n")
                    val updated = original.replaceFirst(target.body, newBody)
                    if (updated == original) return@runCatching false // body genuinely not found
                    file.writeText(updated)
                    true
                }.getOrDefault(false)
            }
            if (ok) {
                // PCSX2 only applies a LABELLED patch group ([Name]) whose name is in the
                // [Cheats]/[Patches] "Enable" list (Patch.cpp::EnablePatches auto-enables
                // ONLY unlabelled groups). Uncommenting the patch= lines alone therefore
                // does nothing for the common case of named community cheats. Mirror this
                // file's per-cheat enabled state into that Enable list so labelled cheats
                // actually take effect. This enable-list write was lost in the monorepo UI
                // migration, which kept only the body-comment rewrite — the cause of the
                // "cheats don't work" regression. setEnabledPatches drops only THIS file's
                // names before re-adding the enabled subset, so other games' active cheats
                // (different names) are preserved.
                pushEnableList(path)
                reloadCore()
            } else {
                // Revert both the flip and the body — the file wasn't rewritten.
                state.value = state.value.copy(
                    localCheats = state.value.localCheats.map { if (it.name == name) it.copy(enabled = target.enabled, body = target.body) else it },
                    error = "Couldn't update ${File(path).name} (unusual formatting). Edit it as text instead.",
                )
            }
        }
    }

    /** Comment out (disable) or uncomment (enable) every `patch=` line in a cheat block. */
    private fun setBodyEnabled(body: String, enable: Boolean): String =
        body.lines().joinToString("\n") { line ->
            if (!PatchRepo.isPatchCommand(line)) return@joinToString line
            val lead = line.takeWhile { it == ' ' || it == '\t' }
            val bare = line.substring(lead.length).trimStart('/').trimStart()
            if (enable) lead + bare else "$lead//$bare"
        }

    fun dismissMessage() {
        state.value = state.value.copy(message = null, error = null)
    }

    /**
     * What the patches compiled into the core contribute to this game.
     *
     * We ship ~2 MB of community patches and the manager never showed any of it, because it lists
     * files in the patches folder and these live in the core. So a game could report "3 game patches
     * are active" with nothing anywhere to explain it, let alone turn it off — the core auto-applies
     * every UNLABELLED group it finds (Patch.cpp: "we auto enable anything that's not labelled"),
     * and an unlabelled group has no name for a toggle to hang off.
     *
     * Skipped when the game already has a pnach on disk: the core prefers disk over the zip
     * (EnumeratePnachFiles), so in that case the zip contributes nothing and listing it would be a
     * lie. That same precedence is what makes [extractBundled] a real fix rather than a copy.
     */
    private fun loadBundled(serial: String?, crc: String?, hasDiskFiles: Boolean) {
        if (serial == null || crc == null || hasDiskFiles) {
            state.value = state.value.copy(bundledEntry = "", bundledCheats = emptyList(), bundledUnlabelled = 0)
            return
        }
        viewModelScope.launch {
            val found = withContext(Dispatchers.IO) {
                runCatching {
                    // Same names the core looks for: <SERIAL>_<CRC>.pnach, then <CRC>.pnach.
                    listOf("${serial}_$crc.pnach", "$crc.pnach")
                        .firstNotNullOfOrNull { PatchRepo.bundledFiles(it).firstOrNull() }
                        ?.let { (name, text) -> name to PatchRepo.parseInstalled(text, name).second }
                }.getOrNull()
            }
            state.value = if (found == null) {
                state.value.copy(bundledEntry = "", bundledCheats = emptyList(), bundledUnlabelled = 0)
            } else {
                state.value.copy(
                    bundledEntry = found.first,
                    bundledCheats = found.second,
                    bundledUnlabelled = found.second.count { it.name.equals("Unlabelled", true) },
                )
            }
        }
    }

    /**
     * Copy the bundled pnach into the patches folder so it can actually be edited.
     *
     * Not just convenience: the core prefers a pnach on disk over the zip, and explicitly disables
     * the bundled copy when an unlabelled patch is found on disk ("Disabling any bundled
     * 'patches.zip' patches due to unlabeled patch being loaded"). So extracting hands the user a
     * file whose per-cheat switches work AND takes the invisible zip version out of play — which is
     * the only way to turn an unlabelled bundled patch off at all.
     */
    fun extractBundled() {
        val entry = state.value.bundledEntry.takeIf { it.isNotBlank() } ?: return
        viewModelScope.launch {
            val ok = withContext(Dispatchers.IO) {
                runCatching {
                    val root = File(MainActivityRuntime.assetCopyRoot(getApplication()))
                    val text = PatchRepo.bundledFiles(entry).firstOrNull()?.second ?: return@runCatching false
                    uniqueFile(File(root, "patches").apply { mkdirs() }, entry).writeText(text)
                    true
                }.getOrDefault(false)
            }
            state.value = state.value.copy(
                message = if (ok) I18n.get("patches.bundled.extracted") else null,
                error = if (ok) null else I18n.get("patches.bundled.extractFailed"),
            )
            if (ok) { refresh(); reloadCore() }
        }
    }

    // ---- Raw .pnach text editor ------------------------------------------
    //
    // Requested by hanafuda: codes found on the web are raw `patch=` lines, and without an editor
    // the only way in was to write the file on a PC and side-load it. Editing the FILE (rather
    // than offering some structured code-entry form) is deliberate — pnach is the format people
    // copy, comments and section headers included, so anything that re-serialised it would mangle
    // what they pasted.

    /** Open an existing .pnach for editing. */
    fun openEditor(file: File) {
        state.value = state.value.copy(
            editorPath = file.absolutePath,
            editorName = file.name,
            editorText = "",
            editorNew = false,
            editorLoading = true,
        )
        viewModelScope.launch {
            val text = withContext(Dispatchers.IO) {
                runCatching { file.readText() }.getOrDefault("")
            }
            if (state.value.editorPath == file.absolutePath) {
                state.value = state.value.copy(editorText = text, editorLoading = false)
            }
        }
    }

    /**
     * Start a new .pnach for the game in context.
     *
     * Named `<SERIAL>_<CRC>.pnach` because that is the only shape the core loads. When the CRC
     * isn't known yet the name still gets created, and [saveEditor] reports that it won't load —
     * better than refusing to let someone paste their codes.
     */
    fun newEditor() {
        val game = selectedGame
        state.value = state.value.copy(
            editorPath = "",
            editorName = "",
            editorText = "",
            editorNew = true,
            editorLoading = true,
        )
        viewModelScope.launch {
            val (serial, crc) = targetFor(game)
            if (!state.value.editorNew || !stillSelected(game)) return@launch
            if (serial == null || crc == null) {
                closeEditor()
                state.value = state.value.copy(error = I18n.get("patches.target.unverified"))
                return@launch
            }
            val name = "${serial}_$crc.pnach"
            if (state.value.editorNew && stillSelected(game)) {
                state.value = state.value.copy(
                    editorName = name,
                    editorLoading = false,
                    // A skeleton, so the format is obvious to someone pasting for the first time.
                    // The group header matters: an UNLABELLED patch auto-applies, a labelled one
                    // has to be switched on, and people pasting raw codes expect them to work.
                    editorText = "gametitle=${game?.title.orEmpty()}\n" +
                        "\n" +
                        "// Paste codes below. Lines look like:\n" +
                        "//   patch=1,EE,00000000,extended,00000000\n",
                )
            }
        }
    }

    fun updateEditorText(text: String) {
        state.value = state.value.copy(editorText = text)
    }

    fun closeEditor() {
        state.value = state.value.copy(
            editorPath = null, editorName = "", editorText = "", editorNew = false, editorLoading = false,
        )
    }

    /**
     * Write the editor buffer to disk and reload the core.
     *
     * Does NOT touch the enable list. A pasted file's groups arm only when the user switches them
     * on in the list below — auto-arming whatever a file happens to contain is exactly the bug
     * that made patches apply with every patch setting off.
     */
    fun saveEditor() {
        val snapshot = state.value
        if (snapshot.editorLoading || snapshot.installing || snapshot.importing) return
        val path = snapshot.editorPath ?: return
        val text = snapshot.editorText
        val name = snapshot.editorName.trim().ifBlank { "patch.pnach" }
            .let { if (it.endsWith(".pnach", true)) it else "$it.pnach" }
        viewModelScope.launch {
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val target = if (snapshot.editorNew) {
                        // Cheats folder: that's where the manager's own installs land, and it is
                        // the section the core reads user cheats from.
                        val dir = patchDirectories().first().apply { mkdirs() }
                        uniqueFile(dir, name)
                    } else {
                        File(path)
                    }
                    target.parentFile?.mkdirs()
                    target.writeText(text)
                    target
                }
            }
            state.value = result.fold(
                onSuccess = { f ->
                    val loadable = Regex("^[A-Z]{4}-\\d{5}_[0-9A-F]{8}", RegexOption.IGNORE_CASE)
                        .containsMatchIn(f.name) ||
                        Regex("^[0-9A-F]{8}([^0-9A-F]|$)", RegexOption.IGNORE_CASE).containsMatchIn(f.name)
                    state.value.copy(
                        editorPath = null, editorName = "", editorText = "", editorNew = false,
                        message = if (loadable) "Saved ${f.name}."
                        else "Saved ${f.name}, but the core only loads <SERIAL>_<CRC>.pnach. " +
                            "Launch this game once, then rename or re-save.",
                    )
                },
                onFailure = { state.value.copy(error = "Could not save the patch file.") },
            )
            if (result.isSuccess) {
                reloadCore()
                refresh()
            }
        }
    }

    private fun patchDirectories(): List<File> {
        val root = File(MainActivityRuntime.assetCopyRoot(getApplication()))
        return listOf(File(root, "cheats"), File(root, "patches"), File(root, "cheats_ws"))
    }

    private fun uniqueFile(directory: File, requested: String): File {
        val base = requested.substringBeforeLast('.', requested)
        val extension = requested.substringAfterLast('.', "").let { if (it.isBlank()) "" else ".$it" }
        var file = File(directory, requested)
        var index = 2
        while (file.exists()) file = File(directory, "$base-$index$extension").also { index++ }
        return file
    }

    private fun reloadCore() {
        if (!MainActivityRuntime.nativeReady.value) return
        kotlin.concurrent.thread(name = "armsx2-patch-reload") {
            runCatching { NativeApp.reloadPatches() }
        }
    }

    /** Mirror the currently-expanded file's per-cheat enabled state into the native
     *  [Cheats]/[Patches] "Enable" list so LABELLED groups apply (Patch.cpp only
     *  auto-enables unlabelled groups). Files in the cheats folder use the [Cheats]
     *  section; patches/widescreen use [Patches]. Only this file's names are dropped
     *  then re-added, so a different game's enabled cheats are left intact. */
    private fun pushEnableList(path: String) {
        if (!MainActivityRuntime.nativeReady.value) return
        val cheatsSection = File(path).parentFile?.name == "cheats"
        val all = state.value.localCheats.mapNotNull { it.name.takeIf(String::isNotBlank) }.distinct().toTypedArray()
        if (all.isEmpty()) return
        val enabled = state.value.localCheats.filter { it.enabled }
            .mapNotNull { it.name.takeIf(String::isNotBlank) }.distinct().toTypedArray()
        runCatching { NativeApp.setEnabledPatches(cheatsSection, all, enabled, bestSerial()) }
    }

    /** Reflect one file's on-disk body state into the native Enable list (parses it).
     *  Cheats folder → [Cheats] section, else [Patches]. Only this file's names are
     *  dropped then re-added, so other games' enabled cheats are preserved. Synchronous
     *  so callers can sequence it before reloadPatches. */
    private fun syncEnableListForFile(file: File, serial: String? = bestSerial()) {
        if (!MainActivityRuntime.nativeReady.value) return
        val cheatsSection = file.parentFile?.name == "cheats"
        val parsed = runCatching {
            PatchRepo.parseInstalled(file.readText(), file.parentFile?.name ?: "cheats").second
        }.getOrDefault(emptyList())
        val all = parsed.mapNotNull { it.name.takeIf(String::isNotBlank) }.distinct().toTypedArray()
        if (all.isEmpty()) return
        val enabled = parsed.filter { it.enabled }
            .mapNotNull { it.name.takeIf(String::isNotBlank) }.distinct().toTypedArray()
        runCatching { NativeApp.setEnabledPatches(cheatsSection, all, enabled, serial) }
    }

    // syncAllEnableLists() was removed deliberately — see the note in refresh(). Reflecting every
    // on-disk file's body into the enable list is only ever correct for a file the user just
    // imported, which import does for itself. Don't reintroduce a bulk variant.
}
