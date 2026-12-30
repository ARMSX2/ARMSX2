package com.armsx2

import android.content.Context
import android.content.SharedPreferences
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.achievements.AchievementItem
import com.armsx2.ui.achievements.Subset
import kr.co.iefriends.pcsx2.NativeApp
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.net.HttpURLConnection
import java.net.URL

/**
 * Library-wide RetroAchievements progress: set sizes and unlock counts for every game, including
 * games that have never been launched.
 *
 * The core can only report achievements for the game it currently has loaded, so anything else has
 * to come from RetroAchievements. That does NOT mean a request per game — RA publishes the whole
 * console catalogue, hashes included, in one call:
 *
 *  1. `API_GetGameList` (i=21 PS2, f=1 with-achievements, h=1 with-hashes) — one request giving
 *     every PS2 set's size keyed by MD5. Cached on disk; set sizes barely ever change.
 *  2. `API_GetUserCompletionProgress` — paginated, giving NumAwarded / NumAwardedHardcore /
 *     MaxPossible per RA game id for everything the user has touched.
 *
 * Locally each library game is hashed via [NativeApp.getAchievementsHashForPath] (reads the disc's
 * boot ELF, no boot required) and matched against the catalogue by hash — the only reliable key,
 * since RA carries no PS2 serials and title matching would mismatch regional variants.
 *
 * Result: two network requests for an entire library, and a game with a set but no unlocks correctly
 * shows 0/N instead of nothing.
 *
 * A game's whole set (every achievement, and which the player has) comes from
 * `API_GetGameInfoAndUserProgress`, one request for the one game opened ([loadGameSet]). With Bonus
 * Sets on, its bonus sets come too: which there are from the emulator's own sign-in, asked as a game
 * asks as it loads, and each one's achievements from that same call.
 *
 * Needs the user's RA **web API key**, which is a different credential from the emulator login token
 * (RA exposes it on the site's settings page). Without one this does nothing and the library falls
 * back to what was captured while playing.
 */
object RaLibrary {
    private const val PS2_CONSOLE_ID = 21           // rc_consoles.h: RC_CONSOLE_PLAYSTATION_2
    private const val API = "https://retroachievements.org/API"
    private const val MEDIA = "https://media.retroachievements.org"
    private const val CATALOG_FILE = "ra_ps2_catalog.json"
    private const val HASH_PREFIX = "ra.hash."
    private const val GAME_ID_PREFIX = "ra.gameId."
    /** The last answer for each game set opened, per player: shown when the network is not there. */
    private const val SETS_DIR = "ra_sets"
    /** A set opened again within this long shows what was fetched instead of asking again. */
    private const val SET_FRESH_MS = 5L * 60 * 1000
    private const val PROGRESS_PAGE = 500           // API max per page

    private const val KEY_WEB_API_KEY = "ra.webApiKey"
    private const val KEY_USER = "ra.webUserName"
    private const val KEY_LAST_SYNC = "ra.lastLibrarySync"
    private const val KEY_CATALOG_FETCHED = "ra.catalogFetchedAt"
    /** Automatic syncs are rate-limited to once a day; the manual button ignores this. */
    private const val SYNC_MIN_INTERVAL_MS = 24L * 60 * 60 * 1000
    /** Catalogue refresh interval. New sets appear on RA steadily but not by the hour. */
    private const val CATALOG_TTL_MS = 7L * 24 * 60 * 60 * 1000

    /** md5 (lowercase) -> RA game id, and RA game id -> achievement count. */
    private class Catalog(val hashToGame: Map<String, Int>, val gameToTotal: Map<Int, Int>)

    val syncing = androidx.compose.runtime.mutableStateOf(false)

    private const val KEY_RETRO_POINTS = "ra.retroPoints"
    /** The player's RetroPoints (RA's "true" points, weighted by how rare each unlock is), which
     *  only the Web API reports. -1 until known; the last value fetched is kept for the next
     *  start, so it shows before a new fetch answers. */
    val retroPoints = androidx.compose.runtime.mutableLongStateOf(-1L)
    @Volatile private var retroPointsAt = 0L

