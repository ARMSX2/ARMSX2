// SPDX-License-Identifier: GPL-3.0+
package com.armsx2

import android.util.Log
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kr.co.iefriends.pcsx2.HttpClient
import kr.co.iefriends.pcsx2.NativeApp
import java.io.File

/**
 * Online patch/cheat fetcher — the patch-side counterpart to [CustomDriver].
 *
 * Pulls a game's `.pnach` from the canonical PCSX2 patch database (the same
 * project the patches compiled into the core come from) and parses
 * it into individual, toggleable [Entry]s for the in-app browser.
 *
 * Repo facts (verified): default branch is **main**; files are named
 * `<SERIAL>_<CRC>.pnach` (modern) or `<CRC>.pnach` (legacy) under `patches/`
 * (widescreen / fixes) and `cheats/` (cheat codes). Each patch/cheat is a
 * `[Section]` block with optional `comment=`/`author=` and one or more `patch=`
 * lines.
 *
 * Network calls are blocking ([HttpClient.doRequest]); call [fetchForGame] off
 * the main thread.
 */
object PatchRepo {
    private const val TAG = "PatchRepo"
    // Widescreen / game-fix patches — the official PCSX2 DB (files named
    // <SERIAL>_<CRC>.pnach under patches/). This repo has NO cheats.
    private const val RAW_BASE = "https://raw.githubusercontent.com/PCSX2/pcsx2_patches/main"
    private const val TREE_URL = "https://api.github.com/repos/PCSX2/pcsx2_patches/git/trees/main?recursive=1"
    private const val USER_AGENT = "ARMSX2"

    // Gabominated's compilation fork — a SECOND patch source that adds improvement
    // patches the official DB lacks (No-Interlace, 60 FPS, and per-game fixes like
    // Mortal Kombat: Shaolin Monks' "Disable Blur/Bloom", which fixes the doubled-image
    // ghosting PCSX2's HW renderer can't avoid). Same <SERIAL>_<CRC>.pnach naming, under
    // a "PCSX2 Patches/" folder (note the space -> %20). Entries are MERGED with the
    // official DB's in the browser (deduped by name; official wins on a name clash).
    private const val GABO_BASE = "https://raw.githubusercontent.com/Gabominated/PCSX2/main"
    private const val GABO_TREE = "https://api.github.com/repos/Gabominated/PCSX2/git/trees/main?recursive=1"
    private const val GABO_DIR = "PCSX2%20Patches"
    @Volatile private var gaboTreeCache: List<String>? = null

    // Cheat codes — the PCSX2 DB hosts none, so we pull from community
    // collections. They use mixed naming (<CRC>.pnach and <SERIAL>_<CRC>.pnach,
    // some in subfolders), so we match against each repo's file tree by CRC
    // (exact) and fall back to serial (handles a dump whose CRC differs from the
    // one the cheat author used — common, and the patch-codes warning covers the
    // revision-mismatch risk). Ordered by coverage.
    // [folders]: when set, only files under these folders count.
    private data class CheatSource(val raw: String, val tree: String, val folders: List<String> = emptyList())
    private val CHEAT_SOURCES = listOf(
        CheatSource(
            "https://raw.githubusercontent.com/shadowninja826/pcsx2_pnach_cheats/main",
            "https://api.github.com/repos/shadowninja826/pcsx2_pnach_cheats/git/trees/main?recursive=1",
        ),
        CheatSource(
            "https://raw.githubusercontent.com/xs1l3n7x/pcsx2_cheats_collection/main",
            "https://api.github.com/repos/xs1l3n7x/pcsx2_cheats_collection/git/trees/main?recursive=1",
        ),
    )

    /**
     * The large cheat database, searched only when the player asks for it ([fetchLargeCheats]),
     * the way ARMSX3 keeps Artemis apart from the RPCS3 patches.
     *
     * ★ Its file list is 6.3 MB for 23,000 files, nearly four times every other source combined, and a
     * search has to download all of it to find one game. That was most of the cost of every
     * search, and on a slow connection it was what "loads forever" meant.
     *
     * Only its own cheat folders count. About half the repository is copies of sources searched
     * anyway: PCSX2's patch database twice (patches-v2, patches-v3), Gabominated's patches
     * ("PCSX2 Patches"), and xs1l3n7x's cheats (cheats-v5). Everything from it was filed as a
     * cheat, so a game's widescreen patch came back a second time as a "cheat" that installed into
     * cheats/ and only applied with cheats on. cheats-v1 and cheats-v2 name files
     * "<CRC> - <title> <SERIAL>.pnach", which is why the whole list is needed to find one.
     *
     * Contributed as XDiaoXuanX/PCSX2-CheatDB; that repo is gone (404) and the author moved it
     * here, so this is the live URL. Don't restore the old one.
     */
    private val LARGE_CHEAT_SOURCE = CheatSource(
        "https://raw.githubusercontent.com/XiGuanChi/PCSX2-CheatsDB/main",
        "https://api.github.com/repos/XiGuanChi/PCSX2-CheatsDB/git/trees/main?recursive=1",
        folders = listOf("cheats-v1/", "cheats-v2/", "cheats-v6/"),
    )

