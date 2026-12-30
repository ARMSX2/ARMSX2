package com.armsx2.ui.memorycards

import android.app.Application
import android.net.Uri
import androidx.documentfile.provider.DocumentFile
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.armsx2.AppDataCopy
import com.armsx2.EmuState
import com.armsx2.GameInfo
import com.armsx2.MemoryCardBackup
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.config.ConfigStore
import com.armsx2.config.Settings
import com.armsx2.i18n.I18n
import com.armsx2.memcard.newerSaves
import java.io.DataInputStream
import java.io.File
import java.io.InputStream
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.withLock
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kr.co.iefriends.pcsx2.NativeApp

data class MemoryCardItem(
    val file: File,
    val slot1: Boolean,
    val slot2: Boolean,
    val size: Long,
)

/**
 * An imported card named as one already here: on a new phone or after a reinstall, the empty card
 * the first game made. It used to land beside that one as "-2", in no slot, so games kept reading
 * the empty card and the saves looked lost. The player picks instead: replace [existing] (backed up
 * first; not while a game runs, [canReplace]) or keep both.
 */
data class ImportClash(val uri: Uri, val name: String, val existing: File, val canReplace: Boolean)

/** The card an import just put in place ([replaced]: over the card of its name), so the screen can offer its slots. */
data class ImportedCard(val file: File, val replaced: Boolean)

data class MemoryCardUiState(
    val cards: List<MemoryCardItem> = emptyList(),
    val slotRevision: Int = 0,
    val error: String? = null,
    val message: String? = null,
    val clash: ImportClash? = null,
    val imported: ImportedCard? = null,
)

/**
 * Whether [file], from the memory cards folder, is listed as a card. Besides .ps2 that is a .mc2 or .bin of the size of a
 * PS2 card, with the spare bytes of its pages or without them, and a .mcr or .mcd of the size of a PS1 card.
 */
internal fun isCard(file: File): Boolean = if (file.isDirectory) file.name != UNFINISHED_IMPORT else when (file.extension) {
    "mc2", "bin" -> file.length() > 0 && (file.length() % (1L shl 20) == 0L || file.length() % (528L shl 11) == 0L)
    "mcr", "mcd" -> file.length() == 128L * 1024L
    else -> file.extension.equals("ps2", true)
}

/**
 * Whether a PS2 card file of [bytes] bytes holds its pages without their spare bytes: 512 bytes a page, so whole megabytes.
 * With them a page is 528 bytes. A 32 or 64 MB card is then 33 or 66 MB, whole megabytes too, but a multiple of 528.
 */
private fun hasNoSpareBytes(bytes: Long): Boolean = bytes % (1L shl 20) == 0L && bytes % 528 != 0L

/** Why [card] cannot be copied now, or null when it can. */
internal fun copyBlockReason(card: File): String? =
    if (newerSaves(card) != null) I18n.get("memcard.notWritten").format(card.name) else null

/** Whether the core reads the card file [name] as pages without their spare bytes while the card is not formatted. It reads
 *  every other one as pages with them. A formatted card tells the core by itself. */
private fun readWithoutSpareBytes(name: String): Boolean = name.endsWith(".mc2") || name.endsWith(".bin")

/**
 * The name [card], the copy of a file picked as [picked], gets in the memory cards folder: one under which the core reads
 * it right. A .ps2 whose size says that it has no spare bytes is such a card only if it counts as many clusters as fill it:
 * it has fewer when a game formatted it under that name, and then its pages have their spare bytes.
 */
private fun importedName(picked: String, card: File): String {
    val ps2 = picked.endsWith(".ps2", true)
    val name = if (ps2) picked.dropLast(4) else picked
    val ending = name.substringAfterLast('.', "").lowercase()
    val kept = name.substringBeforeLast('.') + "." + ending
    val bytes = card.length()
    return when {
        hasNoSpareBytes(bytes) && (!ps2 || clusters(card) * 1024 == bytes) -> if (readWithoutSpareBytes(kept)) kept else "$name.bin"
        bytes == 128L * 1024 && !ps2 && (ending == "mcr" || ending == "mcd") -> kept
        else -> if (ps2) picked else "$picked.ps2"
    }
}

/** How many clusters, of 1 KB, the PS2 card [card] says it has. */
private fun clusters(card: File): Long = DataInputStream(card.inputStream()).use {
    it.skipBytes(0x30)
    Integer.reverseBytes(it.readInt()).toLong()
}