    /** Fetches RetroPoints when a Web API key is set; at most once a minute unless [force]. */
    @Synchronized
    fun refreshRetroPoints(force: Boolean = false) {
        if (retroPoints.longValue < 0) {
            retroPoints.longValue = runCatching { MainActivityRuntime.prefs.getLong(KEY_RETRO_POINTS, -1L) }.getOrDefault(-1L)
        }
        if (!configured()) return
        val now = System.currentTimeMillis()
        if (!force && now - retroPointsAt < 60_000L) return
        retroPointsAt = now
        val session = accountSession
        val key = webApiKey
        val user = userName
        kotlin.concurrent.thread(isDaemon = true, name = "ra-retro-points") {
            val body = get("$API/API_GetUserProfile.php?u=${enc(user)}&y=${enc(key)}") ?: return@thread
            val points = runCatching { JSONObject(body).optLong("TotalTruePoints", -1L) }.getOrDefault(-1L)
            if (points < 0) return@thread
            mainHandler.post {
                ifCurrent(session) {
                    MainActivityRuntime.prefs.edit().putLong(KEY_RETRO_POINTS, points).apply()
                    retroPoints.longValue = points
                }
            }
        }
    }
    val lastResult = androidx.compose.runtime.mutableStateOf("")

    var webApiKey: String
        get() = runCatching { MainActivityRuntime.prefs.getString(KEY_WEB_API_KEY, "").orEmpty() }
            .getOrDefault("")
        set(value) {
            runCatching {
                MainActivityRuntime.prefs.edit().putString(KEY_WEB_API_KEY, value.trim()).apply()
            }
        }

    // A request started before logout must not restore progress, even after a login by the same user.
    @Volatile internal var accountSession = 0L
        private set

    internal inline fun ifCurrent(session: Long, publish: () -> Unit) {
        synchronized(this) { if (session == accountSession) publish() }
    }

    @Synchronized
    fun logout() {
        accountSession++
        val prefs = MainActivityRuntime.prefs
        val editor = prefs.edit().remove(KEY_WEB_API_KEY).remove(KEY_USER)
            .remove(KEY_LAST_SYNC).remove(KEY_RETRO_POINTS)
        PlayTime.clearAchievements(editor)
        retroPoints.longValue = -1L
        retroPointsAt = 0L
        lastResult.value = ""
        syncing.value = false
        gameSets.clear()
        fetching.clear()
        progressMemo = null
    }

    @set:Synchronized
    var userName: String
        get() = runCatching { MainActivityRuntime.prefs.getString(KEY_USER, "").orEmpty() }
            .getOrDefault("")
        set(value) {
            val v = value.trim()
            if (v.isEmpty() || v == userName) return
            if (userName.isNotEmpty() && !v.equals(userName, ignoreCase = true)) logout()
            runCatching { MainActivityRuntime.prefs.edit().putString(KEY_USER, v).apply() }
        }

    fun configured(): Boolean = webApiKey.isNotEmpty() && userName.isNotEmpty()

    /** Library paths + serials from the last scan, so a manual sync can run from the RA panel
     *  (which has no game list of its own). */
    @Volatile
    private var lastKnownGames: List<Pair<String, String>> = emptyList()

    /**
     * Called whenever the library list changes. Runs a sync at most once a day unless [force] —
     * this is a two-request operation on someone else's servers, not something to repeat on every
     * navigation, and set sizes change on the order of weeks.
     */
    fun onLibraryLoaded(games: List<GameInfo>, force: Boolean = false) {
        lastKnownGames = pathsAndSerials(games)
        if (!configured() || lastKnownGames.isEmpty()) return
        val last = runCatching { MainActivityRuntime.prefs.getLong(KEY_LAST_SYNC, 0L) }.getOrDefault(0L)
        if (!force && (System.currentTimeMillis() - last) < SYNC_MIN_INTERVAL_MS) return
        syncInBackground()
    }