    // ---- failed file lists ---------------------------------------------------------------
    //
    // ★ A file list that failed is not asked for again straight away. Nothing remembered a
    // failure, so every search re-requested every missing list, and each request spends GitHub's
    // anonymous API allowance: 60 an hour per IP address, shared by everyone behind the same
    // mobile carrier address. A few searches on a bad connection used it up, after which GitHub
    // refused every list for up to an hour and games without bundled patches found nothing.
    private val treeRetryAfter = java.util.concurrent.ConcurrentHashMap<String, Long>()
    /** GitHub's anonymous allowance resets hourly, so asking again sooner cannot succeed. */
    private const val TREE_RETRY_RATE_LIMITED_MS = 60L * 60 * 1000
    /** A timeout or a dropped connection may be gone in a moment. */
    private const val TREE_RETRY_FAILED_MS = 5L * 60 * 1000
    // ---- on-disk tree cache -------------------------------------------------------------
    //
    // ★ The repository trees are the whole cost of a search, and they were re-fetched from
    // scratch on every cold start.
    //
    // Each is a GitHub `?recursive=1` listing — multi-megabyte JSON for repositories holding tens
    // of thousands of pnach files — that has to be downloaded AND regex-scanned for paths. The
    // in-memory caches below only survive while the process does, so the first search after every
    // launch paid the full price. That is the "it takes minutes" half of the complaint, as
    // distinct from the "it never stops" half.
    //
    // What is cached is the EXTRACTED PATH LIST, not the JSON: it is a fraction of the size and
    // it skips the expensive regex on the way back in.
    @Volatile private var diskCacheDir: File? = null

    /// A week. These repositories gain files occasionally, and the cost of being stale is one
    /// newly-added cheat not showing up — against re-downloading megabytes on every launch.
    private const val TREE_CACHE_TTL_MS = 7L * 24 * 60 * 60 * 1000

    /** Point the tree cache at a directory. Until this is called the caches are memory-only. */
    fun setCacheDir(dir: File) {
        diskCacheDir = runCatching { dir.apply { mkdirs() } }.getOrNull()
    }

    private fun treeCacheFile(url: String): File? {
        val dir = diskCacheDir ?: return null
        // Hash rather than sanitising: a URL makes an unwieldy filename and two repos can differ
        // only in characters a filesystem would fold.
        return File(dir, "tree-%08x.txt".format(url.hashCode()))
    }

    private fun readTreeCache(url: String): List<String>? {
        val f = treeCacheFile(url)?.takeIf { it.isFile } ?: return null
        if ((System.currentTimeMillis() - f.lastModified()) > TREE_CACHE_TTL_MS)
            return null
        return runCatching { f.readLines().filter { it.isNotBlank() } }.getOrNull()?.takeIf { it.isNotEmpty() }
    }

    private fun writeTreeCache(url: String, paths: List<String>) {
        val f = treeCacheFile(url) ?: return
        runCatching { f.writeText(paths.joinToString("\n")) }
            .onFailure { Log.w(TAG, "tree cache write failed: ${it.message}") }
    }

    private val cheatTreeCache = java.util.concurrent.ConcurrentHashMap<String, List<String>>()
    private val CRC_RE = Regex("^[0-9A-Fa-f]{8}$")
    private val SERIAL_RE = Regex("^[A-Z]{4}-\\d{5}$")
    private val TREE_PATH_RE = Regex("\"path\"\\s*:\\s*\"([^\"]+\\.pnach)\"")
    private val ARCADE_NAME_RE = Regex("^NM\\d{5}")
    private val DISC_NAME_RE = Regex("^([A-Z]{4}-\\d{5})_([0-9A-F]{8})")
    private val SECTION_RE = Regex("^\\s*\\[(.+?)]\\s*$")
    private val COMMENT_RE = Regex("^\\s*comment\\s*=\\s*(.+)$", RegexOption.IGNORE_CASE)
    private val GAMETITLE_RE = Regex("(?m)^\\s*gametitle\\s*=\\s*(.+)$")

    // Cached file listing of the whole patch repo (paths like
    // "patches/SLUS-20946_2C6BE434.pnach"). One API call per app session — the
    // raw .pnach fetches go through the CDN and don't count against the API
    // rate limit, so only this listing does.
    @Volatile private var treeCache: List<String>? = null

    /** A single toggleable patch/cheat. [body] is the verbatim `[Section]…`
     *  block (header + author/comment/patch lines) to write back out. [source]
     *  is "patches" or "cheats" — decides which folder it installs into. */
    data class Entry(
        val name: String,
        val description: String,
        val body: String,
        val source: String,
        /** Not written for this version of the disc, as far as the file's name says. Patches hold
         *  memory addresses, so it can overwrite the wrong code here and freeze the game. */
        val otherVersion: Boolean = false,
    )

