package com.armsx2.data.library

import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import androidx.core.content.edit
import androidx.core.net.toUri
import androidx.documentfile.provider.DocumentFile
import com.armsx2.FilenameParser
import com.armsx2.GameInfo
import com.armsx2.GamePlatform
import com.armsx2.arcade.Arcade
import com.armsx2.arcade.ArcadeFiles
import com.armsx2.runtime.MainActivityRuntime
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kr.co.iefriends.pcsx2.NativeApp
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

class GameLibraryRepository(private val context: Context) {
    // Recent-games export runs off the launch/UI thread; exportLock serialises the file
    // write so a quick play-then-remove can't interleave two writers on the same file.
    private val exportScope = CoroutineScope(Dispatchers.IO)
    private val exportLock = Any()

    /** What a cached library was scanned from: its folders, which of them left out their subfolders,
     *  and the rules it was scanned by ([SCAN_RULES]), so a library cached under older rules or other
     *  subfolder choices is scanned again, once. */
    fun cacheKey(
        directories: List<String>,
        withoutSubfolders: Set<String> = MainActivityRuntime.romsDirsWithoutSubfolders.value,
    ): String = "rules$SCAN_RULES|" + directories.sorted().joinToString("|") { if (it in withoutSubfolders) "$it#top" else it }

    fun loadCached(): CachedLibrary {
        val cachedKey = MainActivityRuntime.prefs.getString("gamesCacheKey", null)
            ?: MainActivityRuntime.prefs.getString("gamesCacheDir", null)
        val json = MainActivityRuntime.prefs.getString("gamesCache", null)
            ?: return CachedLibrary(cachedKey, emptyList())
        val games = runCatching {
            val array = JSONArray(json)
            buildList {
                repeat(array.length()) { index ->
                    val item = array.getJSONObject(index)
                    val uri = item.getString("uri").toUri()
                    if (uri.lastPathSegment?.substringAfterLast('/')?.startsWith("._") == true) return@repeat
                    add(
                        GameInfo(
                            uri = uri,
                            title = item.getString("title"),
                            serial = if (item.isNull("serial")) null else item.optString("serial").takeIf(String::isNotBlank),
                            compatibility = item.optInt("compat", 0),
                            extension = item.optString("ext").ifBlank {
                                item.getString("uri").substringAfterLast('.', "").uppercase()
                            },
                            platform = GamePlatform.fromKey(item.optString("platform").takeIf(String::isNotBlank)),
                            // Absent in a cache written before #338 — optString gives "",
                            // which reads as "no separate sort key / not translated", so an
                            // old cache degrades to the previous behaviour until a rescan.
                            titleSort = item.optString("titleSort"),
                            titleEn = item.optString("titleEn"),
                            discs = item.optJSONArray("discs")
                                ?.let { discs -> List(discs.length()) { discs.getString(it).toUri() } }
                                .orEmpty(),
                        ),
                    )
                }
            }
        }.getOrDefault(emptyList())
        return CachedLibrary(cachedKey, games)
    }

    /** Where host:-loading setups live (see NativeApp.extractIsoToHostfs). Always scanned, and
     *  scanned as a RAW path: an ELF found here gets a file:// URI, so the core can derive its
     *  containing folder and point host: at it. A SAF content:// URI has no parent directory,
     *  which is the whole reason the quick-loading method never worked on Android. */
    private fun hostfsRoot(): File? =
        runCatching { MainActivityRuntime.hostfsDir() }.getOrNull()