/** What was picked for an import is no memory card. */
internal class NotACard : java.io.IOException()

/** The name an import has in the memory cards folder until all of it is there. No card has it. */
private const val UNFINISHED_IMPORT = ".import.part"

/** Held by the import that is under way, from the reading of what was picked. */
private val importLock = ReentrantLock()

/** Whether an import is under way: the app does not end then ([MainActivityRuntime.canFinish]). */
internal fun importRuns(): Boolean = importLock.isLocked

/**
 * Runs [place] with the file or folder to put an import into [directory] with. What is left of that goes after it. Without
 * a game, the import keeps the data folder from being changed until it is done. An import that begins while a game runs
 * does not: the game does, and only until it is closed.
 */
private inline fun <T> withUnfinishedImport(directory: File, place: (File) -> T): T = importLock.withLock {
    val stopped = MainActivityRuntime.eState.value == EmuState.STOPPED
    check(!stopped || MainActivityRuntime.beginDataRootChange()) { "Something else works on the data folder." }
    val copy = File(directory, UNFINISHED_IMPORT)
    try {
        directory.mkdirs()
        copy.deleteRecursively()
        place(copy)
    } finally {
        copy.deleteRecursively()
        if (stopped) MainActivityRuntime.endDataRootChange()
    }
}

/** For the start of the app: takes away what an import that was killed left in [directory], but not one that is under way. */
internal fun removeUnfinishedImport(directory: File) {
    if (!importLock.tryLock()) return
    try {
        File(directory, UNFINISHED_IMPORT).deleteRecursively()
    } finally {
        importLock.unlock()
    }
}

/** An imported card's [name], and the [file] it is in. [taken]: that is another card of its name, and the import was left out. */
internal class PlacedCard(val name: String, val file: File, val taken: Boolean)

/**
 * Copies the card in [input], picked as [picked], into [directory]. A card of its name stays as it is: the import is left
 * out, or gets a new name with [keepBoth]. A file that is no card is refused with [NotACard]: a game would take it for a card
 * that is not formatted, and offer to format it. A card that was never formatted is erased, and is imported.
 */
internal fun placeCard(directory: File, picked: String, input: InputStream, keepBoth: Boolean): PlacedCard = withUnfinishedImport(directory) { copy ->
    copy.outputStream().use(input::copyTo)
    if (MemoryCardBackup.verify(copy) != MemoryCardBackup.Health.GOOD && !AppDataCopy.isBlankCard(copy)) throw NotACard()
    val name = importedName(picked, copy)
    // Replacing a card keeps its name, so one the core reads another way (CARD.MC2) is not a card to replace.
    val existing = directory.listFiles().orEmpty().firstOrNull {
        it.isFile && it.name.equals(name, true) && readWithoutSpareBytes(it.name) == readWithoutSpareBytes(name)
    }
    if (existing != null && !keepBoth) return PlacedCard(name, existing, taken = true)
    val target = uniqueFile(directory, name)
    check(copy.renameTo(target)) { "Unable to import $picked." }
    PlacedCard(name, target, taken = false)
}

/**
 * Puts the folder card that [unpack] writes into the folder it is given into [directory], as [picked] or under a new name
 * when that is taken. It is no folder card without its superblock: the core would take it for one that is not formatted.
 */
internal fun placeFolderCard(directory: File, picked: String, unpack: (File) -> Unit): File = withUnfinishedImport(directory) { copy ->
    copy.mkdirs()
    unpack(copy)
    if (!File(copy, "_pcsx2_superblock").isFile) throw NotACard()
    val target = uniqueFile(directory, picked)
    check(copy.renameTo(target)) { "Unable to import $picked." }
    target
}

/** [name] in [directory], or "name-2", "name-3"... when it is taken. Compared ignoring case, as the
 *  shared storage compares names, so an import never sits beside a card differing only in case. */
private fun uniqueFile(directory: File, name: String): File {
    directory.mkdirs()
    val taken = directory.list().orEmpty().map { it.lowercase(java.util.Locale.ROOT) }.toSet()
    val base = name.substringBeforeLast('.', name)
    val extension = name.substringAfterLast('.', "").let { if (it.isEmpty()) "" else ".$it" }
    var target = File(directory, name)
    var index = 2
    while (target.name.lowercase(java.util.Locale.ROOT) in taken) target = File(directory, "$base-$index$extension").also { index++ }
    return target
}

