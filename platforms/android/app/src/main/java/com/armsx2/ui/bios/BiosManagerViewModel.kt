package com.armsx2.ui.bios

import android.app.Application
import android.net.Uri
import android.os.ParcelFileDescriptor
import androidx.documentfile.provider.DocumentFile
import androidx.lifecycle.AndroidViewModel
import com.armsx2.BiosInfo
import com.armsx2.config.ConfigStore
import com.armsx2.config.SettingsScope
import com.armsx2.runtime.MainActivityRuntime
import java.io.File
import kr.co.iefriends.pcsx2.NativeApp
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private const val PS1_BIOS_ADVICE = "PS1 BIOS files don't work for the PlayStation 2: use a BIOS dumped from a PlayStation 2."
private const val PS1_BIOS_FILE_ERROR = "This is a PlayStation 1 BIOS. $PS1_BIOS_ADVICE"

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
)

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

    fun refresh() {
        scope.launch {
            state.value = state.value.copy(busy = true, error = null)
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
    fun assignToGame(item: InstalledBios) {
        val key = state.value.gameKey ?: return
        val resolved = ConfigStore.resolveForGame(key)
        val ok = runCatching {
            ConfigStore.save(SettingsScope.Game, key, resolved.copy(system = resolved.system.copy(biosFilename = item.file.name)))
        }.isSuccess
        if (!ok) state.value = state.value.copy(error = "Unable to set a per-game BIOS.")
        refresh()
    }

    /** Clear this game's per-game BIOS so it falls back to the global selection. */
    fun clearGameBios() {
        val key = state.value.gameKey ?: return
        val resolved = ConfigStore.resolveForGame(key)
        runCatching { ConfigStore.save(SettingsScope.Game, key, resolved.copy(system = resolved.system.copy(biosFilename = ""))) }
        refresh()
    }

    fun import(uri: Uri) {
        scope.launch {
            state.value = state.value.copy(busy = true, error = null)
            val result = withContext(Dispatchers.IO) { importFile(uri) }
            // An arcade board's BIOS cannot run console games: it is in use for arcade games instead of
            // taking over as the console BIOS.
            result.onSuccess { file ->
                val arcade = withContext(Dispatchers.IO) { probe(file)?.let(com.armsx2.arcade.Arcade::isArcadeBios) } == true
                if (!arcade) select(file)
            }
                .onFailure { state.value = state.value.copy(error = it.message ?: "BIOS import failed.") }
            refresh()
        }
    }

    /**
     * Item 7: import every valid PS2 BIOS from a chosen folder in one shot (refresh parity — the
     * old UI let you point at a BIOS folder and pick between them, not import one file at a time).
     * Non-BIOS files are silently skipped (importFile validates via getBiosInfoFromFd); the existing
     * list + "Use selected" UI then lets the user choose between the imported BIOSes.
     */
    fun importFolder(treeUri: Uri) = importFolder(DocumentFile.fromTreeUri(getApplication<Application>(), treeUri))

    /** [importFolder] for a folder already open (a tree, or a path from PS2 Mode's own browser). */
    fun importFolder(source: DocumentFile?) {
        scope.launch {
            state.value = state.value.copy(busy = true, error = null)
            var sawPs1 = false
            val imported = withContext(Dispatchers.IO) {
                val context = getApplication<Application>()
                var count = 0
                val children = source?.listFiles()?.filter { it.isFile }.orEmpty()
                // Remember what each BIOS was called in the source folder AND what it ended up
                // called here: sanitising and de-duplication can rename it, and the siblings below
                // are matched by stem, so they have to follow the name the file actually got.
                val importedStems = HashMap<String, String>()
                children.forEach { child ->
                    val result = importFile(child.uri)
                    if (result.isSuccess) {
                        count++
                        val sourceStem = child.name?.substringBeforeLast('.')?.lowercase()
                        val target = result.getOrNull()
                        if (sourceStem != null && target != null) {
                            importedStems[sourceStem] = target.name.substringBeforeLast('.')
                        }
                    } else if (result.exceptionOrNull()?.message == PS1_BIOS_FILE_ERROR) {
                        sawPs1 = true
                    }
                }
                copyBiosSiblings(context, children, importedStems)
                count
            }
            if (imported == 0) {
                state.value = state.value.copy(
                    busy = false,
                    error = if (sawPs1) "Those are PlayStation 1 BIOS files. $PS1_BIOS_ADVICE" else "No valid PlayStation 2 BIOS found in that folder.",
                )
            } else {
                refresh()
            }
        }
    }

    fun select(file: File) {
        MainActivityRuntime.bios.value = file.absolutePath
        MainActivityRuntime.prefs.edit().putString("bios", file.absolutePath).apply()
        refresh()
    }

    fun delete(item: InstalledBios) {
        if (item.selected) {
            state.value = state.value.copy(error = "Select another BIOS before deleting the active one.")
            return
        }
        val deleted = runCatching { item.file.delete() }.getOrDefault(false)
        if (!deleted) {
            state.value = state.value.copy(error = "Unable to delete ${item.file.name}.")
            return
        }
        refresh()
    }

    fun dismissError() {
        state.value = state.value.copy(error = null)
    }

    /**
     * Copy a BIOS's companion files in alongside it (.mec / .nvm / .rom1 / .rom2 / .erom).
     *
     * These are not BIOS images, so importFile rejects them — getBiosInfoFromFd fails and they were
     * silently dropped, which is why importing a folder brought the .bin and left the console's
     * NVRAM behind. The core looks for them beside the BIOS under the SAME stem, so they are
     * renamed to follow whatever the imported BIOS ended up called. Requested by Rei Ayanami.
     *
     * ★ ROM1/ROM2/EROM matter as much as mec/nvm and used to be dropped here (issue #540). The
     * Chinese SCPH-50009 keeps its font data in ROM2, so without it the core logs
     * "BIOS rom2 module not found, skipping..." and Chinese titles boot to a black screen — the
     * reporter had every file on disk and no way to get them in. BiosTools' LoadExtraRom looks for
     * "<stem>.rom1"/"<stem>.rom2" (and the "<name>.bin.rom1" form) right next to the BIOS, which is
     * exactly what renaming to the imported stem produces.
     *
     * Only reachable from a folder import: a single-document URI gives no access to its siblings.
     */
    private fun copyBiosSiblings(
        context: android.content.Context,
        children: List<DocumentFile>,
        importedStems: Map<String, String>,
    ) {
        if (importedStems.isEmpty()) return
        val directory = MainActivityRuntime.internalBiosDir(context)
        children.forEach { child ->
            val name = child.name ?: return@forEach
            val ext = name.substringAfterLast('.', "").lowercase()
            if (ext !in BIOS_COMPANION_EXTS) return@forEach
            val stem = importedStems[name.substringBeforeLast('.').lowercase()] ?: return@forEach
            runCatching {
                val target = File(directory, "$stem.$ext")
                context.contentResolver.openInputStream(child.uri)?.use { input ->
                    target.outputStream().use(input::copyTo)
                }
            }
        }
    }

    private fun importFile(uri: Uri): Result<File> = runCatching {
        val context = getApplication<Application>()
        // A file picked by path (PS2 Mode's own browser) has its name in the path.
        val name = (if (uri.scheme == "file") uri.lastPathSegment else DocumentFile.fromSingleUri(context, uri)?.name)
            ?.takeIf(String::isNotBlank) ?: "bios.bin"
        // A companion (.mec/.nvm/.rom1/.rom2/.erom) is NOT a BIOS image, so the validation below
        // would reject it — which left anyone whose ROM2 didn't come across in a folder import with
        // no way to add it at all (#540). Accept it on its extension and copy it in verbatim; the
        // core finds it by the stem it already carries, so it must keep its exact name.
        val companionExt = name.substringAfterLast('.', "").lowercase()
        if (companionExt in BIOS_COMPANION_EXTS) {
            val dir = MainActivityRuntime.internalBiosDir(context).apply { mkdirs() }
            val dest = File(dir, name.replace(Regex("[^A-Za-z0-9._-]"), "_"))
            context.contentResolver.openInputStream(uri)?.use { input ->
                dest.outputStream().use(input::copyTo)
            } ?: error("Unable to read the file.")
            return@runCatching dest
        }
        val descriptor = context.contentResolver.openFileDescriptor(uri, "r") ?: error("Unable to open the file.")
        NativeApp.getBiosInfoFromFd(descriptor.detachFd()) ?: run {
            val ps1 = context.contentResolver.openFileDescriptor(uri, "r")
                ?.let { NativeApp.isPs1BiosFromFd(it.detachFd()) } == true
            error(if (ps1) PS1_BIOS_FILE_ERROR else "Not a valid PlayStation 2 BIOS.")
        }
        val directory = MainActivityRuntime.internalBiosDir(context).apply { mkdirs() }
        val safeName = name.replace(Regex("[^A-Za-z0-9._-]"), "_")
        val target = uniqueFile(directory, safeName)
        context.contentResolver.openInputStream(uri)?.use { input ->
            target.outputStream().use(input::copyTo)
        } ?: error("Unable to read the file.")
        if (target.length() == 0L) {
            target.delete()
            error("The BIOS file is empty.")
        }
        target
    }

    private fun uniqueFile(directory: File, requested: String): File {
        val first = File(directory, requested)
        if (!first.exists()) return first
        val name = requested.substringBeforeLast('.', requested)
        val extension = requested.substringAfterLast('.', "").let { if (it.isBlank()) "" else ".$it" }
        var index = 2
        while (true) {
            val candidate = File(directory, "$name ($index)$extension")
            if (!candidate.exists()) return candidate
            index++
        }
    }

    private fun probe(file: File): BiosInfo? = runCatching {
        val descriptor = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY)
        NativeApp.getBiosInfoFromFd(descriptor.detachFd())
    }.getOrNull()

    override fun onCleared() {
        scope.cancel()
        super.onCleared()
    }

    private companion object {
        /** Files the core expects to sit beside a BIOS, under the same stem. mec/nvm hold the
         *  console's clock and NVRAM; rom1/rom2/erom are extra ROM regions — rom2 is where the
         *  Chinese SCPH-50009 keeps its fonts, without which those titles black-screen (#540). */
        val BIOS_COMPANION_EXTS = setOf("mec", "nvm", "rom1", "rom2", "erom")
    }
}