    private fun pathsAndSerials(games: List<GameInfo>): List<Pair<String, String>> = games.mapNotNull { g ->
        val serial = g.serial?.takeIf { it.isNotBlank() } ?: return@mapNotNull null
        val path = hashPath(g) ?: return@mapNotNull null
        path to serial
    }

    /** The disc hashed for [game]. For a playlist, its first disc: RetroAchievements knows a game
     *  by its discs' hashes, and the core cannot read a playlist as a disc. */
    private fun hashPath(game: GameInfo): String? =
        runCatching { DiscIdentity.nativePath(game.discs.firstOrNull() ?: game.uri) }.getOrNull()
            ?.takeIf { it.isNotBlank() }

    /** The library as last scanned, for a screen with no game list of its own. Blocking. */
    fun cachedLibrary(context: Context): List<GameInfo> =
        runCatching { com.armsx2.data.library.GameLibraryRepository(context).loadCached().games }
            .getOrDefault(emptyList())

    /**
     * The games of [games] with achievement progress on record, synced or captured while playing,
     * one a serial: the most recently played first, then by title.
     */
    fun libraryProgress(games: List<GameInfo>): List<Pair<GameInfo, PlayTime.Progress>> {
        val revision = PlayTime.revision.value
        val englishTitles = EnglishTitles.enabled.value
        // PS2 Mode reads its lists as it draws them, so the same answer is kept until the library,
        // the recorded figures or the title language change.
        progressMemo?.let { if (it.games === games && it.revision == revision && it.english == englishTitles) return it.rows }
        val seen = HashSet<String>()
        val rows = games.mapNotNull { g ->
            val serial = g.serial?.takeIf { it.isNotBlank() } ?: return@mapNotNull null
            if (!seen.add(serial)) return@mapNotNull null
            PlayTime.achievements(serial)?.let { g to it }
        }.sortedWith(
            compareByDescending<Pair<GameInfo, PlayTime.Progress>> { PlayTime.lastPlayedMillis(it.first.serial) }
                .thenBy { it.first.displayTitle(englishTitles).lowercase() },
        )
        progressMemo = ProgressMemo(games, revision, englishTitles, rows)
        return rows
    }

    private class ProgressMemo(
        val games: List<GameInfo>,
        val revision: Int,
        val english: Boolean,
        val rows: List<Pair<GameInfo, PlayTime.Progress>>,
    )

    @Volatile private var progressMemo: ProgressMemo? = null

    /** Manual "sync now", which ignores the interval and fetches RetroPoints too. False when it
     *  cannot run: not signed in, or no key. A library not handed over yet this run (the library
     *  screen does once the core is up) comes from the last scan's cached list. */
    fun syncNow(): Boolean {
        if (!configured()) return false
        refreshRetroPoints(force = true)
        syncInBackground(useCachedLibrary = true)
        return true
    }

    @Synchronized
    private fun syncInBackground(useCachedLibrary: Boolean = false) {
        if (syncing.value) return
        val context = MainActivityRuntime.instance?.applicationContext ?: return
        val session = accountSession
        val user = userName
        val key = webApiKey
        syncing.value = true
        kotlin.concurrent.thread(isDaemon = true, name = "ra-library-sync") {
            if (useCachedLibrary && lastKnownGames.isEmpty()) {
                lastKnownGames = pathsAndSerials(cachedLibrary(context))
            }
            val games = lastKnownGames
            val result = if (games.isEmpty()) com.armsx2.i18n.I18n.get("ra.library.notReady")
            else finishSync(MainActivityRuntime.prefs, session) { sync(context, games, user, key, session) }
            ifCurrent(session) {
                lastResult.value = result
                syncing.value = false
            }
        }
    }