    suspend fun scan(directories: List<String>): List<GameInfo> = withContext(Dispatchers.IO) {
        val collected = linkedMapOf<String, GameInfo>()
        val previous by lazy { loadCached().games }
        // ELFs only. hostfs holds a whole extracted disc -- CNICON.BIN, GCRES.BIN, NETBIO00.DAT
        // and the rest -- and .bin/.img/.dump are all real game extensions elsewhere, so the
        // default filter turned every one of those data files into a library entry. The ELF is
        // the only thing here anyone launches.
        hostfsRoot()?.let { scanRawDirectory(it, collected, 0, accept = setOf("elf")) }
        val withoutSubfolders = MainActivityRuntime.romsDirsWithoutSubfolders.value
        directories.forEach { rawUri ->
            val uri = runCatching { rawUri.toUri() }.getOrNull() ?: return@forEach
            val maxDepth = if (rawUri in withoutSubfolders) 0 else MaxScanDepth
            val rawRoot = if (canUseRawStorage()) MainActivityRuntime.resolveTreeUriToPosix(rawUri)?.let(::File) else null
            if (rawRoot?.isDirectory == true) {
                scanRawDirectory(rawRoot, collected, 0, maxDepth = maxDepth)
            } else {
                val root = runCatching { DocumentFile.fromTreeUri(context, uri) }.getOrNull()
                if (root != null && root.canRead()) {
                    scanDocumentTree(root, collected, 0, maxDepth)
                } else {
                    // A missing card or grant is different from a successful scan of an empty folder.
                    // Keep only this configured tree's games. A removed root should disappear.
                    val saved = listOf(rawUri)
                    for (game in previous) {
                        if (LaunchFiles.libraryTree(game.uri, saved) != null)
                            collected.putIfAbsent(game.uri.toString(), game)
                    }
                }
            }
        }
        // The discs a playlist lists are reached through it.
        collected.keys.removeAll(collected.values.flatMapTo(HashSet()) { game -> game.discs.map(Uri::toString) })
        collected.values.sortedBy { it.title.lowercase() }.also { saveCache(directories, withoutSubfolders, it) }
    }

    fun recentGames(allGames: List<GameInfo>): List<GameInfo> {
        val raw = MainActivityRuntime.prefs.getString("recentGameUris", null) ?: return emptyList()
        val order = runCatching {
            val array = JSONArray(raw)
            List(array.length()) { array.getString(it) }
        }.getOrDefault(emptyList())
        val byUri = allGames.associateBy { it.uri.toString() }
        return order.mapNotNull(byUri::get)
    }

    fun markPlayed(game: GameInfo) {
        val uri = game.uri.toString()
        val current = runCatching {
            MainActivityRuntime.prefs.getString("recentGameUris", null)?.let(::JSONArray)?.let { array ->
                MutableList(array.length()) { array.getString(it) }
            }
        }.getOrNull() ?: mutableListOf()
        current.remove(uri)
        current.add(0, uri)
        while (current.size > 12) current.removeAt(current.lastIndex)
        MainActivityRuntime.prefs.edit {
            putString(
                "recentGameUris",
                JSONArray(current).toString()
            )
        }
        val snapshot = current.toList()
        exportScope.launch { exportRecentGamesPublic(snapshot, game) }
    }

    /**
     * Drop a single game from Recently Played without touching the library or the
     * global "Show Recently Played" toggle. It naturally returns to the top of the
     * list the next time it's launched (markPlayed re-adds it).
     */
    fun removeFromRecent(game: GameInfo) {
        val uri = game.uri.toString()
        val current = runCatching {
            MainActivityRuntime.prefs.getString("recentGameUris", null)?.let(::JSONArray)?.let { array ->
                MutableList(array.length()) { array.getString(it) }
            }
        }.getOrNull() ?: return
        if (!current.remove(uri)) return
        MainActivityRuntime.prefs.edit {
            putString(
                "recentGameUris",
                JSONArray(current).toString()
            )
        }
        val snapshot = current.toList()
        exportScope.launch { exportRecentGamesPublic(snapshot) }
    }

    /**
     * Empty Recently Played. Same contract as [removeFromRecent], just for every entry: the
     * library and the "Show Recently Played" toggle are untouched, and games reappear as they
     * are launched again. The public export is refreshed so the shelf doesn't come back from
     * the exported copy.
     */
    fun clearRecent() {
        MainActivityRuntime.prefs.edit { remove("recentGameUris") }
        exportScope.launch { exportRecentGamesPublic(emptyList()) }
    }