/** The serial that slot 1 of [game] goes by ([com.armsx2.config.Settings.hasOwnCard]): while it runs the one it
 *  started with, which is none when another app started it, else the one its next start has. */
private fun cardSerial(game: GameInfo): String? {
    val runs = MainActivityRuntime.eState.value != EmuState.STOPPED &&
        MainActivityRuntime.currentGame.value?.settingsKey == game.settingsKey
    return if (runs) MainActivityRuntime.cardSerial else game.serial
}

/** The card in [slot] of [game], or null when that slot is empty. */
internal fun cardInSlot(game: GameInfo, slot: Int): String? {
    val system = runCatching { ConfigStore.resolveForGame(game.settingsKey).withOwnCard(cardSerial(game)) }.getOrNull()?.system ?: return null
    return if (slot == 1) system.memoryCardSlot1Filename.takeIf { system.memoryCardSlot1Enabled }
    else system.memoryCardSlot2Filename.takeIf { system.memoryCardSlot2Enabled }
}

/** The games the card [name] is for, by the keys of their settings: the ones it was assigned to, and the one it is
 *  the own card of, which only its name says. */
internal fun gamesWithCard(name: String): List<String> {
    val assigned = ConfigStore.allOverrides().filterValues { overrides ->
        name.equals(overrides.optString("memoryCardSlot1Filename"), true) ||
            name.equals(overrides.optString("memoryCardSlot2Filename"), true)
    }.keys
    val own = OWN_CARD.matchEntire(name.uppercase())?.groupValues?.get(1)
        ?.takeIf { serial -> ConfigStore.resolveForGame(serial).hasOwnCard(serial) }
    return (assigned + listOfNotNull(own)).sorted()
}

private val OWN_CARD = Regex("""([A-Z]{4}-\d{5})\.PS2""")

/** What to say when [game] goes on with its own card in [slot] whatever was chosen for it, else null. */
internal fun ownCardStays(game: GameInfo, slot: Int): String? {
    val serial = cardSerial(game)
    return if (slot == 1 && ConfigStore.resolveForGame(game.settingsKey).hasOwnCard(serial))
        I18n.get("memcard.ownCard").format("$serial.ps2")
    else null
}

class MemoryCardViewModel(application: Application) : AndroidViewModel(application) {
    var state = androidx.compose.runtime.mutableStateOf(MemoryCardUiState())
        private set

    /** An import is under way. Only the UI thread writes it. It is not in [state], which backups change on another thread:
     *  one could put back the value from before the import ended, and no other import would start. */
    val importing = androidx.compose.runtime.mutableStateOf(false)

    fun refresh() {
        val settings = ConfigStore.loadGlobal()
        val cards = cardDirectory().apply { mkdirs() }
            .listFiles()
            .orEmpty()
            .filter(::isCard)
            .map { file ->
                MemoryCardItem(
                    file = file,
                    slot1 = settings.system.memoryCardSlot1Enabled && file.name.equals(settings.system.memoryCardSlot1Filename, true),
                    slot2 = settings.system.memoryCardSlot2Enabled && file.name.equals(settings.system.memoryCardSlot2Filename, true),
                    size = if (file.isFile) file.length() else directorySize(file),
                )
            }
            .sortedWith(compareByDescending<MemoryCardItem> { it.slot1 || it.slot2 }.thenBy { it.file.name.lowercase() })
        state.value = state.value.copy(cards = cards)
    }

