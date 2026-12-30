package com.armsx2

import com.armsx2.runtime.MainActivityRuntime

import android.content.Context
import android.net.Uri
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import java.io.File

/**
 * Box-art style for the library: 2D flat scans (the "default" mirror, JPG) or
 * 3D rendered cases (the "3d" mirror, PNG). Both come from the same xlenore
 * repos. Persisted in MainActivityRuntime.prefs and read by [GameInfo.coverUrl], so flipping
 * it recomposes the grid and re-downloads covers in the chosen style.
 */
object CoverArtStyle {
    private const val KEY = "library.coverArt3d"
    val use3d = mutableStateOf(false)
    fun load() { use3d.value = MainActivityRuntime.prefs.getBoolean(KEY, false) }
    fun set(value: Boolean) {
        use3d.value = value
        MainActivityRuntime.prefs.edit().putBoolean(KEY, value).apply()
    }
}

/**
 * Where PS2 covers are downloaded from (issue #1086). Empty: xlenore's ps2-covers, as always. Else a
 * GitHub repository laid out as xlenore's (covers/default/<serial>.jpg, covers/3d/<serial>.png), named
 * "owner/repo" or "owner/repo@branch" (main when no branch is given), or a full http(s) address with
 * {serial} in it, where {style} becomes default or 3d and {ext} jpg or png. PS1 games keep psx-covers.
 */
object CoverSource {
    private const val KEY = "library.coverSource"
    private val REPO = Regex("^([A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+)(?:@([A-Za-z0-9_./-]+))?$")

    val custom = mutableStateOf("")

    /** The library's sheet for it is open. */
    val editing = mutableStateOf(false)

    fun load() {
        custom.value = runCatching { MainActivityRuntime.prefs.getString(KEY, "") }.getOrNull().orEmpty()
    }

    fun set(value: String) {
        custom.value = value.trim()
        MainActivityRuntime.prefs.edit().putString(KEY, custom.value).apply()
    }

    private fun template(v: String) = v.contains("{serial}") && (v.startsWith("https://") || v.startsWith("http://"))

    /** Whether [value] is a source this understands (empty is the default). */
    fun valid(value: String): Boolean = value.trim().let { it.isEmpty() || REPO.matches(it) || template(it) }

    /** A PS2 cover's address in the source chosen, or null for the default's. */
    fun url(serial: String, use3d: Boolean): String? {
        val v = custom.value.trim()
        if (v.isEmpty()) return null
        REPO.matchEntire(v)?.let { m ->
            val branch = m.groupValues[2].ifEmpty { "main" }
            return "https://raw.githubusercontent.com/${m.groupValues[1]}/$branch/covers/" + if (use3d) "3d/$serial.png" else "default/$serial.jpg"
        }
        if (template(v)) return v.replace("{serial}", serial).replace("{style}", if (use3d) "3d" else "default").replace("{ext}", if (use3d) "png" else "jpg")
        return null
    }

    /** A PS2 cover's address: the source chosen, else xlenore's. */
    fun ps2Url(serial: String, use3d: Boolean): String = url(serial, use3d)
        ?: if (use3d) "https://raw.githubusercontent.com/xlenore/ps2-covers/main/covers/3d/$serial.png"
        else "https://raw.githubusercontent.com/xlenore/ps2-covers/main/covers/default/$serial.jpg"
}

/**
 * Show the romanised title for games whose real title isn't English (issue #338).
 *
 * Default OFF = show each game under its own name, which for a Japanese release is the
 * Japanese one. That's the GameDB's curated title and it matches desktop, whose
 * `GetTitle(force_en = false)` does the same. On, the library reads the `name-en` the
 * database carries for exactly these games.
 *
 * Only affects titles the DATABASE provides — a game that isn't in the DB keeps its
 * filename-derived name either way, because there's nothing to translate it to.
 */
object EnglishTitles {
    private const val KEY = "library.englishTitles"
    val enabled = mutableStateOf(false)
    fun load() { enabled.value = MainActivityRuntime.prefs.getBoolean(KEY, false) }
    fun set(value: Boolean) {
        enabled.value = value
        MainActivityRuntime.prefs.edit().putBoolean(KEY, value).apply()
    }
}

/**
 * Per-game display-name overrides. Modded discs routinely report a garbage internal title —
 * "UN6 A35" for a Naruto Ultimate Ninja 5 mod, "5" for a Tekken 6 one — and the GameDB can't
 * correct them, because the serial still belongs to the base game it was built from. The user
 * pins a readable name here and the library shows it wherever the parsed title would appear.
 *
 * Keyed by [GameInfo.settingsKey], the same identity per-game settings use, so a renamed game
 * keeps its name across a re-scan. [enabled] gates the whole feature, so the real titles can be
 * brought back for a look without discarding any overrides.
 */
object CustomNames {
    private const val KEY_ENABLED = "library.customNames"
    private const val KEY_PREFIX = "library.customName."

    val enabled = mutableStateOf(true)