    /** Runs [sync], which returns the line to show the player or throws it. One that finished is noted
     *  in [prefs] as the day's; after one that did not, the next library load tries again. */
    internal fun finishSync(prefs: SharedPreferences, session: Long = accountSession, sync: () -> String): String =
        runCatching(sync)
            .onSuccess { ifCurrent(session) { prefs.edit().putLong(KEY_LAST_SYNC, System.currentTimeMillis()).apply() } }
            .getOrElse { it.message ?: "sync failed" }

    /**
     * Blocking full sync over [games] (path to serial). Safe to call with no VM running only —
     * hashing repoints the global CDVD, and the native side refuses while a game is live. Throws, with
     * nothing recorded, when RetroAchievements does not answer in full.
     */
    private fun sync(context: Context, games: List<Pair<String, String>>, userName: String, key: String, session: Long): String {
        if (key.isEmpty()) error("No RetroAchievements web API key set")
        if (userName.isEmpty()) error("Not signed in to RetroAchievements")

        val catalog = loadOrFetchCatalog(context, userName, key)
            ?: error("Could not fetch the RetroAchievements game list")
        val progress = fetchUserProgress(userName, key)
            ?: error("Could not fetch your RetroAchievements progress")

        var matched = 0
        for ((path, serial) in games) {
            if (session != accountSession) return ""
            if (serial.isEmpty()) continue
            // Hashing reads the disc, so remember it per serial — the image does not change.
            val hash = cachedHash(serial) ?: hashAndCache(serial, path) ?: continue
            val gameId = catalog.hashToGame[hash] ?: continue
            rememberGameId(serial, gameId)
            val total = catalog.gameToTotal[gameId] ?: continue
            if (total <= 0) continue
            // Absent from the progress list simply means nothing earned yet: 0 of N, not "unknown".
            val earned = progress[gameId]
            ifCurrent(session) { PlayTime.recordAchievements(serial, earned?.first ?: 0, earned?.second ?: 0, total) }
            matched++
        }
        return "$matched of ${games.size} games matched"
    }

    // ---- catalogue ---------------------------------------------------------------------------

    private fun loadOrFetchCatalog(context: Context, userName: String, key: String): Catalog? {
        val file = File(MainActivityRuntime.assetCopyRoot(context), CATALOG_FILE)
        val fetchedAt = runCatching { MainActivityRuntime.prefs.getLong(KEY_CATALOG_FETCHED, 0L) }
            .getOrDefault(0L)
        val fresh = file.isFile && (System.currentTimeMillis() - fetchedAt) < CATALOG_TTL_MS
        if (fresh) {
            parseCatalog(runCatching { file.readText() }.getOrNull().orEmpty())?.let { return it }
        }
        val body = get("$API/API_GetGameList.php?i=$PS2_CONSOLE_ID&f=1&h=1" +
            "&z=${enc(userName)}&y=${enc(key)}") ?: return parseCatalog(
            runCatching { file.readText() }.getOrNull().orEmpty()  // stale beats nothing
        )
        val parsed = parseCatalog(body) ?: return null
        runCatching {
            file.writeText(body)
            MainActivityRuntime.prefs.edit()
                .putLong(KEY_CATALOG_FETCHED, System.currentTimeMillis()).apply()
        }
        return parsed
    }

    private fun parseCatalog(body: String): Catalog? {
        if (body.isEmpty()) return null
        return runCatching {
            val arr = JSONArray(body)
            val hashToGame = HashMap<String, Int>(arr.length() * 2)
            val gameToTotal = HashMap<Int, Int>(arr.length())
            for (i in 0 until arr.length()) {
                val g = arr.optJSONObject(i) ?: continue
                val id = g.optInt("ID", g.optInt("id", 0))
                if (id == 0) continue
                val total = g.optInt("NumAchievements", g.optInt("numAchievements", 0))
                gameToTotal[id] = total
                val hashes = g.optJSONArray("Hashes") ?: g.optJSONArray("hashes") ?: continue
                for (h in 0 until hashes.length()) {
                    hashes.optString(h).takeIf { it.isNotEmpty() }
                        ?.let { hashToGame[it.lowercase()] = id }
                }
            }
            if (hashToGame.isEmpty()) null else Catalog(hashToGame, gameToTotal)
        }.getOrNull()
    }