    fun create(name: String, type: Int, sizeType: Int) {
        if (!MainActivityRuntime.nativeReady.value) {
            state.value = state.value.copy(error = I18n.get("memcard.status.coreStarting"))
            return
        }
        val safe = name.trim().replace(Regex("[\\/:*?\"<>|]"), "_").ifBlank { "MemoryCard" }
        if (safe.all { it == '.' }) {
            state.value = state.value.copy(error = I18n.get("memcard.createFailed").format(safe))
            return
        }
        val cardName = if (type == 2 || safe.endsWith(".ps2", true)) safe else "$safe.ps2"
        if (File(cardDirectory(), cardName).exists() ||
            cardDirectory().listFiles().orEmpty().any { it.name.equals(cardName, true) }) {
            state.value = state.value.copy(error = I18n.get("memcard.exists").format(cardName))
            return
        }
        val success = if (type == 2) {
            // FOLDER card = a directory holding an empty `_pcsx2_superblock` marker (the core
            // identifies a folder card by that marker). Build it with the JAVA file API, NOT
            // the native path: the libc fopen the core's FileMcd_CreateNewCard uses to write
            // the superblock is DENIED on the FUSE-backed memcard storage (the same denial the
            // folder mkdir hit — and only CreateDirectoryPath got a Java fallback, file writes
            // didn't), so the native path leaves an empty, invalid 0-byte folder. Java file ops
            // work here. No .ps2 suffix; size is ignored for folder cards.
            runCatching {
                val dir = File(cardDirectory(), safe).apply { mkdirs() }
                File(dir, "_pcsx2_superblock").createNewFile()
                dir.isDirectory
            }.getOrDefault(false)
        } else {
            runCatching { NativeApp.createMemoryCard(cardName, 1, sizeType.coerceIn(1, 4)) }.getOrDefault(false)
        }
        state.value = if (success) state.value.copy(message = I18n.get("memcard.created").format(cardName)) else state.value.copy(error = I18n.get("memcard.createFailed").format(cardName))
        refresh()
    }

    /**
     * Runs [work], an import, off the UI thread: a card is up to 66 MB. The clash or the card it comes back with is shown
     * then, or the message [notACard] when it was none.
     */
    private fun runImport(notACard: String, work: () -> MemoryCardUiState) {
        if (importing.value) return
        importing.value = true
        viewModelScope.launch {
            val done = withContext(Dispatchers.IO) {
                runCatching { importLock.withLock(work) }.getOrElse { MemoryCardUiState(error = I18n.get(if (it is NotACard) notACard else "memcard.import.failed")) }
            }
            importing.value = false
            state.value = state.value.copy(error = done.error ?: state.value.error, clash = done.clash, imported = done.imported)
            refresh()
        }
    }

    fun import(uri: Uri) {
        val context = getApplication<Application>()
        // A file picked by path (PS2 Mode's own browser) has its name in the path.
        val name = (if (uri.scheme == "file") uri.lastPathSegment else DocumentFile.fromSingleUri(context, uri)?.name)
            ?.ifBlank { null } ?: "Imported.ps2"

        // A FOLDER memory card is a directory of save folders plus a "_pcsx2_superblock"
        // marker, so it cannot travel as a single file — people share them zipped. The old
        // path appended ".ps2" to whatever was picked and copied the bytes verbatim, so a
        // zip landed as "card.zip.ps2" full of zip data: the core read it as an unformatted
        // file card, and formatting it then failed too. Unpack instead, into a real folder
        // card. (Directory picking is handled by importFolder below — OpenDocument() can
        // only return files.)
        if (name.endsWith(".zip", true)) {
            importZip(uri, name)
            return
        }

        importCard(uri, name, keepBoth = false)
    }

    private fun importCard(uri: Uri, name: String, keepBoth: Boolean) = runImport("memcard.import.refused") {
        val placed = getApplication<Application>().contentResolver.openInputStream(uri)
            ?.use { placeCard(cardDirectory(), name, it, keepBoth) } ?: error("Unable to read the selected file.")
        if (placed.taken) MemoryCardUiState(clash = ImportClash(uri, placed.name, placed.file, canReplace = !NativeApp.hasActiveVM()))
        else if (runCatching { NativeApp.isMemoryCard(placed.file.name) }.getOrDefault(false)) MemoryCardUiState(imported = ImportedCard(placed.file, replaced = false))
        else {
            placed.file.delete()
            error("The core does not see ${placed.file.name}.")
        }
    }

    /** [clash]'s card beside the one of its name, under a new name. */
    fun keepBoth(clash: ImportClash) {
        state.value = state.value.copy(clash = null)
        importCard(clash.uri, clash.name, keepBoth = true)
    }

    fun dismissClash() {
        state.value = state.value.copy(clash = null)
    }