    data class Result(
        val gametitle: String,
        val entries: List<Entry>,
        val error: String?,
        // Resolved game id for the matched files. [crc] comes from the DB
        // filename when browsing by serial (the disc isn't booted), so the
        // caller can name the saved .pnach so emucore loads it at boot.
        val serial: String = "",
        val crc: String = "",
    )

    /** Fetch + parse this game's patches (PCSX2 DB) AND cheats (community DB),
     *  using the exact serial+CRC known while a game is booted. The patches the core carries
     *  are read FIRST so patches resolve even when the network is rate-limited; the network
     *  below only supplements. Without them, the in-game manager showed cheats but no patches.
     *  Patches for another version of the disc are listed only when none is for this one. */
    /**
     * ★ SUSPEND, and it checks for cancellation between every network call.
     *
     * These were plain blocking functions. Kotlin cancellation is cooperative, so code that never
     * suspends and never checks isActive cannot be stopped — cancelling the viewModelScope did
     * nothing and the scan ran to completion regardless. Leaving the browser and going back to the
     * game therefore left four repository trees still downloading and being regex-scanned behind
     * the emulator, which is what users reported as sudden severe heating and a game that would no
     * longer hold full speed (SNAKEATEROP, Helio G99).
     *
     * Every loop below now yields that ability back. It does not make the scan faster; it makes it
     * STOP.
     */
    suspend fun fetchForGame(serial: String?, crc: String): Result {
        val c = crc.trim().uppercase()
        if (!CRC_RE.matches(c))
            return Result("", emptyList(), "No game CRC yet. Boot the game first.")

        var gametitle = ""
        val entries = mutableListOf<Entry>()

        // Patches from the BUNDLED DB first (offline, complete — every <SERIAL>_<CRC>.pnach),
        // deduped by name; the network lookups below only add anything fresher.
        val bundled = serial?.takeIf { it.isNotBlank() }?.let { bundledForVersion(it.uppercase(), c) }
        val bundledFits = bundled != null && bundled.second.none { it.otherVersion }
        if (bundled != null && bundledFits) {
            gametitle = bundled.first
            entries += bundled.second
        }

        // Patches (widescreen / fixes): prefer <serial>_<crc>, fall back to <crc>.
        val patchCandidates = buildList {
            if (!serial.isNullOrBlank()) add("${serial}_$c")
            add(c)
        }
        for (name in patchCandidates) {
            currentCoroutineContext().ensureActive()
            val text = get("$RAW_BASE/patches/$name.pnach") ?: continue
            val (gt, es) = parse(text, "patches")
            if (gametitle.isEmpty()) gametitle = gt
            val seen = entries.mapTo(HashSet()) { it.name }
            for (e in es) if (seen.add(e.name)) entries += e
            break // first existing patches file wins
        }

        // Also merge improvement patches from the Gabominated compilation (No-Blur etc.),
        // skipping any whose name already came from the official DB.
        for (name in patchCandidates) {
            currentCoroutineContext().ensureActive()
            val text = get("$GABO_BASE/$GABO_DIR/$name.pnach") ?: continue
            val (gt, es) = parse(text, "patches")
            if (gametitle.isEmpty()) gametitle = gt
            val seen = entries.mapTo(HashSet()) { it.name }
            for (e in es) if (seen.add(e.name)) entries += e
            break
        }

        // Nothing for this version. Another version's patches do fit some discs, such as a
        // translation of the same release, so list them, marked.
        if (entries.isEmpty() && bundled != null && !bundledFits) {
            if (gametitle.isEmpty()) gametitle = bundled.first
            entries += bundled.second
        }

        // Cheats (community DBs).
        fetchCheats(serial, c)?.let { (gt, es) ->
            if (gametitle.isEmpty()) gametitle = gt
            entries += es
        }

        if (entries.isEmpty())
            return Result("", emptyList(), "No patches or cheats in the database for ${serial ?: c}.")
        return Result(gametitle, entries, null, serial?.uppercase().orEmpty(), c)
    }

    // Dedup key for cheats: case- and whitespace-insensitive. The serial fallback below can
    // match SEVERAL revision files for one game (GTA:SA has 3+), and the same cheat is often
    // spelled slightly differently across them ("Infinite Health" vs "infinite  health") — an
    // exact-name set let those through as near-duplicates, so the list "repeated forever".
    private val WS_RE = Regex("\\s+")
    internal fun cheatKey(name: String) = name.trim().lowercase().replace(WS_RE, " ")

    /** Only the patches the app ships for [serial]: offline and instant, so the browser can show
     *  them while the online sources are still loading. [crc] is the disc's version when known. */
    fun bundledForSerial(serial: String, crc: String?): Result {
        val s = serial.trim().uppercase()
        val (gt, es, found) = if (crc != null) bundledForVersion(s, crc) else bundledPatchesForSerial(s)
        return Result(gt, es, null, s, found)
    }