    /** Bumped on every edit. Read inside [nameFor] so a rename recomposes the library:
     *  the names themselves live in prefs, which Compose cannot observe on its own. */
    val version = mutableIntStateOf(0)

    fun load() { enabled.value = MainActivityRuntime.prefs.getBoolean(KEY_ENABLED, true) }

    fun set(value: Boolean) {
        enabled.value = value
        MainActivityRuntime.prefs.edit().putBoolean(KEY_ENABLED, value).apply()
        version.intValue++
    }

    /** The override to DISPLAY for [key] — null when unset, blank, or the feature is off. */
    fun nameFor(key: String?): String? {
        version.intValue // subscribe: see [version]
        if (!enabled.value || key.isNullOrBlank()) return null
        return stored(key)
    }

    /** The stored override regardless of [enabled] — the editor must show what's saved even
     *  while the feature is toggled off, or turning it off would look like data loss. */
    fun stored(key: String?): String? {
        if (key.isNullOrBlank()) return null
        return MainActivityRuntime.prefs.getString(KEY_PREFIX + key, null)?.takeIf { it.isNotBlank() }
    }

    /** Blank or null clears the override and restores the parsed title. */
    fun setName(key: String?, name: String?) {
        if (key.isNullOrBlank()) return
        val trimmed = name?.trim()
        MainActivityRuntime.prefs.edit().apply {
            if (trimmed.isNullOrEmpty()) remove(KEY_PREFIX + key) else putString(KEY_PREFIX + key, trimmed)
        }.apply()
        version.intValue++
    }
}

/**
 * User-made categories ("Onimusha", "Favorites", "Beat these already") a game can be filed under.
 *
 * TAGS, not folders: a game may be in any number of categories at once. Exclusive grouping would
 * force a "which one does it go in" decision on every game that plausibly belongs to two, and it
 * costs nothing to avoid.
 *
 * Keyed by [GameInfo.settingsKey] — the same identity per-game settings, custom names and custom
 * covers use — so categories survive a re-scan, and a game re-added from a different folder keeps
 * them. The known consequence: settingsKey is the SERIAL, so two copies of one game (a retail dump
 * and a modded build of it) are one entity here and cannot be filed apart. That is already true of
 * their settings, name and cover; making categories the lone exception would be more confusing than
 * the limitation. Keying on the URI instead was rejected because a SAF path changes when the folder
 * is re-picked, which would silently drop every category on a re-scan.
 *
 * Stored as one JSON object, category -> [keys], under a single pref. That shape is what both
 * consumers want: the picker lists categories, and the library filters by one. "Which categories is
 * this game in" is a scan of a map with tens of entries, which is nothing next to a frame.
 */
object GameCategories {
    private const val KEY = "library.categories"

    /** Bumped on every edit. Read inside the accessors so a change recomposes the library —
     *  the data lives in prefs, which Compose cannot observe (see [CustomNames.version]). */
    val version = mutableIntStateOf(0)

    /** category -> set of settingsKeys. Cached because the library reads it per frame. */
    private var cache: LinkedHashMap<String, MutableSet<String>>? = null

    private fun load(): LinkedHashMap<String, MutableSet<String>> {
        cache?.let { return it }
        val out = LinkedHashMap<String, MutableSet<String>>()
        runCatching {
            val raw = MainActivityRuntime.prefs.getString(KEY, null)
            if (!raw.isNullOrBlank()) {
                val obj = org.json.JSONObject(raw)
                for (name in obj.keys()) {
                    val arr = obj.optJSONArray(name) ?: continue
                    val members = linkedSetOf<String>()
                    for (i in 0 until arr.length()) {
                        arr.optString(i).takeIf { it.isNotBlank() }?.let(members::add)
                    }
                    out[name] = members
                }
            }
        }
        cache = out
        return out
    }

    private fun persist(map: LinkedHashMap<String, MutableSet<String>>) {
        val obj = org.json.JSONObject()
        // Sorted so the stored file is stable and the picker is alphabetical without re-sorting.
        for (name in map.keys.sortedBy { it.lowercase() }) {
            obj.put(name, org.json.JSONArray().apply { map[name]?.sorted()?.forEach(::put) })
        }
        MainActivityRuntime.prefs.edit().putString(KEY, obj.toString()).apply()
        cache = map
        version.intValue++
    }

    /** Every category name, alphabetical. Empty categories are kept — a user who makes one
     *  before filing anything into it should not watch it vanish. */
    fun names(): List<String> {
        version.intValue // subscribe
        return load().keys.sortedBy { it.lowercase() }
    }

    /** settingsKeys filed under [category]. */
    fun members(category: String): Set<String> {
        version.intValue // subscribe
        return load()[category].orEmpty()
    }

    /** Categories [key] belongs to. */
    fun categoriesFor(key: String?): List<String> {
        version.intValue // subscribe
        if (key.isNullOrBlank()) return emptyList()
        return load().entries.filter { key in it.value }.map { it.key }.sortedBy { it.lowercase() }
    }