    // ---- user progress ----------------------------------------------------------------------

    private fun fetchUserProgress(userName: String, key: String): Map<Int, Pair<Int, Int>>? =
        readUserProgress { offset ->
            get("$API/API_GetUserCompletionProgress.php?u=${enc(userName)}&c=$PROGRESS_PAGE&o=$offset&y=${enc(key)}")
        }

    /** RA game id -> (softcore awarded, hardcore awarded), from the pages of the player's list. [fetchPage] returns
     *  the page that starts at an offset, null when the request failed. Null unless every page was read: a game
     *  missing from the list has nothing earned. */
    internal fun readUserProgress(fetchPage: (offset: Int) -> String?): Map<Int, Pair<Int, Int>>? {
        val out = HashMap<Int, Pair<Int, Int>>()
        var offset = 0
        while (true) {
            val body = fetchPage(offset) ?: return null
            val page = runCatching { JSONObject(body) }.getOrNull() ?: return null
            val results = page.optJSONArray("Results") ?: page.optJSONArray("results") ?: return null
            for (i in 0 until results.length()) {
                val r = results.optJSONObject(i) ?: continue
                if (r.optInt("ConsoleID", r.optInt("consoleId", -1)) != PS2_CONSOLE_ID) continue
                val id = r.optInt("GameID", r.optInt("gameId", 0))
                if (id == 0) continue
                out[id] = r.optInt("NumAwarded", r.optInt("numAwarded", 0)) to
                    r.optInt("NumAwardedHardcore", r.optInt("numAwardedHardcore", 0))
            }
            val total = page.optInt("Total", page.optInt("total", 0))
            offset += results.length()
            if (results.length() == 0 || offset >= total) break
        }
        return out
    }

    // ---- one game's whole set ---------------------------------------------------------------

    /** A game's whole achievement set as RetroAchievements reports it for the signed-in player. */
    sealed class GameSet {
        object Loading : GameSet()
        /** No Web API key, so there is nothing to ask with. */
        object NeedKey : GameSet()
        object Failed : GameSet()
        /**
         * [items] the game's own set. [bonus] its bonus sets, null until they are fetched, which is
         * only with Bonus Sets on. [fetchedAt] 0 for a copy kept from an earlier answer, shown while
         * offline.
         */
        class Loaded(val items: List<AchievementItem>, val fetchedAt: Long, val bonus: Bonus? = null) : GameSet() {
            /** The game's own set and then its bonus sets, each achievement marked with its set of
             *  [Bonus.subsets]; null with no bonus set to list beside the game's own. */
            val withBonus: List<AchievementItem>? = bonus?.let { b ->
                if (b.subsets.size > 1) items.map { it.copy(subsetId = b.subsets[0].id) } + b.items else null
            }
        }
    }

    /** A game's bonus sets as RetroAchievements loads them beside its own: [subsets] the game's own set
     *  first, then each bonus set; [items] the bonus sets' achievements, each marked with its set. */
    class Bonus(val subsets: List<Subset>, val items: List<AchievementItem>)

    /** The sets opened this run, by serial. Snapshot state, so a screen showing one follows its fetch. */
    val gameSets = androidx.compose.runtime.mutableStateMapOf<String, GameSet>()

    /** Serials with a fetch under way. Main thread only. */
    private val fetching = HashSet<String>()

    private val mainHandler by lazy { android.os.Handler(android.os.Looper.getMainLooper()) }

