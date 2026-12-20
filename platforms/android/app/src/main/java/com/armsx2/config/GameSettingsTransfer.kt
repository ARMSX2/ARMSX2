package com.armsx2.config

import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.InputStream
import java.util.zip.ZipInputStream
import org.json.JSONArray
import org.json.JSONObject

/**
 * Every game's own settings in one file, to carry them into another install: a stable build into a
 * nightly, or one nightly into the next.
 *
 * A game's settings are its sparse set of overrides ([ConfigStore]), by JSON key. A later build only
 * adds keys, so an older build's set loads as it is, and a setting the set does not name keeps
 * following global. [checkGame] stops what would still go wrong, before anything is stored:
 *  - a key this build does not have (a setting removed or renamed since) is left out, and listed;
 *  - a value of the wrong type is left out, and listed. [Settings.merge] reads with strict getters,
 *    and one value it cannot read stops the game's settings loading at every launch.
 * A number outside its setting's range needs nothing here: it is clamped where it is read, as in a
 * set an app update leaves in place.
 *
 * Read are this file ([FORMAT]), the data folder's `armsx2-settings.json` (which builds older than
 * this file keep too), a backup zip for its copy of that file, and one game's set as a game's Info
 * page exports it.
 */
object GameSettingsTransfer {
    const val FORMAT = "armsx2-game-settings"
    const val FORMAT_VERSION = 1

    /** Larger than any settings file, and small enough to hold whole. */
    private const val MAX_TEXT_BYTES = 8 shl 20

    /** The description a backup zip ([com.armsx2.BackupManager]) carries of itself. */
    private const val BACKUP_MANIFEST = "armsx2-backup.json"

    /** How many names a prompt lists before it only counts the rest. */
    private const val LIST_MAX = 6

    /** A name [Settings.merge] still reads, by the name that replaced it. */
    private val LEGACY_KEYS = mapOf("hwAat" to "hwAccurateAlphaTest")

    /** What each key holds, as this build's defaults hold it. */
    private val types: Map<String, Any> by lazy {
        val defaults = Settings().toJson()
        buildMap { for (key in defaults.keys()) put(key, defaults.get(key)) }
    }

    /** Who wrote a file, as far as it says. */
    class Source(val version: String?, val code: Int? = null, val channel: String? = null) {
        /** How a prompt names it, such as "ARMSX2 3.0.3 nightly (1880)". Null when the file does not say. */
        val label: String?
            get() {
                val v = version?.takeIf { it.isNotBlank() } ?: return null
                return buildString {
                    append("ARMSX2 ").append(v)
                    channel?.takeIf { it.isNotBlank() && !v.contains(it, ignoreCase = true) }?.let { append(' ').append(it) }
                    code?.let { append(" (").append(it).append(')') }
                }
            }
    }

    /** A game's set as a file holds it. [key] is null in one game's set, which names no game. */
    class FileGame(val key: String?, val title: String?, val settings: JSONObject)

    class Contents(val source: Source?, val games: List<FileGame>, val global: JSONObject?)

    // ---- writing

    /** The file: [games] by key, [titles] naming them for whoever opens it, and [global] when given. */
    fun export(games: Map<String, JSONObject>, titles: Map<String, String>, global: JSONObject?, source: Source): JSONObject =
        JSONObject().apply {
            put("format", FORMAT)
            put("formatVersion", FORMAT_VERSION)
            put("app", JSONObject().apply {
                source.version?.let { put("version", it) }
                source.code?.let { put("versionCode", it) }
                source.channel?.let { put("channel", it) }
            })
            put("games", JSONObject().apply {
                for (key in games.keys.sorted()) {
                    put(key, JSONObject().apply {
                        titles[key]?.let { put("title", it) }
                        put("settings", SettingsScope.Game.filterStored(games.getValue(key)))
                    })
                }
            })
            if (global != null) put("global", SettingsScope.Global.filterStored(global))
        }

    // ---- reading