    /**
     * [clash]'s card in place of the one of its name, which keeps that card's slots; the card replaced
     * is backed up first. Blocking; callers dispatch it off the UI thread. Refused while a game runs,
     * as a restore is: the console keeps its own picture of the card and would write over the import.
     */
    fun replace(clash: ImportClash) {
        state.value = state.value.copy(clash = null)
        if (!MainActivityRuntime.beginDataRootChange()) {
            state.value = state.value.copy(error = I18n.get("memcard.import.cantReplace"))
            return
        }
        try {
            val context = getApplication<Application>()
            val swap = runCatching {
                context.contentResolver.openInputStream(clash.uri)?.use { MemoryCardBackup.replace(context, clash.existing, it) }
            }.getOrNull() ?: MemoryCardBackup.Swap.FAILED
            state.value = when (swap) {
                MemoryCardBackup.Swap.DONE -> state.value.copy(imported = ImportedCard(clash.existing, replaced = true))
                MemoryCardBackup.Swap.NOT_A_CARD -> state.value.copy(error = I18n.get("memcard.import.notCard"))
                else -> state.value.copy(error = I18n.get("memcard.import.cantReplace"))
            }
            refresh()
        } finally {
            MainActivityRuntime.endDataRootChange()
        }
    }

    /** Put the card an import just added in [slot]: for [game] when the screen is for one, else for every game. */
    fun useImported(card: ImportedCard, slot: Int, game: GameInfo?) {
        state.value = state.value.copy(imported = null)
        val item = state.value.cards.firstOrNull { it.file.name == card.file.name }
            ?: MemoryCardItem(card.file, slot1 = false, slot2 = false, size = card.file.length())
        if (game?.settingsKey != null) assignToGame(game, slot, item) else assign(slot, item)
    }

    fun dismissImported() {
        state.value = state.value.copy(imported = null)
    }

    /** Whether Slot 1 or 2 has the card named [name]: [game]'s slots when there is one, else every game's. */
    fun inUse(name: String, game: GameInfo?): Boolean {
        if (game?.settingsKey != null) return (1..2).any { cardInSlot(game, it).equals(name, true) }
        val system = ConfigStore.loadGlobal().system
        return (system.memoryCardSlot1Enabled && system.memoryCardSlot1Filename.equals(name, true)) ||
            (system.memoryCardSlot2Enabled && system.memoryCardSlot2Filename.equals(name, true))
    }

    /** Unpack a zipped folder memory card into cards/<name>/. Tolerates the two common
     *  shapes: entries at the archive root, or nested under a single top-level directory. */
    private fun importZip(uri: Uri, zipName: String) = runImport("memcard.import.zipRefused") {
        val context = getApplication<Application>()
        val archive = File.createTempFile("memorycard-", ".zip", context.cacheDir)
        try {
            context.contentResolver.openInputStream(uri)?.use { input ->
                archive.outputStream().use(input::copyTo)
            } ?: error("Unable to read the selected file.")
            val card = placeFolderCard(cardDirectory(), zipName.substringBeforeLast('.')) { extractFolderCard(archive, it, findFolderCardWrapper(archive)) }
            MemoryCardUiState(imported = ImportedCard(card, replaced = false))
        } finally {
            archive.delete()
        }
    }

    private fun findFolderCardWrapper(archive: File): String? {
        val fileNames = mutableListOf<String>()
        archive.inputStream().use { raw ->
            java.util.zip.ZipInputStream(raw.buffered()).use { zin ->
                var entry = zin.nextEntry
                while (entry != null) {
                    val rel = entry.name.replace('\\', '/').trimStart('/')
                    if (!entry.isDirectory && !rel.startsWith("__MACOSX/")) {
                        fileNames.add(rel)
                    }
                    zin.closeEntry()
                    entry = zin.nextEntry
                }
            }
        }
        if ("_pcsx2_superblock" in fileNames) return null
        // One top-level directory holding the superblock is the card; stray top-level files
        // beside it (a README, .DS_Store) are skipped on extract rather than failing the import.
        return fileNames.filter {
            '/' in it && it.substringAfter('/') == "_pcsx2_superblock"
        }.map { it.substringBefore('/') }.singleOrNull()
    }

    private fun extractFolderCard(archive: File, target: File, wrapper: String?) {
        target.mkdirs()
        archive.inputStream().use { raw ->
            java.util.zip.ZipInputStream(raw.buffered()).use { zin ->
                var entry = zin.nextEntry
                while (entry != null) {
                    val rel = entry.name.replace('\\', '/').trimStart('/')
                    val outside = wrapper != null && !rel.startsWith("$wrapper/")
                    val stripped = if (wrapper != null) rel.substringAfter('/') else rel
                    if (!outside && stripped.isNotBlank() && !rel.startsWith("__MACOSX/")) {
                        val out = File(target, stripped)
                        // Zip-slip guard: never write outside the card directory.
                        if (out.canonicalPath.startsWith(target.canonicalPath + File.separator) ||
                            out.canonicalPath == target.canonicalPath) {
                            if (entry.isDirectory) {
                                out.mkdirs()
                            } else {
                                out.parentFile?.mkdirs()
                                out.outputStream().use { zin.copyTo(it) }
                            }
                        }
                    }
                    zin.closeEntry()
                    entry = zin.nextEntry
                }
            }
        }
    }