    fun contains(category: String, key: String?): Boolean =
        !key.isNullOrBlank() && key in members(category)

    /** Create an empty category. No-op when it already exists, so the "New category" field
     *  cannot silently wipe an existing one that happens to share the name. */
    fun create(name: String) {
        val trimmed = name.trim()
        if (trimmed.isEmpty()) return
        val map = load()
        if (map.containsKey(trimmed)) return
        map[trimmed] = linkedSetOf()
        persist(map)
    }

    fun setMembership(category: String, key: String?, member: Boolean) {
        val trimmed = category.trim()
        if (trimmed.isEmpty() || key.isNullOrBlank()) return
        val map = load()
        val set = map.getOrPut(trimmed) { linkedSetOf() }
        if (member) set.add(key) else set.remove(key)
        persist(map)
    }

    fun rename(from: String, to: String) {
        val target = to.trim()
        if (target.isEmpty() || from == target) return
        val map = load()
        val members = map.remove(from) ?: return
        // Renaming onto an existing name merges rather than clobbering.
        map.getOrPut(target) { linkedSetOf() }.addAll(members)
        persist(map)
    }

    fun delete(category: String) {
        val map = load()
        if (map.remove(category) == null) return
        persist(map)
    }

    /** Drop a game from every category — used when it is removed from the library, so a
     *  stale key cannot keep a category looking non-empty. */
    fun forget(key: String?) {
        if (key.isNullOrBlank()) return
        val map = load()
        var touched = false
        for (set in map.values) if (set.remove(key)) touched = true
        if (touched) persist(map)
    }

    /** Called by the settings reset path. */
    fun clearAll() {
        MainActivityRuntime.prefs.edit().remove(KEY).apply()
        cache = null
        version.intValue++
    }
}

/** Show the game title under every cover in the main library grid (the old-UI behaviour),
 *  not only where a name is otherwise shown. Toggled from the library 3-dot overflow menu. */
object GridLabels {
    private const val KEY = "library.showGridNames"
    val show = mutableStateOf(false)
    fun load() { show.value = MainActivityRuntime.prefs.getBoolean(KEY, false) }
    fun set(value: Boolean) {
        show.value = value
        MainActivityRuntime.prefs.edit().putBoolean(KEY, value).apply()
    }
}

/**
 * Games the user has marked hidden from the library (long-press → Hide). Persisted by game URI so
 * it survives rescans. Also the intended way to get rid of stray non-game files that show up in the
 * list (e.g. BIOS dumps kept in a scanned subfolder). "Show hidden" reveals them so they can be
 * unhidden again.
 */
object HiddenGames {
    private const val KEY = "library.hiddenGames"
    private const val SHOW_KEY = "library.showHidden"
    val hidden = mutableStateOf<Set<String>>(emptySet())
    val showHidden = mutableStateOf(false)
    private fun keyOf(game: GameInfo) = game.uri.toString()
    fun load() {
        hidden.value = MainActivityRuntime.prefs.getStringSet(KEY, emptySet())?.toSet() ?: emptySet()
        showHidden.value = MainActivityRuntime.prefs.getBoolean(SHOW_KEY, false)
    }
    fun isHidden(game: GameInfo) = hidden.value.contains(keyOf(game))
    fun setHidden(game: GameInfo, value: Boolean) {
        val next = hidden.value.toMutableSet().apply { if (value) add(keyOf(game)) else remove(keyOf(game)) }
        hidden.value = next
        MainActivityRuntime.prefs.edit().putStringSet(KEY, next).apply()
    }
    fun setShowHidden(value: Boolean) {
        showHidden.value = value
        MainActivityRuntime.prefs.edit().putBoolean(SHOW_KEY, value).apply()
    }
}

/** Library toggle (the ⋮ menu's Arcade games only): the library shows only the Namco System 246/256
 *  arcade games, or every game. Kept across launches. */
object ArcadeOnly {
    private const val KEY = "library.arcadeOnly"
    val enabled = mutableStateOf(false)
    fun load() {
        enabled.value = MainActivityRuntime.prefs.getBoolean(KEY, false)
    }
    fun set(value: Boolean) {
        enabled.value = value
        MainActivityRuntime.prefs.edit().putBoolean(KEY, value).apply()
    }
    fun isArcade(game: GameInfo): Boolean = game.extension == com.armsx2.arcade.Arcade.BADGE
    /** Whether [game] stays in the library: any game while this is off, an arcade one while it is on. */
    fun shows(game: GameInfo): Boolean = !enabled.value || isArcade(game)
}

/**
 * Library toggle: show the game title under each cover on the shelves. Off by
 * default — the cover already carries the title and a label under every card
 * crowds the shelf UI — but exposed as a quick toggle on the library's left
 * rail for users who keep multiple versions of a game or browse by name.
 */