    /** Fetch + parse community cheats for a game across [sources]. Matches
     *  each repo's tree by CRC (exact) first, then by serial as a fallback;
     *  dedupes entries by normalized name (earlier sources win). Null if nothing found. */
    private suspend fun fetchCheats(
        serial: String?,
        crc: String,
        sources: List<CheatSource> = CHEAT_SOURCES,
    ): Pair<String, List<Entry>>? {
        val c = crc.uppercase()
        val s = serial?.uppercase()
        val haveCrc = CRC_RE.matches(c)
        if (!haveCrc && s == null) return null

        var gametitle = ""
        val entries = mutableListOf<Entry>()
        val seenNames = HashSet<String>()
        for (src in sources) {
            // Between sources, each a file list that may have to be downloaded. This is the check
            // that matters most: it is where the bulk of the time goes.
            currentCoroutineContext().ensureActive()
            val tree = cheatTree(src)
            if (tree.isEmpty()) continue
            for (m in matchCheatFiles(tree, if (haveCrc) c else null, s)) {
                currentCoroutineContext().ensureActive()
                val text = get("${src.raw}/${rawPath(m)}") ?: continue
                val (gt, es) = parse(text, "cheats")
                if (gametitle.isEmpty()) gametitle = gt
                val other = haveCrc && !m.substringAfterLast('/').contains(c, ignoreCase = true)
                for (e in es) if (seenNames.add(cheatKey(e.name))) entries += e.copy(otherVersion = other)
            }
        }
        return if (entries.isEmpty()) null else gametitle to entries
    }

    /**
     * The files in [tree] that belong to a game: every file whose name holds [crc], or when none
     * does, the ones named for [serial], either "<SERIAL>_<CRC>.pnach" or "<CRC> - <title>
     * <SERIAL>.pnach" as the large database names most of its files.
     */
    internal fun matchCheatFiles(tree: List<String>, crc: String?, serial: String?): List<String> {
        val c = crc?.uppercase()
        val s = serial?.uppercase()
        val byCrc = if (c != null) tree.filter { it.substringAfterLast('/').uppercase().contains(c) } else emptyList()
        if (byCrc.isNotEmpty() || s == null) return byCrc
        return tree.filter {
            val base = it.substringAfterLast('/').uppercase()
            base.startsWith("${s}_") || base.endsWith(" $s.PNACH")
        }
    }

    /**
     * A repository path as a URL path, each segment percent-encoded. Escaping only spaces was not
     * enough once file names carry game titles: "Resident Evil Outbreak File #2" cut the URL off
     * at the '#' (404) and "120%" made it invalid (400).
     */
    internal fun rawPath(path: String): String =
        path.split('/').joinToString("/") { java.net.URLEncoder.encode(it, "UTF-8").replace("+", "%20") }

    /** [paths] under any of [folders]; all of them when [folders] is empty. */
    internal fun inFolders(paths: List<String>, folders: List<String>): List<String> =
        if (folders.isEmpty()) paths else paths.filter { p -> folders.any { p.startsWith(it) } }

    /** Cached file listing for a cheat source, limited to its [CheatSource.folders]. The disk cache
     *  keeps the whole list, so changing the folders never needs a fresh download. */
    private suspend fun cheatTree(src: CheatSource): List<String> {
        cheatTreeCache[src.raw]?.let { return it }
        val all = readTreeCache(src.tree) ?: run {
            currentCoroutineContext().ensureActive()
            val json = fetchTree(src.tree) ?: return emptyList()
            currentCoroutineContext().ensureActive() // the regex below is the CPU-heavy part
            TREE_PATH_RE.findAll(json).map { it.groupValues[1] }.toList()
                .also { if (it.isNotEmpty()) writeTreeCache(src.tree, it) }
        }
        val paths = inFolders(all, src.folders)
        if (paths.isNotEmpty()) cheatTreeCache[src.raw] = paths
        return paths
    }

    /**
     * Cheats for a game from the large cheat database only, for the browser's separate button.
     *
     * Needs the disc CRC for most matches; without a booted game it comes from [crc] (an earlier
     * search's), else from the bundled patch database, else the serial alone is tried.
     */
    suspend fun fetchLargeCheats(serial: String, crc: String?): Result {
        val s = serial.trim().uppercase()
        val c = crc?.trim()?.uppercase()?.takeIf { CRC_RE.matches(it) }
            ?: bundledPatchesForSerial(s).third.takeIf { CRC_RE.matches(it) }
            ?: ""
        val found = fetchCheats(s, c, listOf(LARGE_CHEAT_SOURCE))
            ?: return Result("", emptyList(), null, s, c)
        return Result(found.first, found.second, null, s, c)
    }

    /** True while a default source's file list is being left alone after a failure, so a search
     *  that found nothing can say the database was unreachable rather than empty. */
    fun listingsUnavailable(): Boolean {
        val now = System.currentTimeMillis()
        return (listOf(TREE_URL, GABO_TREE) + CHEAT_SOURCES.map { it.tree })
            .any { (treeRetryAfter[it] ?: 0L) > now }
    }