    /**
     * Fetches [game]'s whole set for the signed-in player, unless a copy fetched in the last few
     * minutes is here already and not [force]. With [bonusSets], its bonus sets after it; a set here
     * without them is fetched again for them at once, so turning Bonus Sets on shows them. One
     * request for the game opened (and one a bonus set), never one a game for the library. The
     * RetroAchievements game is found by the disc's hash, as the sync finds it; a disc no sync has
     * matched yet is hashed here. Call on the main thread.
     */
    fun loadGameSet(game: GameInfo, bonusSets: Boolean, force: Boolean = false) {
        val serial = game.serial?.takeIf { it.isNotBlank() } ?: return
        if (serial in fetching) return
        val loaded = gameSets[serial] as? GameSet.Loaded
        val bonusMissing = bonusSets && loaded != null && loaded.bonus == null
        if (!force && !bonusMissing && loaded != null && loaded.fetchedAt > 0 &&
            System.currentTimeMillis() - loaded.fetchedAt < SET_FRESH_MS) return
        if (!configured()) {
            gameSets[serial] = GameSet.NeedKey
            return
        }
        val context = MainActivityRuntime.instance?.applicationContext ?: return
        // A refresh keeps the list on screen; only an empty one shows the wait.
        if (loaded == null) gameSets[serial] = GameSet.Loading
        val path = hashPath(game)
        val session = accountSession
        val key = webApiKey
        val user = userName
        fetching += serial
        kotlin.concurrent.thread(isDaemon = true, name = "ra-game-set") {
            val fetched = runCatching { fetchGameSet(context, serial, path, user, key, session) }.getOrNull()
            if (fetched == null || !bonusSets) {
                mainHandler.post {
                    if (session != accountSession) return@post
                    fetching -= serial
                    gameSets[serial] = fetched ?: loaded ?: GameSet.Failed
                }
                return@thread
            }
            // The game's own set shows while its bonus sets are asked for, beside the ones shown before.
            mainHandler.post {
                if (session == accountSession) gameSets[serial] = GameSet.Loaded(fetched.items, fetched.fetchedAt, loaded?.bonus)
            }
            if (session != accountSession) return@thread
            val bonus = runCatching { fetchBonus(context, serial, path, fetched.items.size, user, key) }.getOrNull()
            mainHandler.post {
                if (session != accountSession) return@post
                fetching -= serial
                if (bonus != null) gameSets[serial] = GameSet.Loaded(fetched.items, fetched.fetchedAt, bonus)
            }
        }
    }

    private fun fetchGameSet(context: Context, serial: String, path: String?, user: String, key: String, session: Long): GameSet.Loaded? {
        val id = gameIdFor(context, serial, path, user, key) ?: return null
        val (items, fresh) = fetchSet(setsDir(context), user, id, key) ?: return null
        // Offline, the copy kept from last time beats nothing.
        if (!fresh) return GameSet.Loaded(items, 0L)
        // The library's count for this game follows what was just read.
        if (items.isNotEmpty()) ifCurrent(session) {
            PlayTime.recordAchievements(
                serial,
                items.count { it.unlockedMask > 0 },
                items.count { (it.unlockedMask and 2) != 0 },
                items.size,
            )
        }
        return GameSet.Loaded(items, System.currentTimeMillis())
    }

    /**
     * The bonus sets RetroAchievements loads with [serial]'s disc for the signed-in player, without
     * any the player turned off on the site, each with the player's unlocks. The sets are asked for
     * with the emulator's sign-in, by the disc's hash, as a game asks as it loads; each set's
     * achievements with the Web API key, as the game's own are. Null when they cannot be had: signed
     * out of the emulator, or offline with no copy kept.
     */
    private fun fetchBonus(context: Context, serial: String, path: String?, ownCount: Int, user: String, key: String): Bonus? {
        val hash = cachedHash(serial)
            ?: path?.takeIf { MainActivityRuntime.eState.value == EmuState.STOPPED }?.let { hashAndCache(serial, it) }
            ?: return null
        val dir = setsDir(context)
        val file = File(dir, "${owner(user)}_$hash.sets.json")
        val answer = runCatching { NativeApp.getAchievementSetsForHash(hash) }.getOrNull().orEmpty()
        val sets = parseSets(answer)?.also { runCatching { dir.mkdirs(); file.writeText(answer) } }
            ?: runCatching { file.readText() }.getOrNull()?.let(::parseSets)
            ?: return null
        val own = sets.firstOrNull { it.type == SET_TYPE_CORE } ?: return Bonus(emptyList(), emptyList())
        val subsets = mutableListOf(Subset(own.id, own.title, ownCount))
        val items = ArrayList<AchievementItem>()
        for (set in sets) {
            if (set.type != SET_TYPE_BONUS) continue
            val (achievements, _) = fetchSet(dir, user, set.gameId, key) ?: return null
            subsets += Subset(set.id, set.title, achievements.size)
            achievements.mapTo(items) { it.copy(subsetId = set.id) }
        }
        return Bonus(subsets, items)
    }