object LibraryTitles {
    private const val KEY = "library.showTitles"
    val show = mutableStateOf(false)
    fun load() { show.value = MainActivityRuntime.prefs.getBoolean(KEY, false) }
    fun set(value: Boolean) {
        show.value = value
        MainActivityRuntime.prefs.edit().putBoolean(KEY, value).apply()
    }
}

/** Whether the "Recently Played" shelf shows above the library (#263). Off =
 *  a single unified library with no recent shelf. Default on. */
object LibraryRecentShelf {
    private const val KEY = "library.showRecentlyPlayed"
    val show = mutableStateOf(true)
    fun load() { show.value = MainActivityRuntime.prefs.getBoolean(KEY, true) }
    fun set(value: Boolean) {
        show.value = value
        MainActivityRuntime.prefs.edit().putBoolean(KEY, value).apply()
    }
}

/**
 * Library view options: switch between the cover SHELF view and a compact LIST
 * view (game names only) for fast finding on small screens, plus a manual grid
 * size (columns + rows) that drives cover size in shelf view. 0 = Auto.
 * Persisted in MainActivityRuntime.prefs and observed by the library so changes recompose the grid.
 */
object LibraryView {
    private const val KEY_LIST = "library.listMode"
    private const val KEY_COLS = "library.gridColumns"
    private const val KEY_ROWS = "library.gridRows"
    const val MAX_COLS = 6
    const val MAX_ROWS = 5
    /** true = compact name list; false = cover shelves. */
    val listMode = mutableStateOf(false)
    /** Covers per row in shelf view; 0 = auto-fit to screen width. */
    val columns = mutableStateOf(0)
    /** Target visible rows in shelf view (caps cover height); 0 = auto. */
    val rows = mutableStateOf(0)
    fun load() {
        listMode.value = MainActivityRuntime.prefs.getBoolean(KEY_LIST, false)
        columns.value = MainActivityRuntime.prefs.getInt(KEY_COLS, 0).coerceIn(0, MAX_COLS)
        rows.value = MainActivityRuntime.prefs.getInt(KEY_ROWS, 0).coerceIn(0, MAX_ROWS)
    }
    fun setListMode(v: Boolean) {
        listMode.value = v
        MainActivityRuntime.prefs.edit().putBoolean(KEY_LIST, v).apply()
    }
    fun toggleListMode() = setListMode(!listMode.value)
    /** Cycle columns Auto→2→3→…→MAX→Auto (shelf view cover size). */
    fun cycleColumns() {
        val next = when {
            columns.value <= 0 -> 2
            columns.value >= MAX_COLS -> 0
            else -> columns.value + 1
        }
        columns.value = next
        MainActivityRuntime.prefs.edit().putInt(KEY_COLS, next).apply()
    }
    /** Cycle rows Auto→2→3→…→MAX→Auto (caps cover height). */
    fun cycleRows() {
        val next = when {
            rows.value <= 0 -> 2
            rows.value >= MAX_ROWS -> 0
            else -> rows.value + 1
        }
        rows.value = next
        MainActivityRuntime.prefs.edit().putInt(KEY_ROWS, next).apply()
    }
}

/**
 * One row in the games-list screen. Today the title/serial come from
 * filename parsing — game titles like "Final Fantasy X (USA) [SLUS-20312]"
 * are common dump conventions. compatibility is left at 0 (no stars filled)
 * until we add a gamedb JNI bridge.
 *
 * `platform` distinguishes PS1 ("ps1") from PS2 ("ps2") so we hit the
 * right cover repo: xlenore/ps2-covers vs xlenore/psx-covers. Native
 * (getGameSerialFromFd) tags its return with the platform when SYSTEM.CNF
 * is parseable; filename-only fallback defaults to "ps2".
 */
enum class GamePlatform(val key: String) {
    PS2("ps2"),
    PS1("ps1");

    companion object {
        fun fromKey(s: String?): GamePlatform =
            if (s == "ps1") PS1 else PS2
    }
}