    /** [listingsUnavailable] for the large cheat database. */
    fun largeListingUnavailable(): Boolean =
        (treeRetryAfter[LARGE_CHEAT_SOURCE.tree] ?: 0L) > System.currentTimeMillis()

    /** A GitHub file list, or null when it failed or failed recently. See [treeRetryAfter]. */
    private fun fetchTree(url: String): String? {
        treeRetryAfter[url]?.let { if (System.currentTimeMillis() < it) return null }
        val resp = runCatching { HttpClient.doRequest(url, "GET", null, USER_AGENT, 15000) }.getOrNull()
        if (resp != null && resp.statusCode == 200 && resp.data.isNotEmpty()) {
            treeRetryAfter.remove(url)
            return String(resp.data, Charsets.UTF_8)
        }
        val code = resp?.statusCode ?: -1
        val wait = if (code == 403 || code == 429) TREE_RETRY_RATE_LIMITED_MS else TREE_RETRY_FAILED_MS
        treeRetryAfter[url] = System.currentTimeMillis() + wait
        Log.w(TAG, "file list $url: status=$code, not asked for again for ${wait / 60000} min")
        return null
    }

    /** Browse by serial only — for games picked from the library before being
     *  booted, where we have the serial but not the disc CRC. Looks the game up
     *  in the repo file tree to find its `<serial>_<crc>.pnach`; the CRC comes
     *  back in [Result.crc] so the caller can name the saved file correctly. */
    suspend fun fetchForSerial(serial: String?): Result {
        val s = serial?.trim()?.uppercase()
        if (s.isNullOrBlank() || !SERIAL_RE.matches(s))
            return Result("", emptyList(), "This game has no serial to search the patch database with.")

        var gametitle = ""
        var resolvedCrc = ""
        val entries = mutableListOf<Entry>()

        // Patches from the BUNDLED patch DB first (offline, complete). The per-game
        // settings view has no booted disc, so it can't take the by-CRC raw-URL path the
        // in-game view uses and instead listed the repo via the GitHub git-tree API — which
        // is rate-limited (60/hr unauth) AND truncates for a repo this size, so a specific
        // serial's patch often wasn't in the returned list. Result: cheats (smaller repos)
        // showed but patches didn't. The core already carries every `<SERIAL>_<CRC>.pnach`,
        // so read the serial's patches straight from it — no network,
        // no rate limit, no truncation. The network below then only SUPPLEMENTS (fresher
        // patches / Gabominated / cheats).
        bundledPatchesForSerial(s).let { (gt, es, crc) ->
            if (es.isNotEmpty()) {
                if (gametitle.isEmpty()) gametitle = gt
                entries += es
                if (resolvedCrc.isEmpty()) resolvedCrc = crc
            }
        }

        val tree = repoTree()

        // Patches: find this serial's file in the PCSX2 tree; its filename also
        // gives us the CRC, which we then reuse to look up cheats. Supplements the
        // bundled patches above (dedup by name), so a truncated/rate-limited tree no
        // longer wipes the whole result.
        val match = tree.firstOrNull { it.startsWith("patches/${s}_", ignoreCase = true) }
        if (match != null) {
            get("$RAW_BASE/$match")?.let { text ->
                val (gt, es) = parse(text, "patches")
                if (gametitle.isEmpty()) gametitle = gt
                val seen = entries.mapTo(HashSet()) { it.name }
                for (e in es) if (seen.add(e.name)) entries += e
            }
            if (resolvedCrc.isEmpty())
                resolvedCrc = match.substringAfterLast('/')
                    .removeSuffix(".pnach")
                    .substringAfter("${s}_", "")
                    .substringBefore('_')
                    .uppercase()
        }

        // Gabominated improvement patches (matched by serial in its file tree).
        gaboTree().firstOrNull { it.substringAfterLast('/').startsWith("${s}_", ignoreCase = true) }
            ?.let { gm ->
                get("$GABO_BASE/${gm.replace(" ", "%20")}")?.let { text ->
                    val (gt, es) = parse(text, "patches")
                    if (gametitle.isEmpty()) gametitle = gt
                    val seen = entries.mapTo(HashSet()) { it.name }
                    for (e in es) if (seen.add(e.name)) entries += e
                }
                if (resolvedCrc.isEmpty())
                    resolvedCrc = gm.substringAfterLast('/').removeSuffix(".pnach")
                        .substringAfter("${s}_", "").substringBefore('_').uppercase()
            }

        // Cheats: matched by CRC (from the patches filename) or by serial.
        fetchCheats(s, resolvedCrc)?.let { (gt, es) ->
            if (gametitle.isEmpty()) gametitle = gt
            entries += es
        }

        if (entries.isEmpty())
            return Result("", emptyList(), "No patches or cheats in the database for $s.")
        return Result(gametitle, entries, null, s, resolvedCrc)
    }