    /** RetroAchievements game [id]'s achievements with the player's unlocks, true when just fetched;
     *  offline, the copy kept from the last answer, false. Null with neither. */
    private fun fetchSet(dir: File, user: String, id: Int, key: String): Pair<List<AchievementItem>, Boolean>? {
        val file = File(dir, "${owner(user)}_$id.json")
        val body = get("$API/API_GetGameInfoAndUserProgress.php?g=$id&u=${enc(user)}&y=${enc(key)}")
        body?.let(::parseGameSet)?.let { items ->
            runCatching {
                dir.mkdirs()
                file.writeText(body)
            }
            return items to true
        }
        return runCatching { file.readText() }.getOrNull()?.let(::parseGameSet)?.let { it to false }
    }

    private fun setsDir(context: Context) = File(MainActivityRuntime.assetCopyRoot(context), SETS_DIR)

    /** The player's part of a kept answer's name. */
    private fun owner(user: String) = user.lowercase().filter { it.isLetterOrDigit() }

    // rc_api_runtime.h: RC_ACHIEVEMENT_SET_TYPE_CORE, RC_ACHIEVEMENT_SET_TYPE_BONUS
    private const val SET_TYPE_CORE = 0
    private const val SET_TYPE_BONUS = 1

    /** One set of a [NativeApp.getAchievementSetsForHash] answer: [gameId] the game its achievements
     *  are listed under on the site, [type] the core's set type. */
    internal class SetRef(val id: Int, val gameId: Int, val type: Int, val title: String)

    /** The sets of a [NativeApp.getAchievementSetsForHash] answer in its order, null for no answer. */
    internal fun parseSets(json: String): List<SetRef>? = runCatching {
        if (json.isBlank()) return@runCatching null
        val sets = JSONObject(json).getJSONArray("sets")
        (0 until sets.length()).mapNotNull { sets.optJSONObject(it) }.map { o ->
            SetRef(o.optInt("id"), o.optInt("gameId"), o.optInt("type"), text(o, "title").orEmpty())
        }
    }.getOrNull()

    /** The RetroAchievements game id of [serial]: remembered from a sync or an earlier look, else
     *  found by the disc's hash in the PS2 catalogue. */
    private fun gameIdFor(context: Context, serial: String, path: String?, user: String, key: String): Int? {
        cachedGameId(serial).takeIf { it > 0 }?.let { return it }
        // Hashing points the core's disc reader at the image, which it refuses while a game runs.
        val hash = cachedHash(serial)
            ?: path?.takeIf { MainActivityRuntime.eState.value == EmuState.STOPPED }?.let { hashAndCache(serial, it) }
            ?: return null
        val id = loadOrFetchCatalog(context, user, key)?.hashToGame?.get(hash) ?: return null
        rememberGameId(serial, id)
        return id
    }

    private fun cachedGameId(serial: String): Int =
        runCatching { MainActivityRuntime.prefs.getInt(GAME_ID_PREFIX + serial, 0) }.getOrDefault(0)

    private fun rememberGameId(serial: String, id: Int) {
        if (cachedGameId(serial) == id) return
        runCatching { MainActivityRuntime.prefs.edit().putInt(GAME_ID_PREFIX + serial, id).apply() }
    }