data class GameInfo(
    val uri: Uri,
    val title: String,
    val serial: String?,
    val compatibility: Int = 0,    // 0..5 (TODO: pull from gamedb)
    val extension: String = "",    // upper-case container ext, e.g. "ISO", "CHD"
    val platform: GamePlatform = GamePlatform.PS2,
    /** GameDB `name-sort` — the title's sort key. For a Japanese game this is the kana
     *  reading, which is the only way the list sorts the way a Japanese reader expects:
     *  sorting the kanji sorts by codepoint, which is meaningless. Empty when the DB has
     *  no separate key (most non-JP games), or when the title came from the filename. */
    val titleSort: String = "",
    /** GameDB `name-en` — the romanised title, present only where the original isn't
     *  English. Its presence is exactly how we know [title] is non-English. */
    val titleEn: String = "",
    /** A playlist's discs (.m3u, see M3uPlaylist), in order; empty for anything else. Launching
     *  the playlist boots the first, and Swap Disc offers them all. */
    val discs: List<Uri> = emptyList(),
) {
    /** The title to show. Mirrors GameList.h's `GetTitle(force_en)`: the original unless
     *  English is asked for AND a separate English title exists. */
    /** A user override wins over both the parsed and the English title — it exists precisely
     *  because those are wrong for this disc (see [CustomNames]). */
    fun displayTitle(forceEn: Boolean): String =
        CustomNames.nameFor(settingsKey)
            ?: if (forceEn && titleEn.isNotEmpty()) titleEn else title

    /** The key to sort by. Mirrors GameList.h's `GetTitleSort(force_en)`, including the
     *  subtlety it documents: when a separate English title exists, [titleSort] is in the
     *  WRONG language for an English list, so the English title has to sort itself. */
    fun sortKey(forceEn: Boolean): String = when {
        // A renamed game sorts under the name the user actually sees; otherwise it files
        // itself under the garbage title they renamed it to get away from ("UN6 A35" landing
        // under U instead of N for Naruto).
        !CustomNames.nameFor(settingsKey).isNullOrBlank() -> CustomNames.nameFor(settingsKey)!!
        forceEn && titleEn.isNotEmpty() -> titleEn
        titleSort.isNotEmpty() -> titleSort
        else -> title
    }
    val coverUrl: String? get() = serial?.let { rawSerial ->
        // Cover Region: swap in the equivalent release's serial when the user asked for another
        // region's artwork. Falls back to this disc's own serial whenever there's no counterpart,
        // so an unmatched game looks exactly as it does today.
        coverUrlFor(CoverRegionIndex.coverSerialFor(rawSerial) ?: rawSerial)
    }

    /** This disc's OWN cover, ignoring the Cover Region choice. The card falls back to it when the
     *  regional cover 404s — not every game has art for every region in the cover repo, and losing
     *  a cover you previously had is worse than simply not getting the regional one. */
    val discCoverUrl: String? get() = serial?.let { coverUrlFor(it) }

    /** [coverUrl] in a given style, whatever the library's (PS2 Mode's Browser picks its own). */
    fun coverUrlAs(use3d: Boolean): String? = serial?.let { coverUrlFor(CoverRegionIndex.coverSerialFor(it) ?: it, use3d) }

    /** [discCoverUrl] in a given style. */
    fun discCoverUrlAs(use3d: Boolean): String? = serial?.let { coverUrlFor(it, use3d) }

    private fun coverUrlFor(s: String, use3d: Boolean = CoverArtStyle.use3d.value): String {
        arcadeCoverUrl(s, use3d)?.let { return it }
        // The cover source the player chose (#1086), for PS2 games.
        if (platform == GamePlatform.PS2) return CoverSource.ps2Url(s, use3d)
        val repo = when (platform) {
            GamePlatform.PS2 -> "ps2-covers"
            GamePlatform.PS1 -> "psx-covers"
        }
        // 3D cases live under covers/3d/*.png; flat 2D scans under
        // covers/default/*.jpg. Coil decodes by content, so the extension
        // mismatch on the cached file is fine.
        return if (use3d)
            "https://raw.githubusercontent.com/xlenore/$repo/main/covers/3d/$s.png"
        else
            "https://raw.githubusercontent.com/xlenore/$repo/main/covers/default/$s.jpg"
    }

    /** Human-readable region (USA / Europe / Japan / India / China / …). Prefers the
     *  curated GameDB region (so India/China/Korea/HK releases that share a serial PREFIX
     *  with Europe/Japan are labelled correctly — matching PCSX2), falling back to the
     *  serial-prefix heuristic when the serial isn't in the database. Shown under the
     *  cover so users can tell apart multiple regional versions of the same game. */
    val region: String? get() = serial?.let { gameDbRegion(it) ?: regionForSerial(it) }

    /** Region as a flag emoji (🇺🇸 / 🇪🇺 / 🇯🇵 / …) for the cover label, or null.
     *  Rendered ahead of the title so the region is always visible even when a
     *  long name wraps/ellipsizes. */
    val regionFlag: String? get() = region?.let { regionFlagFor(it) }

    /** The dump's file name as stored, extension included ("SLUS_216.78.iso"). */
    val fileName: String? get() = uri.lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':')
        ?.takeIf { it.isNotBlank() }

    /** A short version/edition tag shown under the title so two copies of the
     *  same game can be told apart: a disc-version token parsed from the dump
     *  filename (e.g. "v3.00") when present, otherwise the serial. */
    val versionTag: String? get() {
        val name = uri.lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':')
        return name?.let { FilenameParser.versionTokenOf(it) } ?: serial
    }

    /** Stable per-game identity used to key per-game SETTINGS (config.game.<key>).
     *  Disc games use their serial (byte-identical to before). Serial-less
     *  ELF/homebrew fall back to a normalized filename stem so their per-game
     *  settings persist across a reboot — a serial-keyed store silently dropped
     *  them to global at boot, which is issue #253. Derived purely from the ROM
     *  path so the boot path and the in-game overlay resolve the SAME key (the
     *  bug was the overlay saving under one key while boot read another). Stem
     *  keys can collide if two ELFs share a filename; acceptable for homebrew. */
    val settingsKey: String? get() = serial?.takeIf { it.isNotBlank() }
        ?: uri.lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':')
            ?.substringBeforeLast('.')?.trim()?.takeIf { it.isNotEmpty() }
}