    /** The pnach files compiled into the core whose names start with [prefix], ignoring case, as
     *  (name, text). Empty when there is none. The core reads the same copy when a game starts, so
     *  what is listed is what applies. */
    fun bundledFiles(prefix: String): List<Pair<String, String>> = runCatching {
        NativeApp.getBundledPnachFiles(prefix).orEmpty().toList().chunked(2) { (name, text) ->
            name.toString(Charsets.UTF_8) to text.toString(Charsets.UTF_8)
        }
    }.getOrElse {
        Log.w(TAG, "bundled patches read failed: ${it.message}")
        emptyList()
    }

    /** Patches for [serial] from the ones compiled into the core. Offline, complete, and
     *  immune to the GitHub API's rate limit and tree truncation. */
    private fun bundledPatchesForSerial(serial: String) =
        patchesFromFiles(serial, bundledFiles("${serial}_"))

    private fun bundledForVersion(serial: String, crc: String) =
        patchesForVersion(serial, crc, bundledFiles("${serial}_"))

    /** Like [patchesFromFiles], but only from the files for version [crc] of the disc. When there
     *  is none, from the other versions' files, with every entry marked [Entry.otherVersion]. */
    internal fun patchesForVersion(
        serial: String,
        crc: String,
        files: List<Pair<String, String>>,
    ): Triple<String, List<Entry>, String> {
        val own = files.filter { (name, _) -> name.startsWith("${serial}_$crc", ignoreCase = true) }
        if (own.isNotEmpty()) return patchesFromFiles(serial, own)
        val (title, entries, found) = patchesFromFiles(serial, files)
        return Triple(title, entries.map { it.copy(otherVersion = true) }, found)
    }

    /** [files] are (name, text) of this serial's `<SERIAL>_<CRC>.pnach` files. Returns (gametitle,
     *  entries, crc): one entry per name, the first file's title and CRC. Empty for no files. */
    internal fun patchesFromFiles(
        serial: String,
        files: List<Pair<String, String>>,
    ): Triple<String, List<Entry>, String> {
        var gametitle = ""
        var crc = ""
        val entries = mutableListOf<Entry>()
        val seen = HashSet<String>()
        for ((name, text) in files) {
            val (gt, es) = parse(text, "patches")
            if (gametitle.isEmpty()) gametitle = gt
            for (entry in es) if (seen.add(entry.name)) entries += entry
            if (crc.isEmpty())
                crc = name.substringBeforeLast('.').drop(serial.length + 1).substringBefore('_').uppercase()
        }
        return Triple(gametitle, entries, crc)
    }

    /** File listing of the Gabominated patch fork, cached for the session. */
    private fun gaboTree(): List<String> {
        gaboTreeCache?.let { return it }
        readTreeCache(GABO_TREE)?.let { gaboTreeCache = it; return it }
        val json = fetchTree(GABO_TREE) ?: return emptyList()
        val paths = TREE_PATH_RE.findAll(json).map { it.groupValues[1] }.toList()
        if (paths.isNotEmpty()) {
            gaboTreeCache = paths
            writeTreeCache(GABO_TREE, paths)
        }
        return paths
    }

    /** File listing of the whole patch repo, cached for the session. */
    private fun repoTree(): List<String> {
        treeCache?.let { return it }
        readTreeCache(TREE_URL)?.let { treeCache = it; return it }
        val json = fetchTree(TREE_URL) ?: return emptyList()
        val paths = TREE_PATH_RE.findAll(json).map { it.groupValues[1] }.toList()
        if (paths.isNotEmpty()) {
            treeCache = paths
            writeTreeCache(TREE_URL, paths)
        }
        return paths
    }

    // Enable lists are keyed by section name. Installing an existing name would
    // arm a disabled group or shadow a local edit, even in a different file.
    @Synchronized
    internal fun installOnline(dir: File, serial: String, crc: String, title: String, entries: List<Entry>): List<Entry> {
        if (entries.isEmpty()) return emptyList()
        require(serial.isNotBlank() && '/' !in serial && crc.matches(Regex("[0-9A-Fa-f]{8}")))
        val prefix = "${serial}_${crc.uppercase()}"
        // Patch.cpp loads every revision for cheats, only the current CRC for patches.
        val scope = if (dir.name == "cheats") "${serial}_" else prefix
        dir.mkdirs()
        val names = mutableSetOf<String>()
        for (file in checkNotNull(dir.listFiles())) {
            if (!file.extension.equals("pnach", true)) continue
            if (!file.name.startsWith(scope, true) && !file.name.startsWith(crc, true)) continue
            file.forEachLine { line ->
                SECTION_RE.find(line.substringBefore("//"))?.let { names.add(cheatKey(it.groupValues[1])) }
            }
        }
        val added = entries.filter { it.name.isNotBlank() && names.add(cheatKey(it.name)) }
        if (added.isEmpty()) return emptyList()

        val tmp = File.createTempFile("$prefix-online-", ".tmp", dir)
        try {
            tmp.writeText(buildPnach(title, added))
            java.nio.file.Files.move(tmp.toPath(), File(dir, "${tmp.nameWithoutExtension}.pnach").toPath())
        } finally {
            tmp.delete()
        }
        return added
    }

