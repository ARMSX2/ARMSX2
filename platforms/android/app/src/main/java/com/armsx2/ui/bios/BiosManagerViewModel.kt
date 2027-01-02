package com.armsx2.ui.bios

import android.app.Application
import android.net.Uri
import android.os.ParcelFileDescriptor
import androidx.documentfile.provider.DocumentFile
import androidx.lifecycle.AndroidViewModel
import com.armsx2.BiosInfo
import com.armsx2.config.ConfigStore
import com.armsx2.config.SettingsScope
import com.armsx2.i18n.I18n
import com.armsx2.runtime.MainActivityRuntime
import java.io.File
import kr.co.iefriends.pcsx2.NativeApp
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

data class InstalledBios(
    val file: File,
    val info: BiosInfo,
    val selected: Boolean,
    /** A Namco arcade board's BIOS (COH-H), for arcade games only. Every one is in use: each arcade
     *  game starts with one it runs on (Arcade.forgetArcadeBiosPick). */
    val arcade: Boolean = false,
)

data class BiosManagerUiState(
    val items: List<InstalledBios> = emptyList(),
    val busy: Boolean = false,
    val error: String? = null,
    // Per-game BIOS (mirrors the per-game memory card): the target game's per-game key
    // (settingsKey — serial for discs, filename stem for serial-less), or null when there's
    // no game context (which hides the per-game controls), and the BIOS filename it's
    // currently pinned to — null means it inherits the global BIOS.
    val gameKey: String? = null,
    val perGameBios: String? = null,
    /** A picked companion file whose name a different one has. It replaces that one if the player agrees. */
    val clash: BiosClash? = null,
)

/** [canReplace]: not while the running game would write its own file back (BiosImporter.canPlace). */
data class BiosClash(val uri: Uri, val name: String, val canReplace: Boolean)

/** Stores [fileName] as the BIOS of the game [key]; a blank one is the global selection. False when it was not stored. */
internal fun saveGameBios(key: String, fileName: String): Boolean {
    val resolved = ConfigStore.resolveForGame(key)
    return runCatching {
        ConfigStore.save(SettingsScope.Game, key, resolved.copy(system = resolved.system.copy(biosFilename = fileName)))
    }.getOrDefault(false)
}