    /**
     * The achievements of an `API_GetGameInfoAndUserProgress` answer in the set's own order, null
     * for an answer that is not one (a refusal, an error page).
     */
    internal fun parseGameSet(body: String): List<AchievementItem>? = runCatching {
        val root = JSONObject(body)
        if (!root.has("Achievements")) return@runCatching null
        // A set with achievements is an object keyed by id; an empty one comes as [].
        val list = when (val raw = root.opt("Achievements")) {
            is JSONObject -> raw.keys().asSequence().mapNotNull { raw.optJSONObject(it) }.toList()
            is JSONArray -> (0 until raw.length()).mapNotNull { raw.optJSONObject(it) }
            else -> emptyList()
        }
        list.sortedWith(compareBy({ it.optInt("DisplayOrder") }, { it.optInt("ID") })).map { a ->
            val earned = text(a, "DateEarned")
            val earnedHardcore = text(a, "DateEarnedHardcore")
            // rc_client's bits, as the running game's list has them: 1 softcore, 2 hardcore. A
            // hardcore unlock counts as softcore too.
            val mask = (if (earned != null || earnedHardcore != null) 1 else 0) or
                (if (earnedHardcore != null) 2 else 0)
            val badge = text(a, "BadgeName")
            AchievementItem(
                id = a.optInt("ID"),
                title = text(a, "Title").orEmpty(),
                description = text(a, "Description").orEmpty(),
                points = a.optInt("Points"),
                unlocked = mask != 0,
                unlockedMask = mask,
                progress = "",
                // The grey badge for one still locked, as the running game's list shows it.
                iconUrl = badge?.let { "$MEDIA/Badge/$it${if (mask != 0) "" else "_lock"}.png" }.orEmpty(),
                type = when (text(a, "Type")) {
                    "missable" -> 1
                    "progression" -> 2
                    "win_condition" -> 3
                    else -> 0
                },
                unlockedOn = (earnedHardcore ?: earned)?.let(::siteDate)
                    ?.let { com.armsx2.ui.achievements.unlockedOnText(it) }.orEmpty(),
            )
        }
    }.getOrNull()

    /** A string field, or null when absent, JSON null or empty (optString would give "null"). */
    private fun text(o: JSONObject, name: String): String? =
        if (o.isNull(name)) null else o.optString(name).takeIf { it.isNotEmpty() }

    /** The site's date and time ("2016-03-12 17:47:29", UTC). */
    private fun siteDate(stamp: String): java.util.Date? = runCatching {
        java.text.SimpleDateFormat("yyyy-MM-dd HH:mm:ss", java.util.Locale.US)
            .apply { timeZone = java.util.TimeZone.getTimeZone("UTC") }
            .parse(stamp)
    }.getOrNull()

    // ---- hashing ----------------------------------------------------------------------------

    private fun cachedHash(serial: String): String? = runCatching {
        MainActivityRuntime.prefs.getString(HASH_PREFIX + serial, null)?.takeIf { it.isNotEmpty() }
    }.getOrNull()

    private fun hashAndCache(serial: String, path: String): String? {
        val hash = runCatching { NativeApp.getAchievementsHashForPath(path) }.getOrNull()
            ?.lowercase()?.takeIf { it.length == 32 } ?: return null
        runCatching {
            MainActivityRuntime.prefs.edit().putString(HASH_PREFIX + serial, hash).apply()
        }
        return hash
    }

    // ---- http -------------------------------------------------------------------------------

    private fun enc(s: String): String =
        java.net.URLEncoder.encode(s, "UTF-8")

    private fun get(url: String): String? = runCatching {
        (URL(url).openConnection() as HttpURLConnection).run {
            requestMethod = "GET"
            connectTimeout = 15_000
            readTimeout = 30_000
            setRequestProperty("Accept", "application/json")
            try {
                if (responseCode != HttpURLConnection.HTTP_OK) null
                else inputStream.bufferedReader().use { it.readText() }
            } finally {
                disconnect()
            }
        }
    }.getOrNull()
}