    /** Import a folder memory card straight from a directory the user picks. */
    fun importFolder(uri: Uri) = importFolder(DocumentFile.fromTreeUri(getApplication<Application>(), uri))

    /** [importFolder] for a folder already open (a tree, or a path from PS2 Mode's own browser). */
    fun importFolder(source: DocumentFile?) {
        if (source == null || !source.isDirectory) {
            state.value = state.value.copy(error = I18n.get("memcard.import.folderUnreadable"))
            return
        }
        runImport("memcard.import.folderRefused") {
            val card = placeFolderCard(cardDirectory(), source.name?.ifBlank { null } ?: "Imported") { copyTree(source, it) }
            MemoryCardUiState(imported = ImportedCard(card, replaced = false))
        }
    }

    private fun copyTree(source: DocumentFile, destination: File) {
        source.listFiles().forEach { child ->
            val childName = child.name ?: return@forEach
            if (child.isDirectory) {
                copyTree(child, File(destination, childName).apply { mkdirs() })
            } else if (child.isFile) {
                getApplication<Application>().contentResolver.openInputStream(child.uri)?.use { input ->
                    File(destination, childName).outputStream().use(input::copyTo)
                }
            }
        }
    }

    /** Check the resolved slots, including a card inherited from another settings layer. */
    private fun duplicatesCard(settings: Settings): Boolean {
        val system = settings.system
        if (!system.memoryCardSlot1Enabled || !system.memoryCardSlot2Enabled) return false
        val first = system.memoryCardSlot1Filename
        val second = system.memoryCardSlot2Filename
        if (first.isEmpty() || second.isEmpty()) return false
        if (first.equals(second, true)) return true
        val directory = cardDirectory().toPath()
        return try {
            java.nio.file.Files.isSameFile(directory.resolve(first), directory.resolve(second))
        } catch (_: java.io.IOException) {
            // A new card may not exist until the next boot.
            false
        }
    }

    private fun warnDuplicate(game: String? = null) {
        val warning = I18n.get("memcard.duplicateSlots")
        state.value = state.value.copy(message = null, error = if (game == null) warning else "$game — $warning")
    }

    /** Check changes to inherited slots against the games that override the other slot. */
    private fun canMount(current: Settings, updated: Settings): Boolean {
        if (duplicatesCard(updated)) {
            warnDuplicate()
            return false
        }
        for ((serial, overrides) in ConfigStore.allOverrides()) {
            if (overrides.keys().asSequence().none { it.startsWith("memoryCardSlot") }) continue
            if (duplicatesCard(Settings.merge(updated, overrides).withOwnCard(serial)) &&
                !duplicatesCard(Settings.merge(current, overrides).withOwnCard(serial))) {
                warnDuplicate(serial)
                return false
            }
        }
        return true
    }

    /** Write both halves of a swap together. A running game keeps its cards until the next boot. */
    private fun editCards(game: GameInfo?, failure: String, message: String?, edit: (org.json.JSONObject) -> Unit) {
        val serial = game?.settingsKey
        if (game != null && serial == null) return
        if (game == null && !MainActivityRuntime.nativeReady.value) {
            state.value = state.value.copy(error = I18n.get("memcard.status.coreStarting"))
            return
        }
        if (game == null && !MainActivityRuntime.beginDataRootChange()) {
            state.value = state.value.copy(error = I18n.get("library.stopGameFirst"))
            return
        }
        try {
            val success = runCatching {
                val current = ConfigStore.loadGlobal()
                val changes = serial?.let(ConfigStore::loadOverrides) ?: org.json.JSONObject()
                edit(changes)
                val updated = Settings.merge(current, changes)
                if (serial != null) {
                    if (duplicatesCard(updated.withOwnCard(game?.serial))) return warnDuplicate()
                    ConfigStore.saveOverrides(serial, changes)
                } else {
                    if (!canMount(current, updated)) return
                    // Linux writes the changed keys when saveGlobal notifies SettingsSync.
                    if (!com.armsx2.BuildConfig.LINUX) {
                        for (slot in 1..2) {
                            val name = "memoryCardSlot${slot}Filename"
                            if (!changes.has(name)) continue
                            NativeApp.setSetting("MemoryCards", "Slot${slot}_Enable", "bool", "false")
                            NativeApp.setSetting("MemoryCards", "Slot${slot}_Filename", "string", changes.getString(name))
                            NativeApp.setSetting("MemoryCards", "Slot${slot}_Enable", "bool", "true")
                        }
                        NativeApp.commitSettings()
                    }
                    ConfigStore.saveGlobal(current.copy(system = updated.system))
                    true
                }
            }.getOrDefault(false)
            state.value = if (success) state.value.copy(message = message, error = null, slotRevision = state.value.slotRevision + 1)
                else state.value.copy(error = failure)
            refresh()
        } finally {
            if (game == null) MainActivityRuntime.endDataRootChange()
        }
    }