/**
 * User-supplied cover overrides for games the online repo can't match — homebrew,
 * ELF ports, obscure dumps with no serial. Stored as image files under
 * `<dataRoot>/covers/custom/` (the in-app picker writes there) or in `<dataRoot>/covers/` itself, as
 * desktop PCSX2 keeps them (#1086). A cover is matched case-insensitively (png / jpg / jpeg / webp)
 * by the game's ROM filename, its serial, OR its displayed title, so dropping in a file named after
 * the game just works; with the 3D cover style, a name ending in _3d is taken first. A custom cover
 * always wins over the online repo cover.
 *
 * The two folders are not equal. One in covers/custom was set for the game on purpose, so it also
 * wins over the game's save icon (Memory Card Covers). The covers folder's own are box art, often
 * a whole downloaded set, and give way to the save icon.
 */
object CustomCovers {
    /** Bumped on set/remove so cover tiles re-resolve. */
    val version = mutableStateOf(0)

    // Not cached. This used to remember the first answer because assetCopyRoot re-ran a write
    // check on every call and could flip between the chosen folder and app-private storage.
    // It now returns the folder pinned at startup, and a cache filled before startup finished
    // would hold on to the wrong one.
    fun coversRoot(context: Context): File =
        MainActivityRuntime.dataFolder(MainActivityRuntime.assetCopyRoot(context), "covers")

    private const val CUSTOM_DIR = "custom"

    private fun dir(context: Context): File = File(coversRoot(context), CUSTOM_DIR)

    /** [file] is in covers/custom (the picker's folder): a cover set for the game on purpose, not
     *  box art from the covers folder itself. */
    fun inCustomFolder(file: File): Boolean = file.parentFile?.name == CUSTOM_DIR

    private fun filenameStem(game: GameInfo): String? =
        game.uri.lastPathSegment?.substringAfterLast('/')?.substringAfterLast(':')
            ?.substringBeforeLast('.')?.trim()?.takeIf { it.isNotEmpty() }

    /** Names the user might give the cover file, highest priority first. The ROM filename comes
     *  first: it is the one key two versions of a game don't share. GTA: San Andreas v1.03 and
     *  v3.00 are both SLUS-20946, so a cover keyed by serial showed on both (#517). A cover named
     *  by serial still applies to every version that has none of its own. */
    private fun keys(game: GameInfo): List<String> = buildList {
        filenameStem(game)?.let { add(it) }
        game.serial?.takeIf { it.isNotBlank() }?.let { add(it) }
        game.title.takeIf { it.isNotBlank() }?.let { add(it) }
        if (BuildConfig.LINUX && game.titleEn.isNotBlank()) add(game.titleEn)
    }

    /** Load all custom covers as lowercased-stem -> File, in ONE directory
     *  listing. The library preloads this once (and refreshes on [version]) so
     *  cover tiles can resolve synchronously instead of each doing its own I/O
     *  during a scroll — which raced and mis-assigned covers across games. */
    fun loadAll(context: Context): Map<String, File> {
        val byStem = HashMap<String, File>()
        // The picker's folder first (its covers win), then the covers folder's own.
        for (d in listOf(dir(context), coversRoot(context))) {
            val files = d.listFiles()?.filter { it.isFile && it.length() > 0L && it.extension.lowercase() in IMAGES } ?: continue
            for (f in files) byStem.putIfAbsent(f.nameWithoutExtension.lowercase(), f)
        }
        return byStem
    }

    private val IMAGES = setOf("png", "jpg", "jpeg", "webp")

    /** [loadAll], kept until a cover is set or removed: for screens that read it often (PS2 Mode's Browser). */
    @Volatile private var cache: Pair<Int, Map<String, File>>? = null

    fun cached(context: Context): Map<String, File> {
        val v = version.value
        cache?.takeIf { it.first == v }?.let { return it.second }
        return loadAll(context).also { cache = v to it }
    }

    /** Resolve [game]'s cover against a preloaded [loadAll] map. No I/O.
     *  Look-up keys are run through the same [sanitize] the writer uses, so a
     *  title containing : / \ etc. (which [targetFor] wrote as '_') still
     *  resolves; sanitize is a no-op for clean keys. */
    fun matchIn(map: Map<String, File>, game: GameInfo, use3d: Boolean = CoverArtStyle.use3d.value): File? =
        if (map.isEmpty()) null else matchKeys(map, keys(game), use3d)