    /** [input] as [Contents]: any settings file above, or a backup zip. Null when it is neither. */
    fun read(input: InputStream): Contents? {
        val stream = BufferedInputStream(input)
        stream.mark(4)
        val head = ByteArray(4)
        var got = 0
        while (got < head.size) {
            val n = stream.read(head, got, head.size - got)
            if (n < 0) break
            got += n
        }
        stream.reset()
        val zip = got == 4 && head[0] == 'P'.code.toByte() && head[1] == 'K'.code.toByte() &&
            head[2] == 3.toByte() && head[3] == 4.toByte()
        return if (zip) readBackup(stream) else readText(stream)?.let { parse(it) }
    }

    /** A backup zip's copy of the data folder's settings, credited to the build its description names. */
    private fun readBackup(input: InputStream): Contents? {
        var settings: String? = null
        var source: Source? = null
        ZipInputStream(input).use { zip ->
            while (settings == null || source == null) {
                val entry = zip.nextEntry ?: break
                when (entry.name.substringAfterLast('/')) {
                    ConfigStore.BACKUP_FILENAME -> settings = readText(zip)
                    BACKUP_MANIFEST -> source = readText(zip)
                        ?.let { runCatching { JSONObject(it) }.getOrNull() }
                        ?.let { Source(it.optString("versionName").takeIf(String::isNotBlank)) }
                }
            }
        }
        return settings?.let { parse(it, source) }
    }

    /** All of [input] as UTF-8, or null past [MAX_TEXT_BYTES]. */
    private fun readText(input: InputStream): String? {
        val out = ByteArrayOutputStream()
        val buffer = ByteArray(64 * 1024)
        while (true) {
            val n = input.read(buffer)
            if (n < 0) break
            out.write(buffer, 0, n)
            if (out.size() > MAX_TEXT_BYTES) return null
        }
        return String(out.toByteArray(), Charsets.UTF_8)
    }

    /** [text] as [Contents], or null when it is not a JSON object. A byte order mark, which some
     *  editors save, is not JSON, so it is dropped first. */
    fun parse(text: String, source: Source? = null): Contents? {
        val root = runCatching { JSONObject(text.removePrefix("\uFEFF")) }.getOrNull() ?: return null
        if (root.optString("format") == FORMAT) {
            val app = root.optJSONObject("app")
            val from = app?.let {
                Source(
                    it.optString("version").takeIf(String::isNotBlank),
                    it.optInt("versionCode", 0).takeIf { code -> code > 0 },
                    it.optString("channel").takeIf(String::isNotBlank),
                )
            }
            val games = games(root.optJSONObject("games")) { key, entry ->
                (entry as? JSONObject)?.let { e ->
                    e.optJSONObject("settings")?.let { FileGame(key, e.optString("title").takeIf(String::isNotBlank), it) }
                }
            }
            return Contents(from ?: source, games, root.optJSONObject("global"))
        }
        // The data folder's armsx2-settings.json: the global settings, and each game's set by key.
        if (root.has("games") || root.has("global")) {
            val games = games(root.optJSONObject("games")) { key, entry -> (entry as? JSONObject)?.let { FileGame(key, null, it) } }
            return Contents(source, games, root.optJSONObject("global"))
        }
        // One game's set, as its Info page exports it.
        return Contents(source, listOf(FileGame(null, null, root)), null)
    }

    private fun games(games: JSONObject?, read: (String, Any?) -> FileGame?): List<FileGame> {
        if (games == null) return emptyList()
        val out = ArrayList<FileGame>()
        for (key in games.keys()) if (key.isNotBlank()) read(key, games.opt(key))?.let { out.add(it) }
        return out
    }

    // ---- checking

    /** Why a setting was left out. */
    enum class Skip { NOT_IN_THIS_VERSION, UNREADABLE }

    /** A set as this build stores it, and what was left out of it, by the key the file used. */
    class Checked(val settings: JSONObject, val skipped: Map<String, Skip>)

    /** [settings] as one game's set this build loads. */
    fun checkGame(settings: JSONObject): Checked = check(settings, perGame = true)

    /** [settings] as global settings, to lay over the ones in use. */
    fun checkGlobal(settings: JSONObject): Checked = check(settings, perGame = false)