    fun assign(slot: Int, item: MemoryCardItem) {
        editCards(null, I18n.get("memcard.slotFailed").format(slot), I18n.get("memcard.slotSet").format(item.file.name, slot)) {
            it.put("memoryCardSlot${slot}Enabled", true)
            it.put("memoryCardSlot${slot}Filename", item.file.name)
        }
    }

    fun assignToGame(game: GameInfo, slot: Int, item: MemoryCardItem) {
        editCards(game, I18n.get("memcard.game.slotFailed"), I18n.get("memcard.game.slotSet").format(item.file.name, slot)) {
            it.put("memoryCardSlot${slot}Enabled", true)
            it.put("memoryCardSlot${slot}Filename", item.file.name)
        }
        if (state.value.error == null) ownCardStays(game, slot)?.let { state.value = state.value.copy(message = null, error = it) }
    }

    fun clearGameCard(game: GameInfo, slot: Int) {
        editCards(game, I18n.get("memcard.game.clearFailed"), I18n.get("memcard.game.slotCleared").format(slot)) {
            it.remove("memoryCardSlot${slot}Enabled")
            it.remove("memoryCardSlot${slot}Filename")
        }
        if (state.value.error == null) ownCardStays(game, slot)?.let { state.value = state.value.copy(message = null, error = it) }
    }

    internal fun setSlotEnabled(game: GameInfo?, slot: Int, enabled: Boolean) {
        editCards(game, I18n.get("memcard.slotFailed").format(slot), null) {
            it.put("memoryCardSlot${slot}Enabled", enabled)
        }
    }

    internal fun eject(game: GameInfo?, slot: Int) {
        editCards(game, I18n.get("memcard.slotFailed").format(slot), null) {
            it.put("memoryCardSlot${slot}Filename", "")
        }
    }

    internal fun swapSlots(game: GameInfo?) {
        val system = ConfigStore.resolveForGame(game?.settingsKey).system
        editCards(game, I18n.get("memcard.swapFailed"), null) {
            it.put("memoryCardSlot1Filename", system.memoryCardSlot2Filename)
            it.put("memoryCardSlot2Filename", system.memoryCardSlot1Filename)
        }
    }

    fun deletionBlockReason(item: MemoryCardItem): String? {
        if (MainActivityRuntime.eState.value != EmuState.STOPPED)
            return I18n.get("library.stopGameFirst")
        val name = item.file.name
        val global = ConfigStore.loadGlobal().system
        if (name.equals(global.memoryCardSlot1Filename, true) || name.equals(global.memoryCardSlot2Filename, true))
            return I18n.get("library.cardAssignedGlobal")
        val assigned = gamesWithCard(name)
        if (assigned.isNotEmpty())
            return I18n.get("library.cardAssignedGames").format(assigned.joinToString(", "))
        if (item.file.canonicalFile != File(cardDirectory().canonicalFile, item.file.name))
            return I18n.get("library.cardInvalidPath")
        return null
    }