    /** [matchIn] for the names [keys], highest priority first. A cover in covers/custom wins under
     *  any of them, so one set for the game is never hidden by box art in the covers folder named
     *  another way (its _3d case, say). */
    internal fun matchKeys(map: Map<String, File>, keys: List<String>, use3d: Boolean): File? {
        val names = buildList {
            for (key in keys) {
                val custom = sanitize(key).lowercase()
                if (BuildConfig.LINUX) {
                    val native = linuxCoverStem(key).lowercase()
                    if (native != custom) add(native)
                }
                add(custom)
            }
        }
        for (customOnly in booleanArrayOf(true, false)) for (key in names) {
            if (use3d) map[key + "_3d"]?.takeIf { !customOnly || inCustomFolder(it) }?.let { return it }
            map[key]?.takeIf { !customOnly || inCustomFolder(it) }?.let { return it }
        }
        return null
    }

    /** An existing custom cover for [game], or null. Single-game convenience
     *  (does its own listing) — used off the scroll path. */
    fun fileFor(context: Context, game: GameInfo): File? = matchIn(loadAll(context), game)

    /** Path the in-app picker writes to: the ROM filename, so the cover belongs to this file
     *  alone (see [keys]); the serial or title only when there is no filename. */
    private fun targetFor(context: Context, game: GameInfo): File {
        val key = filenameStem(game)
            ?: game.serial?.takeIf { it.isNotBlank() } ?: game.title.ifBlank { "cover" }
        return File(dir(context), sanitize(key) + ".png")
    }

    /** Copy [source] in as [game]'s cover, replacing its own prior one in any format. Only its
     *  own: the cover showing may be a serial-named one that other versions of the game use. */
    fun set(context: Context, game: GameInfo, source: Uri): Boolean = runCatching {
        val target = targetFor(context, game)
        dir(context).listFiles()
            ?.filter { it.isFile && it.nameWithoutExtension.equals(target.nameWithoutExtension, ignoreCase = true) }
            ?.forEach { it.delete() }
        target.parentFile?.mkdirs()
        context.contentResolver.openInputStream(source)?.use { ins ->
            target.outputStream().use { outs -> ins.copyTo(outs) }
        }
        (target.isFile && target.length() > 0L).also { if (it) version.value++ }
    }.getOrDefault(false)

    fun remove(context: Context, game: GameInfo): Boolean {
        val f = fileFor(context, game) ?: return false
        return f.delete().also { if (it) version.value++ }
    }

    /** Same substitutions as Path::SanitizeFileName on Linux. */
    internal fun linuxCoverStem(key: String) = key.replace('/', '_').replace('*', '_')

    private fun sanitize(s: String): String =
        s.replace(Regex("""[/\\:*?"<>|\n\r\t]"""), "_").trim().ifEmpty { "cover" }
}

/** A Namco System 246/256 game's ID, which is its serial (Arcade's, kept here so a cover lookup never
 *  touches Arcade and its Compose state). */
private val ARCADE_GAME_ID = Regex("NM\\d{5}")

/** The cover URL of a Namco System 246/256 game (its NM game ID) in ARMSX2's arcade covers, in the
 *  chosen style (flat, or as a case like the PS2 ones). Null for any other serial. Friends' Discord rows
 *  use it too, so an arcade game looks the same there. */
internal fun arcadeCoverUrl(serial: String, use3d: Boolean = CoverArtStyle.use3d.value): String? = when {
    !ARCADE_GAME_ID.matches(serial) -> null
    use3d -> "$ARCADE_COVERS/3d/$serial.png"
    else -> "$ARCADE_COVERS/$serial.jpg"
}

/** ARMSX2's arcade covers on the arcade server: <game ID>.jpg flat, 3d/<game ID>.png as a case. */
private const val ARCADE_COVERS = "https://arcade.ps2ktxpak.net/arcade-covers"

/** Map a PS1/PS2 serial prefix to a region label. */
// GameDB region cache (serial -> mapped label, or "" = looked up & not in DB / no JNI).
// One native lookup per serial, then memoized so the cover/flag render path stays cheap
// during scroll. The GameDatabase is loaded by the time the library shows (the compat
// stars use it too), so this resolves for listed games.
private val gameDbRegionCache = java.util.concurrent.ConcurrentHashMap<String, String>()

/** The mapped region label from PCSX2's GameDB (India / China / Korea / Hong Kong / …),
 *  or null when the serial isn't in the database — the caller then falls back to the
 *  serial-prefix heuristic. Matches PCSX2, which a serial PREFIX can't (SCES = both
 *  Europe AND India, etc.). */
fun gameDbRegion(serial: String): String? {
    val cached = gameDbRegionCache.getOrPut(serial) {
        val raw = runCatching { kr.co.iefriends.pcsx2.NativeApp.getRegionForSerial(serial) }
            .getOrNull().orEmpty()
        mapGameDbRegion(raw) ?: ""
    }
    return cached.takeIf { it.isNotEmpty() }
}

/** Map a PCSX2 GameDB region string ("NTSC-U", "PAL-E", "PAL-IN", "NTSC-C", "NTSC-HK", …)
 *  to our display label. */