    private fun check(stored: JSONObject, perGame: Boolean): Checked {
        val input = withPanelSync(stored)
        val out = JSONObject()
        val skipped = LinkedHashMap<String, Skip>()
        for (key in input.keys()) {
            val value = input.opt(key)
            if (perGame && key == GameDbOverrides.OFF_KEY) {
                // Game database entries switched off for the game, by name. A name this build's
                // database does not have matches nothing, so the names go across as they are.
                val list = value as? JSONArray
                if (list == null) {
                    skipped[key] = Skip.UNREADABLE
                    continue
                }
                val names = JSONArray()
                for (i in 0 until list.length()) (list.opt(i) as? String)?.takeIf(String::isNotEmpty)?.let { names.put(it) }
                if (names.length() > 0) out.put(key, names)
                continue
            }
            // No game has its own (merge takes global's), so there is nothing to carry.
            if (perGame && key in Settings.PROCESS_WIDE_KEYS) continue
            if (!perGame && key == "dynamicPacing") continue
            val name = LEGACY_KEYS[key] ?: key
            // As in Settings.merge, the current name wins over the old one.
            if (name != key && input.has(name)) continue
            val like = types[name]
            if (like == null) {
                skipped[key] = Skip.NOT_IN_THIS_VERSION
                continue
            }
            val read = readAs(value, like)
            if (read == null) skipped[key] = Skip.UNREADABLE else out.put(name, read)
        }
        if (perGame) dropWhatMergeCannotRead(out, skipped)
        return Checked(out, skipped)
    }

    /** [value] as the type [like] has, or null when it is not one. A whole-number setting takes only a
     *  whole number: merge's getInt would cut 1.5 to 1 without a word. */
    private fun readAs(value: Any?, like: Any): Any? = when (like) {
        is Boolean -> value as? Boolean
        is Int -> (value as? Number)?.let(::wholeInt)
        is Number -> (value as? Number)?.toDouble()?.takeIf { it.isFinite() }
        is String -> value as? String
        is JSONArray -> value as? JSONArray
        is JSONObject -> value as? JSONObject
        else -> null
    }

    private fun wholeInt(n: Number): Int? = when (n) {
        is Int, is Short, is Byte -> n.toInt()
        is Long -> if (n >= Int.MIN_VALUE && n <= Int.MAX_VALUE) n.toInt() else null
        else -> n.toDouble().takeIf { it.isFinite() && it == Math.floor(it) && it >= Int.MIN_VALUE && it <= Int.MAX_VALUE }?.toInt()
    }

    /** A set merge cannot load breaks the game's every launch, so it is tried as merge reads it, and
     *  when it fails each key is tried on its own. */
    private fun dropWhatMergeCannotRead(set: JSONObject, skipped: MutableMap<String, Skip>) {
        if (runCatching { Settings.merge(Settings(), set) }.isSuccess) return
        for (key in set.keys().asSequence().toList()) {
            val one = JSONObject().put(key, set.get(key))
            if (runCatching { Settings.merge(Settings(), one) }.isFailure) {
                set.remove(key)
                skipped[key] = Skip.UNREADABLE
            }
        }
    }

    // ---- planning

    /** A set an import would store: one game's, or the global settings ([key] null). */
    class Entry(
        val key: String?,
        val title: String,
        val checked: Checked,
        /** Whether the set is stored. A game is left as it is when nothing in its set could be read. */
        val applies: Boolean,
        /** The BIOS the set picks, left out because this install does not have it: a game booting
         *  with a BIOS that is not there does not boot at all. */
        val missingBios: String?,
        /** The GPU driver the set picks, kept although this install does not have it: until it is
         *  installed the global pick runs, and installing it puts the set's pick in force. */
        val missingDriver: String?,
    )

    class Plan(val source: Source?, val games: List<Entry>, val global: Entry?) {
        /** The games whose sets are stored. */
        val applied: List<Entry> get() = games.filter { it.applies }

        /** How many settings the stored game sets hold. */
        val settings: Int get() = applied.sumOf { it.checked.settings.length() }
    }