    /**
     * Mirrors the recently-played list to a plain `recent_games.json` under the app's data
     * root (the shared-storage folder the user picked, next to gamesettings/ and memcards/;
     * or the app-private externalFilesDir when none was chosen). `recentGameUris` lives in
     * app-private SharedPreferences no other app can read, so this hands companion tools
     * (launchers, offline RA caches) the same "recently played" data they already read from
     * that folder. Runs on exportScope (IO) so the cache parse + write never touch the
     * launch/UI thread; exportLock serialises the write. Feature contributed by misantronic
     * (PR #391), reworked here to run off-thread and to also fire on removal.
     */
    private fun exportRecentGamesPublic(orderedUris: List<String>, justPlayed: GameInfo? = null) {
        val root = MainActivityRuntime.assetCopyRoot(context)
        val cached = loadCached().games
        val byUri = (if (justPlayed != null) cached + justPlayed else cached).associateBy { it.uri.toString() }
        val array = JSONArray()
        orderedUris.forEach { uriString ->
            val g = byUri[uriString] ?: return@forEach
            array.put(JSONObject().apply {
                put("uri", g.uri.toString())
                put("title", g.title)
                put("serial", g.serial ?: JSONObject.NULL)
                put("ext", g.extension)
                put("platform", g.platform.key)
            })
        }
        synchronized(exportLock) {
            runCatching { File(root, "recent_games.json").writeText(array.toString()) }
        }
    }

    private fun scanDocumentTree(
        directory: DocumentFile,
        output: MutableMap<String, GameInfo>,
        depth: Int,
        maxDepth: Int = MaxScanDepth,
    ) {
        if (depth > maxDepth) return
        val children = runCatching { directory.listFiles() }.getOrNull() ?: return
        // Every name is a provider query, so each child's is asked for once.
        val names = children.associateWith { it.name }
        val named by lazy { children.mapNotNull { child -> names[child]?.let { child to it } } }
        val arcade = ArcadeClaims(children.filter { Arcade.isAcGameName(names[it]) && !it.isDirectory }
            .associate { it.uri.toString() to Arcade.read(context, it.uri.toString()) })
        // Arcade games kept as their own files: an image named after its game is the game, and nothing of
        // its set is a PS2 game. A folder's own name only matters when one of its files could be arcade.
        val loose = ArcadeFiles.find(
            names = names.values.filterNotNull(),
            folderId = ArcadeFiles.idIn(runCatching { directory.name }.getOrNull()),
            covered = arcade.gameIds,
            sizeOf = { n -> children.firstOrNull { names[it] == n }?.let { runCatching { it.length() }.getOrNull() } ?: 0L },
        )
        children.forEach { file ->
            if (file.isDirectory) {
                if (!arcade.ownsFolder(names[file])) scanDocumentTree(file, output, depth + 1, maxDepth)
                return@forEach
            }
            val name = names[file] ?: return@forEach
            if (arcade.ownsFile(name)) return@forEach
            if (name.lowercase() in loose.claimed) {
                loose.games.firstOrNull { it.image == name }
                    ?.let { output.putIfAbsent(file.uri.toString(), createLooseArcadeGame(file.uri, it, loose)) }
                return@forEach
            }
            val extension = name.substringAfterLast('.', "").lowercase()
            if (!LaunchFiles.inLibrary(name)) return@forEach
            if (extension == Arcade.EXTENSION) {
                val game = arcade.games[file.uri.toString()]
                if (game != null && !treeHasMedia(game, children, names)) return@forEach
                output.putIfAbsent(file.uri.toString(), createArcadeGame(file.uri, name, game))
                return@forEach
            }
            if (extension == M3uPlaylist.EXTENSION) {
                val text = runCatching {
                    context.contentResolver.openInputStream(file.uri)?.use { it.readBytes().decodeToString() }
                }.getOrNull() ?: return@forEach
                val discs = M3uPlaylist.documentDiscs(directory, named, text)
                addPlaylist(file.uri, name, discs.map { it.uri }, discs.firstOrNull()?.let { probeDocument(it.uri) }, output)
                return@forEach
            }
            val probe = if (extension in probeExtensions) probeDocument(file.uri) else null
            output.putIfAbsent(file.uri.toString(), createGame(file.uri, name, extension, probe))
        }
    }