private fun mapGameDbRegion(raw: String): String? {
    val u = raw.trim().uppercase()
    if (u.isEmpty()) return null
    return when {
        u == "PAL-IN" || u.contains("INDIA") -> "India"
        u.startsWith("NTSC-U") -> "USA"
        u.startsWith("NTSC-J") -> "Japan"
        u.startsWith("NTSC-K") -> "Korea"
        u.startsWith("NTSC-HK") -> "Hong Kong"
        u.startsWith("NTSC-C") -> "China"          // NTSC-C, NTSC-C-E, NTSC-C-J
        u.startsWith("NTSC-A") || u == "NTSC" -> "Asia"
        u.startsWith("PAL") -> "Europe"            // PAL, PAL-E, PAL-A, … (PAL-IN handled above)
        else -> null
    }
}

fun regionForSerial(serial: String): String? = when (serial.take(4).uppercase()) {
    "SLUS", "SCUS", "PBPX", "LSP0" -> "USA"
    "SLES", "SCES", "SLED", "SCED", "SLPN" -> "Europe"
    "SLPS", "SLPM", "SCPS", "SCAJ", "ALCH", "PAPX", "ROSE", "TCPS", "KOEI", "PCPX", "CPCS" -> "Japan"
    "SLKA", "SCKA" -> "Korea"
    "SLAJ" -> "Asia"
    else -> null
}

/** Map a region label to a flag emoji. Asia falls back to a globe. */
fun regionFlagFor(region: String): String? = when (region) {
    "USA" -> "🇺🇸"
    "Europe" -> "🇪🇺"
    "Japan" -> "🇯🇵"
    "Korea" -> "🇰🇷"
    "India" -> "🇮🇳"
    "China" -> "🇨🇳"
    "Hong Kong" -> "🇭🇰"
    "Asia" -> "🌏"
    else -> null
}

/**
 * Best-effort serial extractor. Recognized dump conventions:
 *   "Game (USA) [SLUS-20312].iso"      → SLUS-20312
 *   "Game (USA) [SLUS_203.12].iso"     → SLUS-20312
 *   "SCUS_972.28 - Game.iso"           → SCUS-97228
 *   "slus_203.12.iso"                  → SLUS-20312
 *
 * The pattern matches 4 letters + optional separator + 3 digits + optional
 * dot + 2 digits, normalized to "AAAA-NNNNN" upper-case.
 */
object FilenameParser {
    private val serialRegex = Regex("""([A-Za-z]{4})[\s_-]?(\d{3})\.?(\d{2})""")
    private val tagsRegex = Regex("""[\[(].*?[\])]""")
    // Disc-version token (e.g. "v3.00", "v 1.0"). The 'v' prefix is required so
    // release years ("(2004)") and unrelated x.y numbers aren't mistaken for it.
    private val versionRegex = Regex("""(?i)\bv\.?\s?(\d{1,2}(?:\.\d{1,2}){1,2})\b""")

    /** A disc-version token like "v3.00" parsed from a filename, or null. Lets
     *  two copies of the same game (same serial, different disc revision) be told
     *  apart when the dump filename carries the version. */
    fun versionTokenOf(filename: String): String? =
        versionRegex.find(filename)?.let { "v" + it.groupValues[1] }
    private val whitespaceRegex = Regex("""\s+""")
    private val nonWordRegex = Regex("""[^a-z0-9]+""")

    private data class FilenameAlias(val title: String, val serial: String)

    private fun aliasFor(filenameWithoutExt: String): FilenameAlias? {
        val normalized = filenameWithoutExt
            .lowercase()
            .replace(nonWordRegex, " ")
            .trim()

        // Some PAL DMC2 CHDs are named by disc character rather than serial,
        // and their raw-CD layout can be awkward to probe. Keep this narrow so
        // broader filename-only games still rely on explicit serial tokens.
        if (!normalized.contains("devil may cry 2"))
            return null

        return when {
            normalized.contains("dante") ->
                FilenameAlias("Devil May Cry 2 [Dante Disc]", "SLES-82011")
            normalized.contains("lucia") ->
                FilenameAlias("Devil May Cry 2 [Lucia Disc]", "SLES-82012")
            else -> null
        }
    }

    fun parse(filename: String): Pair<String, String?> {
        val withoutExt = filename.substringBeforeLast('.')
        val match = serialRegex.find(withoutExt)
        val serial = match?.let {
            "${it.groupValues[1].uppercase()}-${it.groupValues[2]}${it.groupValues[3]}"
        }
        if (serial == null) {
            aliasFor(withoutExt)?.let { return it.title to it.serial }
        }
        // Strip the matched serial token + any [region] / (lang) tags so the
        // displayed title is the game name rather than the full filename.
        var title = withoutExt
        if (match != null) title = title.replace(match.value, "")
        title = title.replace(tagsRegex, "")
            .replace(whitespaceRegex, " ")
            .trim(' ', '-', '_', '.')
        if (title.isEmpty()) title = withoutExt
        return title to serial
    }
}