    /**
     * What importing [contents] would store. A game whose set comes out empty is left as it is here,
     * so a file cannot clear a game's settings by holding none this build can read; the one exception
     * is a game's own import of a file whose set is empty to begin with.
     *
     * [only]: the game an Info page imports for. It takes the file's set for that key, else the file's
     * only set, which is how a set moves between two copies of a game.
     */
    fun plan(
        contents: Contents,
        biosInstalled: (String) -> Boolean,
        driverInstalled: (String) -> Boolean,
        titleOf: (String) -> String?,
        only: String? = null,
    ): Plan {
        fun entry(key: String?, title: String, file: JSONObject, checked: Checked): Entry {
            val bios = checked.settings.optString("biosFilename").takeIf { it.isNotBlank() && !biosInstalled(it) }
            if (bios != null) checked.settings.remove("biosFilename")
            val driver = checked.settings.optString("customDriverId").takeIf { it.isNotBlank() && !driverInstalled(it) }
            val applies = checked.settings.length() > 0 || (only != null && file.length() == 0)
            return Entry(key, title, checked, applies, bios, driver)
        }
        val picked = if (only == null) {
            contents.games.filter { it.key != null }
        } else {
            listOfNotNull(contents.games.firstOrNull { it.key == only } ?: contents.games.singleOrNull())
        }
        val games = picked.map { g ->
            val key = only ?: g.key!!
            entry(key, titleOf(key) ?: g.title ?: key, g.settings, checkGame(g.settings))
        }
        // Global settings with nothing this build can read have nothing to store.
        val global = contents.global?.takeIf { only == null }?.let { entry(null, "", it, checkGlobal(it)) }?.takeIf { it.applies }
        return Plan(contents.source, games, global)
    }

    /**
     * The import prompt for [plan]: where the file is from, what it stores, and what it leaves out or
     * cannot bring along. [text] gives a string by key (I18n.get). [single]: a game's own import.
     */
    fun describe(plan: Plan, text: (String) -> String, single: Boolean = false): String {
        val parts = ArrayList<String>()
        parts += buildList {
            plan.source?.label?.let { add(text("app.gameSettings.from").replace("%s", it)) }
            if (!single) add(text("app.gameSettings.games").replace("%d", plan.applied.size.toString()))
            add(text("app.gameSettings.settings").replace("%d", plan.settings.toString()))
        }.joinToString("\n")
        val all = plan.games + listOfNotNull(plan.global)
        fun leftOut(reason: Skip, heading: String) {
            val keys = all.flatMap { e -> e.checked.skipped.filterValues { it == reason }.keys }.distinct().sorted()
            if (keys.isNotEmpty()) parts += text(heading) + "\n" + listed(keys, ", ")
        }
        leftOut(Skip.NOT_IN_THIS_VERSION, "app.gameSettings.unknown")
        leftOut(Skip.UNREADABLE, "app.gameSettings.unreadable")
        fun name(e: Entry) = if (e.key == null) text("scope.global") else e.title
        all.filter { it.missingBios != null }.takeIf { it.isNotEmpty() }?.let { list ->
            parts += text("app.gameSettings.bios") + "\n" + listed(list.map { "${name(it)} (${it.missingBios})" }, "\n")
        }
        all.filter { it.missingDriver != null }.takeIf { it.isNotEmpty() }?.let { list ->
            parts += text("app.gameSettings.driver") + "\n" + listed(list.map { "${name(it)} (${it.missingDriver})" }, "\n")
        }
        if (plan.applied.isNotEmpty()) parts += text(if (single) "info.importSettings.note" else "app.gameSettings.replaceNote")
        if (plan.global != null) parts += text("app.gameSettings.globalNote")
        return parts.joinToString("\n\n")
    }

    /** At most [LIST_MAX] of [items], then how many more. */
    private fun listed(items: List<String>, separator: String): String =
        if (items.size <= LIST_MAX) items.joinToString(separator)
        else items.take(LIST_MAX).joinToString(separator) + separator + "+" + (items.size - LIST_MAX)
}