    private fun scanRawDirectory(
        directory: File,
        output: MutableMap<String, GameInfo>,
        depth: Int,
        accept: Set<String> = LaunchFiles.libraryExtensions,
        maxDepth: Int = MaxScanDepth,
    ) {
        if (depth > maxDepth) return
        val children = runCatching { directory.listFiles() }.getOrNull() ?: return
        val arcadeScan = Arcade.EXTENSION in accept
        val arcade = ArcadeClaims(if (!arcadeScan) emptyMap() else children
            .filter { it.isFile && Arcade.isAcGameName(it.name) }
            .associate { it.absolutePath to Arcade.read(context, it.absolutePath) })
        val loose = if (!arcadeScan) null else ArcadeFiles.find(
            names = children.map { it.name },
            folderId = ArcadeFiles.idIn(directory.name),
            covered = arcade.gameIds,
            sizeOf = { n -> File(directory, n).length() },
        )
        children.forEach { file ->
            if (file.isDirectory) {
                if (!arcade.ownsFolder(file.name)) scanRawDirectory(file, output, depth + 1, accept, maxDepth)
                return@forEach
            }
            if (arcade.ownsFile(file.name)) return@forEach
            if (loose != null && file.name.lowercase() in loose.claimed) {
                loose.games.firstOrNull { it.image == file.name }
                    ?.let { Uri.fromFile(file).let { uri -> output.putIfAbsent(uri.toString(), createLooseArcadeGame(uri, it, loose)) } }
                return@forEach
            }
            val extension = file.extension.lowercase()
            if (!LaunchFiles.inLibrary(file.name, accept)) return@forEach
            val uri = Uri.fromFile(file)
            if (extension == Arcade.EXTENSION) {
                val game = arcade.games[file.absolutePath]
                if (game != null && !rawHasMedia(game, directory)) return@forEach
                output.putIfAbsent(uri.toString(), createArcadeGame(uri, file.name, game))
                return@forEach
            }
            if (extension == M3uPlaylist.EXTENSION) {
                val discs = M3uPlaylist.rawDiscs(file)
                addPlaylist(uri, file.name, discs.map(Uri::fromFile), discs.firstOrNull()?.let(::probeRaw), output)
                return@forEach
            }
            val probe = if (extension in probeExtensions) probeRaw(file) else null
            output.putIfAbsent(uri.toString(), createGame(uri, file.name, extension, probe))
        }
    }

    /**
     * A playlist's own entry: named after the playlist, and identified by its first disc, whose
     * [firstProbe] gives the serial (see M3uPlaylist). A playlist none of whose discs is found is
     * left out, as it could not boot.
     */
    private fun addPlaylist(uri: Uri, name: String, discs: List<Uri>, firstProbe: String?, output: MutableMap<String, GameInfo>) {
        if (discs.isEmpty()) {
            println("@@ANDROID_PLAYLIST@@ skipped name=$name reason=no_disc_found")
            return
        }
        val game = createGame(uri, name, M3uPlaylist.EXTENSION, firstProbe)
        output.putIfAbsent(
            uri.toString(),
            game.copy(title = name.substringBeforeLast('.'), titleSort = "", titleEn = "", discs = discs),
        )
    }

    private fun createGame(uri: Uri, name: String, extension: String, rawProbe: String?): GameInfo {
        val (probeSerial, probePlatform) = parseProbe(rawProbe)
        val (fileTitle, fileSerial) = FilenameParser.parse(name)
        val serial = probeSerial ?: fileSerial
        val compatibility = serial
            ?.let { runCatching { NativeApp.getCompatibilityForSerial(it) }.getOrDefault(0) }
            ?.minus(1)
            ?.coerceIn(0, 5)
            ?: 0
        // GameDB title first, filename only as the fallback — the same order GameList.cpp
        // uses. The database is the curated name: it drops dump cruft ("(USA) [!] v1.1"),
        // and for a Japanese game it is the ACTUAL Japanese title, which no filename-derived
        // guess can produce. Issue #338.
        val db = serial?.let { dbTitles(it) }
        return GameInfo(
            uri = uri,
            title = db?.name?.takeIf { it.isNotEmpty() } ?: fileTitle,
            serial = serial,
            compatibility = compatibility,
            extension = extension.uppercase(),
            platform = probePlatform ?: GamePlatform.PS2,
            // Only meaningful alongside a DB title; a filename-derived one has no sort key
            // and is not a translation of anything.
            titleSort = db?.sort.orEmpty(),
            titleEn = db?.en.orEmpty(),
        )
    }