    /** Whether the core loads [file] for the disc with this [serial] and [crc] (both upper case).
     *  As in Patch::FindPatchFilesOnDisk: cheats of any version of the disc, patches only of this one. */
    fun loadsFor(file: File, serial: String?, crc: String?): Boolean {
        val stem = file.nameWithoutExtension.uppercase()
        if (crc != null && (stem.startsWith(crc) || (serial != null && stem.startsWith("${serial}_$crc")))) return true
        return serial != null && isCheat(file) && stem.startsWith("${serial}_")
    }

    /** The serial and CRC a file made for one disc has in its name ("SLUS-20312_BB3D833A my codes.pnach").
     *  An arcade game's file has its game ID ("NM00012.pnach"); every arcade game has CRC 0. */
    fun discInName(file: File): Pair<String, String>? {
        val name = file.name.uppercase()
        return DISC_NAME_RE.find(name)?.let { it.groupValues[1] to it.groupValues[2] }
            ?: ARCADE_NAME_RE.find(name)?.let { it.value to "00000000" }
    }

    /** Whether the core runs [file]'s sections without their names in the enable list, as it does an
     *  arcade game's patches (Patch::ReloadEnabledLists). */
    fun runsUnlisted(file: File): Boolean = !isCheat(file) && ARCADE_NAME_RE.containsMatchIn(file.name.uppercase())

    /** Whether the core reads [file] as cheats, which the Cheats option and Hardcore can hold back. */
    fun isCheat(file: File): Boolean = file.parentFile?.name == "cheats"

    /** Build a `.pnach` (gametitle + the given entries' blocks) for writing. */
    fun buildPnach(gametitle: String, entries: List<Entry>): String = buildString {
        if (gametitle.isNotEmpty()) append("gametitle=").append(gametitle).append("\n\n")
        entries.forEach { append(it.body.trimEnd()).append("\n\n") }
    }

    private fun get(url: String): String? {
        val resp = runCatching { HttpClient.doRequest(url, "GET", null, USER_AGENT, 15000) }
            .getOrElse { Log.w(TAG, "get $url failed: ${it.message}"); return null }
        if (resp.statusCode != 200 || resp.data.isEmpty()) {
            if (resp.statusCode != 404)
                Log.w(TAG, "get $url: status=${resp.statusCode} size=${resp.data.size}")
            return null
        }
        return String(resp.data, Charsets.UTF_8)
    }

    private fun parse(pnach: String, source: String): Pair<String, List<Entry>> {
        val gametitle = GAMETITLE_RE.find(pnach)?.groupValues?.get(1)?.trim().orEmpty()
        val entries = mutableListOf<Entry>()
        var name: String? = null
        var desc = ""
        val body = StringBuilder()
        fun flush() {
            val n = name
            if (n != null) entries.add(Entry(n, desc, body.toString().trimEnd(), source))
            name = null; desc = ""; body.setLength(0)
        }
        for (line in pnach.lines()) {
            val h = SECTION_RE.find(line.substringBefore("//"))
            if (h != null) {
                flush()
                name = h.groupValues[1].trim()
                body.append(line).append('\n')
            } else if (name != null) {
                body.append(line).append('\n')
                if (desc.isEmpty()) COMMENT_RE.find(line)?.let { desc = it.groupValues[1].trim() }
            }
        }
        flush()
        return gametitle to entries
    }

    // ---- Installed-file editing (per-cheat on/off) ----

    /** A cheat/patch parsed from an on-disk `.pnach`. [enabled] is true when at least one of its
     *  `patch=` lines is active (not `//`-commented). [lines] are the numbers of those lines in the file.
     *  [group] is the `[Section]` they are in, null above the first one. The core runs a section, which is
     *  one patch, only when its name is in the enable list. [whole] marks the switch with the section's
     *  name, which is for all of it; the others are for the lines under one `//` note in it. */
    data class LocalCheat(
        val name: String,
        val description: String,
        val enabled: Boolean,
        val lines: List<Int>,
        val group: String? = null,
        val whole: Boolean = false,
    )

    /** [cheats] as the core runs them with [enabledNames] in the enable list. Outside a section no name is
     *  needed. */
    fun asTheCoreRuns(cheats: List<LocalCheat>, enabledNames: Collection<String>): List<LocalCheat> {
        val active = sections(cheats.filter { it.enabled })
        return cheats.map {
            if (it.group == null) it
            else it.copy(enabled = it.group in enabledNames && (if (it.whole) it.group in active else it.enabled))
        }
    }

    /** The sections [cheats] are in. */
    fun sections(cheats: List<LocalCheat>): List<String> = cheats.mapNotNull { it.group }.distinct()