    fun delete(item: MemoryCardItem) {
        if (!MainActivityRuntime.beginDataRootChange()) {
            state.value = state.value.copy(error = I18n.get("library.stopGameFirst"))
            return
        }
        try {
            val reason = runCatching { deletionBlockReason(item) }.getOrElse { I18n.get("library.cardInvalidPath") }
            if (reason != null) {
                state.value = state.value.copy(error = reason)
                return
            }
            val deleted = if (item.file.isDirectory) item.file.deleteRecursively() else item.file.delete()
            state.value = if (deleted) state.value.copy(message = I18n.get("memcard.deleted").format(item.file.name)) else state.value.copy(error = I18n.get("memcard.deleteFailed").format(item.file.name))
            refresh()
        } finally {
            MainActivityRuntime.endDataRootChange()
        }
    }

    /** Whether [card] can be copied now; if not, says why. The screens ask before the player picks a place for an
     *  export, as picking one makes the file there. */
    fun canCopy(card: File): Boolean {
        val reason = copyBlockReason(card) ?: return true
        state.value = state.value.copy(error = reason)
        return false
    }

    /** Copy a (file) memory card out to a user-chosen SAF location for backup / moving to another
     *  device. Folder cards aren't a single file, so the UI only offers Export for file cards. */
    fun export(src: File, uri: Uri) {
        if (!canCopy(src)) return
        val ok = runCatching {
            getApplication<Application>().contentResolver.openOutputStream(uri)?.use { out ->
                src.inputStream().use { it.copyTo(out) }
            } ?: error("Unable to open destination.")
        }.isSuccess
        state.value = if (ok) state.value.copy(message = I18n.get("memcard.exported").format(src.name))
                      else state.value.copy(error = I18n.get("memcard.exportFailed").format(src.name))
    }

    // ---- backups ---------------------------------------------------------------------------

    /** Snapshots of [card], newest first. */
    fun backups(card: File): List<MemoryCardBackup.Snapshot> =
        runCatching { MemoryCardBackup.list(getApplication<Application>(), card.name) }.getOrDefault(emptyList())

    /** Take a copy of [card] now. Blocking; callers dispatch it off the UI thread. */
    fun backupNow(card: File) {
        if (MainActivityRuntime.eState.value != EmuState.STOPPED || NativeApp.hasActiveVM()) {
            state.value = state.value.copy(error = I18n.get("memcard.backups.stopGame"))
            return
        }
        if (!canCopy(card)) return
        when (MemoryCardBackup.verify(card)) {
            MemoryCardBackup.Health.MISSING ->
                state.value = state.value.copy(error = I18n.get("memcard.backups.missing").format(card.name))
            MemoryCardBackup.Health.UNREADABLE ->
                // Refusing is the point: a copy of a broken card is worth nothing and costs a
                // rotation slot that may hold the last good one.
                state.value = state.value.copy(error = I18n.get("memcard.backups.unreadable").format(card.name))
            MemoryCardBackup.Health.GOOD -> {
                val snap = MemoryCardBackup.snapshot(
                    getApplication<Application>(), card, MemoryCardBackup.Reason.MANUAL, game = null,
                )
                if (snap != null) MemoryCardBackup.prune(getApplication<Application>(), card.name)
                state.value = if (snap != null) {
                    state.value.copy(message = I18n.get("memcard.backups.done").format(card.name))
                } else {
                    state.value.copy(error = I18n.get("memcard.backups.failed").format(card.name))
                }
            }
        }
    }

    /**
     * Put [snap] back over the live card. Blocking; callers dispatch it off the UI thread.
     *
     * Refused while a game is running. The console keeps its own cached picture of the card's
     * directory in guest memory, so swapping the bytes underneath leaves that picture stale and
     * the next write scribbles over the restore — reopening the card does not fix it.
     */
    fun restoreBackup(snap: MemoryCardBackup.Snapshot) {
        if (!MainActivityRuntime.beginDataRootChange()) {
            state.value = state.value.copy(error = I18n.get("memcard.backups.vmRunning"))
            return
        }
        try {
            val outcome = MemoryCardBackup.restore(getApplication<Application>(), snap)
            state.value = if (outcome.ok) {
                state.value.copy(message = outcome.detail)
            } else {
                state.value.copy(error = outcome.detail)
            }
            refresh()
        } finally {
            MainActivityRuntime.endDataRootChange()
        }
    }

    fun dismissMessage() {
        state.value = state.value.copy(error = null, message = null)
    }

    private fun cardDirectory(): File = MainActivityRuntime.dataFolder(MainActivityRuntime.assetCopyRoot(getApplication()), "memcards")

    private fun directorySize(directory: File): Long = directory.walkTopDown().filter(File::isFile).sumOf(File::length)
}