    /**
     * The files and folders the arcade games (.acgame) in one folder keep for themselves. These are
     * parts of the arcade game, not games: a boot program listed as an ELF would boot without its
     * board, and a dongle named .bin would be listed as a disc. The dongle and card can sit beside
     * the .acgame whatever its subdir (Arcade.prepare looks there).
     */
    private class ArcadeClaims(val games: Map<String, Arcade.AcGame?>) {
        val gameIds: Set<String> = games.values.filterNotNull().map { it.gameId }.toSet()
        private val folders = games.values.filterNotNull().mapNotNull { it.subdir.takeIf(String::isNotEmpty)?.lowercase() }.toSet()
        private val files = games.values.filterNotNull().flatMap { game ->
            val cards = listOf(game.dongle, game.card).filter(String::isNotEmpty).map { File(it).name.lowercase() }
            if (game.subdir.isNotEmpty()) cards
            else cards + listOf(game.elf.lowercase(), game.mediaSrc.lowercase(), game.sram.lowercase())
        }.toSet()

        fun ownsFolder(name: String?): Boolean = name != null && name.lowercase() in folders
        fun ownsFile(name: String?): Boolean = name != null && name.lowercase() in files
    }

    /*
     * An .acgame without its image is a game not imported yet (PCSX2x6's library template writes one
     * for every game it knows), so it is listed only once the image is where Arcade.prepare looks.
     */
    private fun treeHasMedia(game: Arcade.AcGame, children: Array<DocumentFile>, names: Map<DocumentFile, String?>): Boolean {
        if (game.subdir.isEmpty()) return children.any { names[it].equals(game.mediaSrc, ignoreCase = true) }
        val dir = children.firstOrNull { names[it].equals(game.subdir, ignoreCase = true) && it.isDirectory } ?: return false
        return childNames(dir).any { it.equals(game.mediaSrc, ignoreCase = true) }
    }

    private fun rawHasMedia(game: Arcade.AcGame, directory: File): Boolean {
        File(game.mediaSrc).takeIf { it.isAbsolute }?.let { return it.isFile }
        val folder = if (game.subdir.isEmpty()) directory else File(directory, game.subdir)
        return folder.list()?.any { it.equals(game.mediaSrc, ignoreCase = true) } == true
    }

    /** The names in a document folder, in one query (a DocumentFile asks for each child's separately). */
    private fun childNames(dir: DocumentFile): List<String> = runCatching {
        val children = DocumentsContract.buildChildDocumentsUriUsingTree(dir.uri, DocumentsContract.getDocumentId(dir.uri))
        context.contentResolver.query(children, arrayOf(DocumentsContract.Document.COLUMN_DISPLAY_NAME), null, null, null)
            ?.use { c -> buildList { while (c.moveToNext()) c.getString(0)?.let(::add) } }
    }.getOrNull().orEmpty()

    /** An arcade game kept as its own files ([ArcadeFiles]): its image, under the game database's name.
     *  Two images of one game in a folder (two revisions of its disc) each say which file they are. */
    private fun createLooseArcadeGame(uri: Uri, found: ArcadeFiles.Found, folder: ArcadeFiles.Folder): GameInfo {
        val db = dbTitles(found.id)
        val name = db?.name?.takeIf { it.isNotEmpty() } ?: found.id
        val alone = folder.games.count { it.id == found.id } == 1
        val compatibility = runCatching { NativeApp.getCompatibilityForSerial(found.id) }.getOrDefault(0).minus(1).coerceIn(0, 5)
        return GameInfo(
            uri = uri,
            title = if (alone) name else "$name (${found.image.substringBeforeLast('.')})",
            serial = found.id,
            compatibility = compatibility,
            extension = Arcade.BADGE,
            platform = GamePlatform.PS2,
            titleSort = if (alone) db?.sort.orEmpty() else "",
            titleEn = if (alone) db?.en.orEmpty() else "",
        )
    }