    /**
     * Turn the switches numbered [flipped] of [pnach] [on] or off, with [enabledNames] in the enable list.
     * Returns the file's new text and the sections that are then on.
     *
     * A section goes on and off by its name alone, and its lines stay as the author left them. When it goes
     * on, its first lines become active if they are not, as older versions commented those out, and all of
     * them if none is. A switch for one note's lines comments out those lines, and going on takes the
     * section along.
     */
    fun withSwitches(
        pnach: String,
        enabledNames: Collection<String>,
        flipped: Collection<Int>,
        on: Boolean,
    ): Pair<String, List<String>> {
        val cheats = parseInstalled(pnach, "").second
        val active = cheats.map { it.enabled }.toBooleanArray()
        val names = sections(cheats).filterTo(LinkedHashSet()) { it in enabledNames }
        for (i in flipped.sorted()) {
            val group = cheats[i].group
            val section = if (cheats[i].whole) cheats.indices.filter { cheats[it].group == group } else listOf(i)
            if (on) {
                if (group != null) names.add(group)
                if (section.none { active[it] }) section.forEach { active[it] = true }
                active[i] = true
            } else if (group != null && cheats[i].whole) {
                names.remove(group)
            } else if (group == null || group in names) { // Not when its section has just gone off.
                active[i] = false
            }
        }
        val lines = pnach.lines().toMutableList()
        cheats.forEachIndexed { i, cheat ->
            if (active[i] != cheat.enabled) for (n in cheat.lines) lines[n] = withPatchLine(lines[n], active[i])
        }
        val text = if (cheats.indices.any { active[it] != cheats[it].enabled }) lines.joinToString("\n") else pnach
        return text to names.filter { name -> cheats.indices.any { active[it] && cheats[it].group == name } }
    }

    /** A `patch=` line, active or commented out. */
    private fun withPatchLine(line: String, active: Boolean): String {
        val lead = line.takeWhile { it == ' ' || it == '\t' }
        val bare = line.substring(lead.length).trimStart('/').trimStart()
        return if (active) lead + bare else "$lead//$bare"
    }

    // `/{0,2}` = an OPTIONAL leading // (0, 1 or 2 slashes). The old `//?` required
    // at least one slash, so ACTIVE `patch=` lines never matched — the per-cheat
    // editor/browser then saw zero cheats in any normal file, and toggling a cheat
    // off was silently ignored. Must match both active and //-commented patch lines.
    private val PATCH_LINE_RE = Regex("^\\s*/{0,2}\\s*patch\\s*=", RegexOption.IGNORE_CASE)
    private val META_COMMENT_RE = Regex("^[A-Z]{4}-\\d{5}\\s+[0-9A-Fa-f]{8}$")

    /** True if [line] is a `patch=` command (whether active or `//`-commented). */
    fun isPatchCommand(line: String): Boolean = PATCH_LINE_RE.containsMatchIn(line)

    /**
     * Parse an installed `.pnach` into individual cheats for the per-cheat editor.
     * Handles BOTH conventions that show up on disk:
     *   • PCSX2 database `[Section]` blocks, and
     *   • community / ARMSX2-flattened `//Comment` headers followed by `patch=` lines.
     * A cheat starts at a `[Section]` line, or at a plain `//comment` line that
     * follows a completed block. A cheat is [LocalCheat.enabled] when any of its
     * `patch=` lines is active. Blocks with no `patch=` lines (bare headers,
     * gametitle) are dropped.
     */
    fun parseInstalled(pnach: String, source: String): Pair<String, List<LocalCheat>> {
        val gametitle = GAMETITLE_RE.find(pnach)?.groupValues?.get(1)?.trim().orEmpty()
        val cheats = mutableListOf<LocalCheat>()
        var name: String? = null
        var desc = ""
        var lines = mutableListOf<Int>()
        var hasActive = false
        var group: String? = null
        var whole = false
        fun flush() {
            val n = name
            if (n != null && lines.isNotEmpty()) cheats.add(LocalCheat(n, desc, hasActive, lines, group, whole))
            name = null; desc = ""; lines = mutableListOf(); hasActive = false; whole = false
        }
        pnach.lines().forEachIndexed { number, line ->
            val trimmed = line.trim()
            // Skip file-level metadata (gametitle + ARMSX2 import markers).
            if (trimmed.isEmpty() || trimmed.startsWith("gametitle", ignoreCase = true)) return@forEachIndexed
            val label = SECTION_RE.find(line.substringBefore("//"))?.groupValues?.get(1)
            val commented = trimmed.startsWith("//")
            when {
                label != null -> { flush(); group = label; name = label.trim(); whole = true }
                isPatchCommand(trimmed) -> {
                    if (name == null) name = "Unlabelled"
                    lines.add(number)
                    if (!commented) hasActive = true
                }
                commented -> {
                    val text = trimmed.trimStart('/').trim()
                    if (text.equals("ARMSX2 manual PNACH", ignoreCase = true) || META_COMMENT_RE.matches(text))
                        return@forEachIndexed // our own import markers — not a cheat header
                    // A comment after a completed block starts the next cheat.
                    if (lines.isNotEmpty()) flush()
                    if (name == null) name = text.ifEmpty { null }
                    else if (desc.isEmpty()) desc = text
                }
            }
        }
        flush()
        return gametitle to cheats
    }
}