class BiosManagerViewModel(application: Application) : AndroidViewModel(application) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)

    var state = androidx.compose.runtime.mutableStateOf(BiosManagerUiState())
        private set

    // Per-game BIOS target: set from the library long-press (that game's settingsKey) so the
    // picker keys on it WITHOUT the game being loaded. Null = fall back to the loaded game.
    private var gameContextKey: String? = null

    /** Point the per-game controls at [key] (a game's settingsKey), or null to fall back to the
     *  currently loaded game. Called by the screen from its optional `game` argument. */
    fun setGameContext(key: String?) {
        gameContextKey = key
        refresh()
    }

    fun refresh() = refresh(message = null)

    /** Read the list again, with [message] on the screen. */
    private fun refresh(message: String?) {
        scope.launch {
            state.value = state.value.copy(busy = true, error = message)
            val selectedPath = MainActivityRuntime.bios.value
            // The game a BIOS can be picked for; on Linux one BIOS serves all games.
            val key = if (com.armsx2.BuildConfig.LINUX) null else gameContextKey?.takeIf { it.isNotBlank() }
                ?: MainActivityRuntime.currentGame.value?.settingsKey?.takeIf { it.isNotBlank() }
            val result = withContext(Dispatchers.IO) {
                MainActivityRuntime.internalBiosDir(getApplication()).apply { mkdirs() }
                    .listFiles()
                    .orEmpty()
                    .filter(File::isFile)
                    .mapNotNull { file ->
                        probe(file)?.let {
                            InstalledBios(file, it, file.absolutePath == selectedPath, com.armsx2.arcade.Arcade.isArcadeBios(it))
                        }
                    }
                    .sortedWith(
                        compareByDescending<InstalledBios> { it.selected }
                            .thenByDescending { it.arcade }
                            .thenBy { it.file.name.lowercase() },
                    )
            }
            val perGame = key?.let {
                runCatching { ConfigStore.resolveForGame(it).system.biosFilename.takeIf { f -> f.isNotBlank() } }.getOrNull()
            }
            state.value = state.value.copy(items = result, busy = false, gameKey = key, perGameBios = perGame)
        }
    }

    /** Pin [item] as THIS game's BIOS (per-game override in the ConfigStore Game tier),
     *  mirroring the per-game memory card. applyRendererPrefs applies it at the next boot,
     *  so restart the game to take effect. No-op when no game is loaded. */
    fun assignToGame(item: InstalledBios) = setGameBios(item.file.name)

    /** Clear this game's per-game BIOS so it falls back to the global selection. */
    fun clearGameBios() = setGameBios("")

    private fun setGameBios(fileName: String) {
        val key = state.value.gameKey ?: return
        refresh(message = if (saveGameBios(key, fileName)) null else "Unable to change this game's BIOS.")
    }

    /** Import one file. A console BIOS becomes the BIOS in use; a companion file goes beside the BIOS it
     *  belongs to, over a different one of its name only with [replace]. */
    fun import(uri: Uri, replace: Boolean = false) {
        scope.launch {
            state.value = state.value.copy(busy = true, error = null, clash = null)
            val context = getApplication<Application>()
            withContext(Dispatchers.IO) {
                runCatching {
                    val source = BiosDocument.single(context, uri)
                    // Held until the file is in place, so no game starts on one that is about to be replaced, or without
                    // an .nvm that is about to come.
                    val hold = replace || !BiosImporter.canPlace(source.name, gameRuns = true)
                    val stopped = hold && MainActivityRuntime.beginDataRootChange()
                    try {
                        BiosImporter.importFile(MainActivityRuntime.internalBiosDir(context), source, replace, gameRuns = hold && !stopped)
                    } finally {
                        if (stopped) MainActivityRuntime.endDataRootChange()
                    }
                }
            }.onSuccess {
                if (it.taken) state.value = state.value.copy(
                    clash = BiosClash(uri, it.file.name, BiosImporter.canPlace(it.file.name, NativeApp.hasActiveVM())),
                )
                if (it.selectable) select(it.file) else refresh(companionMessage(listOf(it)))
            }.onFailure {
                state.value = state.value.copy(busy = false, error = it.message ?: "BIOS import failed.")
            }
        }
    }

    fun dismissClash() {
        state.value = state.value.copy(clash = null)
    }

    /**
     * Import every PS2 BIOS from a chosen folder, with the files that go with each. Non-BIOS files are
     * skipped without a word (BiosImporter asks the core about each); the list then lets the user
     * choose between the imported BIOSes.
     */
    fun importFolder(treeUri: Uri) = importFolder(DocumentFile.fromTreeUri(getApplication<Application>(), treeUri))

    /** [importFolder] for a folder already open (a tree, or a path from PS2 Mode's own browser). */
    fun importFolder(source: DocumentFile?) {
        scope.launch {
            state.value = state.value.copy(busy = true, error = null)
            val context = getApplication<Application>()
            val found = withContext(Dispatchers.IO) {
                BiosImporter.importFolder(
                    MainActivityRuntime.internalBiosDir(context), BiosDocument.inFolder(context, source), gameRuns = NativeApp.hasActiveVM(),
                )
            }
            refresh(folderMessage(found))
        }
    }

    fun select(file: File) {
        MainActivityRuntime.bios.value = file.absolutePath
        MainActivityRuntime.prefs.edit().putString("bios", file.absolutePath).apply()
        refresh()
    }

    /** What deleting [item] takes with it, for the question that is asked first. */
    fun deletion(item: InstalledBios): BiosDeletion = BiosImporter.deletion(item.file, state.value.items.map { it.file })

    fun delete(deletion: BiosDeletion) {
        if (deletion.bios.absolutePath == MainActivityRuntime.bios.value) {
            state.value = state.value.copy(error = "Select another BIOS before deleting the active one.")
            return
        }
        // It can be the BIOS of the game that runs, which writes its .nvm once more when it closes.
        if (NativeApp.hasActiveVM()) {
            state.value = state.value.copy(error = I18n.get("bios.delete.inGame"))
            return
        }
        refresh(message = deletion.run()?.let { "Unable to delete ${it.name}." })
    }

    fun dismissError() {
        state.value = state.value.copy(error = null)
    }

    private fun probe(file: File): BiosInfo? = runCatching {
        val descriptor = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY)
        NativeApp.getBiosInfoFromFd(descriptor.detachFd())
    }.getOrNull()

    override fun onCleared() {
        scope.cancel()
        super.onCleared()
    }
}