    /** An .acgame: its own name for the game first (PCSX2x6 shows that one too), then the game
     *  database's for its game ID. One that cannot be read is still listed, under its file name, so
     *  launching it can say what is wrong with it. */
    private fun createArcadeGame(uri: Uri, name: String, game: Arcade.AcGame?): GameInfo {
        val db = game?.gameId?.let { dbTitles(it) }
        val compatibility = game?.gameId
            ?.let { runCatching { NativeApp.getCompatibilityForSerial(it) }.getOrDefault(0) }
            ?.minus(1)
            ?.coerceIn(0, 5)
            ?: 0
        val ownName = game?.name?.takeIf { it.isNotEmpty() }
        return GameInfo(
            uri = uri,
            title = ownName ?: db?.name?.takeIf { it.isNotEmpty() } ?: name.substringBeforeLast('.'),
            serial = game?.gameId,
            compatibility = compatibility,
            extension = Arcade.BADGE,
            platform = GamePlatform.PS2,
            titleSort = if (ownName == null) db?.sort.orEmpty() else "",
            titleEn = if (ownName == null) db?.en.orEmpty() else "",
        )
    }

    private data class DbTitles(val name: String, val sort: String, val en: String)

    /** GameDB's three titles for [serial], or null when it isn't in the database. */
    private fun dbTitles(serial: String): DbTitles? {
        val raw = runCatching { NativeApp.getTitlesForSerial(serial) }.getOrNull()
        if (raw.isNullOrEmpty()) return null
        // "<name>\n<name-sort>\n<name-en>" — split with a limit so a title can't lose a
        // trailing field, and tolerate a short string from an older core.
        val parts = raw.split('\n')
        val name = parts.getOrNull(0).orEmpty()
        if (name.isEmpty()) return null
        return DbTitles(name, parts.getOrNull(1).orEmpty(), parts.getOrNull(2).orEmpty())
    }

    private fun parseProbe(value: String?): Pair<String?, GamePlatform?> {
        if (value.isNullOrBlank()) return null to null
        val separator = value.indexOf(':')
        if (separator <= 0) return value to null
        return value.substring(separator + 1) to GamePlatform.fromKey(value.substring(0, separator))
    }

    private fun probeDocument(uri: Uri): String? = runCatching {
        val descriptor = context.contentResolver.openFileDescriptor(uri, "r") ?: return null
        NativeApp.getGameSerialFromFd(descriptor.detachFd())
    }.getOrNull()

    private fun probeRaw(file: File): String? = runCatching {
        val descriptor = ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY)
        NativeApp.getGameSerialFromFd(descriptor.detachFd())
    }.getOrNull()

    private fun saveCache(directories: List<String>, withoutSubfolders: Set<String>, games: List<GameInfo>) {
        val array = JSONArray()
        games.forEach { game ->
            array.put(JSONObject().apply {
                put("uri", game.uri.toString())
                put("title", game.title)
                put("serial", game.serial ?: JSONObject.NULL)
                put("compat", game.compatibility)
                put("ext", game.extension)
                put("platform", game.platform.key)
                put("titleSort", game.titleSort)
                put("titleEn", game.titleEn)
                if (game.discs.isNotEmpty()) put("discs", JSONArray(game.discs.map(Uri::toString)))
            })
        }
        MainActivityRuntime.prefs.edit {
            putString("gamesCacheKey", cacheKey(directories, withoutSubfolders))
                .putString("gamesCache", array.toString())
            }
    }

    private fun canUseRawStorage(): Boolean =
        Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && Environment.isExternalStorageManager()

    data class CachedLibrary(val key: String?, val games: List<GameInfo>)

    private companion object {
        /** Bumped when a scan finds different games in the same folders. 2: arcade games kept as their
         *  own files (ArcadeFiles), and their sets no longer listed as PS2 games.
         *  3: gzip images probed for their serial. 4: .m3u playlists, in place of the discs they list. */
        const val SCAN_RULES = 5 // Skip AppleDouble files alongside game images.

        const val MaxScanDepth = 12
        val probeExtensions = setOf("iso", "bin", "chd", "gz", "img", "mdf", "nrg", "dump")
    }
}
