// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.linux

import android.content.SharedPreferences
import android.net.Uri
import com.armsx2.config.ConfigStore
import com.armsx2.config.Settings
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.home.HomeSort
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/**
 * Between the app's settings and the files the core and other programs use.
 *
 * PCSX2.ini is the master: at start the app's global settings are built from it. The app stores its settings as one
 * object, so when that object changes, what it would write is worked out again and compared with what it would have
 * written before; only the keys that differ go to the file. Nothing else the app pushes at the core reaches the file.
 *
 * The files in gamesettings are read the same way into the app's per-game settings, and written only when the player
 * changes that game's settings.
 */
object SettingsSync : SharedPreferences.OnSharedPreferenceChangeListener, Settings.Companion.GameFiles {
    private const val GLOBAL = "config.global"
    private const val GAME = "config.game."
    private const val SORT = "library.sort.mode"
    private const val REVERSE = "library.sort.reverse"
    private val orders = listOf(HomeSort.Type, HomeSort.Serial, HomeSort.Title, HomeSort.FileTitle,
        HomeSort.CRC, HomeSort.TimePlayed, HomeSort.RecentlyPlayed, HomeSort.Size)
    private lateinit var root: File
    private lateinit var folders: Map<String, String>
    /** What the stored global settings write: "section/key" to type and value. */
    private var written: Map<String, Pair<String, String>> = emptyMap()
    private var importing = false

    /** Called by NativeApp.setSetting and commitSettings: see native-app.txt. */
    @JvmStatic fun ignored() {}

    /** The folder [Folders] names for [key], as the core resolves it. */
    private fun folder(key: String, default: String): File = File(folders[key]?.takeIf { it.isNotBlank() } ?: default).let { if (it.isAbsolute) it else File(root, it.path) }

    private val FOLDER_KEYS = mapOf(
        "bios" to "Bios", "snaps" to "Snapshots", "sstates" to "Savestates", "memcards" to "MemoryCards", "cheats" to "Cheats",
        "covers" to "Covers", "inputprofiles" to "InputProfiles", "cache" to "Cache",
        "patches" to "Patches", "textures" to "Textures", "gamesettings" to "GameSettings",
    )

    /** Resolve folders before the font manager and cover loader open their caches. */
    fun readBase(dataRoot: File): Map<String, List<String>> {
        root = dataRoot
        val flat = HostBridge.getBaseSettings() ?: emptyArray()
        val lists = LinkedHashMap<String, ArrayList<String>>()
        for (i in 0 until flat.size / 3) lists.getOrPut(flat[i * 3] + "/" + flat[i * 3 + 1]) { ArrayList() } += flat[i * 3 + 2]
        folders = lists.filterKeys { it.startsWith("Folders/") }
            .mapKeys { it.key.removePrefix("Folders/") }.mapValues { it.value.last() }
        return lists
    }

    val uiCache: File get() = File(folder("Cache", "cache"), "ui")

    /** Builds the app's settings from the core's. Before any screen or store reads a preference. */
    fun load(prefs: SharedPreferences, lists: Map<String, List<String>>) {
        val ini = lists.mapValues { it.value.last() }

        // The app's one-time corrections of old Android settings have nothing to correct here, and would change the player's.
        val stored = prefs.getString(GLOBAL, null)?.let { runCatching { Settings.fromJson(JSONObject(it)) }.getOrNull() }
        val global = (stored ?: Settings()).readFromIni(ini)
        val recursive = lists["GameList/RecursivePaths"].orEmpty().map(::link)
        val flatDirs = lists["GameList/Paths"].orEmpty().map(::link)
        val bios = folder("Bios", "bios")
        val biosFile = ini["Filenames/BIOS"]?.takeIf { it.isNotBlank() }?.let { File(bios, it) }?.takeIf { it.isFile } ?: firstBios(bios)
        MainActivityRuntime.folderOnLinux = { folder(FOLDER_KEYS[it] ?: it, it) }
        val edit = prefs.edit()
        val order = ini["UI/FullscreenUIGameSort"]?.toIntOrNull()?.let(orders::getOrNull)
        if (order != null || prefs.getString(SORT, null) != HomeSort.Compatibility.name)
            edit.putString(SORT, (order ?: HomeSort.Type).name)
        edit.putBoolean(REVERSE, ini["UI/FullscreenUIGameSortReverse"]?.lowercase() in listOf("1", "true", "yes", "on"))
        for (k in DONE_MIGRATIONS) edit.putBoolean("config.migrated.$k", true)
        edit.putString(GLOBAL, global.toGlobalJson().toString())
            .putString("romsDirs", JSONArray((recursive + flatDirs).distinct()).toString())
            .putStringSet("romsDirsWithoutSubfolders", (flatDirs - recursive.toSet()).toMutableSet())
            .putString("bios", biosFile?.path)
        // What the app keeps of the USB ports, which its settings write back into the file.
        for (port in 0..1) edit.putString("usb.port$port.type", ini["USB${port + 1}/Type"] ?: "None")
        // Setup asks for a BIOS and a games folder. With both there, there is nothing to ask.
        if (biosFile != null && (recursive.isNotEmpty() || flatDirs.isNotEmpty())) edit.putBoolean("setupComplete", true)
        edit.apply()
        written = emitted(global)
        Settings.gameFiles = this
        importGames(prefs, global)
        prefs.registerOnSharedPreferenceChangeListener(this)
    }

    /** A folder as the app's lists hold it: a file link. */
    private fun link(path: String) = Uri.fromFile(File(path)).toString()

    /** What the core would take with no file chosen: the first image in the folder it accepts. */
    private fun firstBios(dir: File): File? = dir.listFiles().orEmpty().filter { it.isFile && it.length() in 4L * 1024 * 1024..8L * 1024 * 1024 }.sortedBy { it.name.lowercase() }
        .firstOrNull { f ->
            runCatching {
                val fd = android.os.ParcelFileDescriptor.open(f, android.os.ParcelFileDescriptor.MODE_READ_ONLY).detachFd()
                kr.co.iefriends.pcsx2.NativeApp.getBiosInfoFromFd(fd) != null
            }.getOrDefault(false)
        }

    /** Everything [s] writes, without writing any of it. */
    private fun emitted(s: Settings): Map<String, Pair<String, String>> {
        val out = LinkedHashMap<String, Pair<String, String>>()
        val outer = Settings.emitSink
        Settings.emitSink = { section, key, type, value -> out["$section/$key"] = type to value }
        try { s.applyTo() } finally { Settings.emitSink = outer }
        return out
    }

    private fun write(id: String, type: String, value: String?) = HostBridge.setBaseSetting(id.substringBeforeLast('/'), id.substringAfterLast('/'), type, value)

    override fun onSharedPreferenceChanged(prefs: SharedPreferences, key: String?) {
        if (key == null) return
        synchronized(this) {
            when {
                importing -> return
                key == GLOBAL -> globalChanged()
                key == SORT -> {
                    val index = orders.indexOfFirst { it.name == prefs.getString(SORT, null) }
                    write("UI/FullscreenUIGameSort", "int", index.takeIf { it >= 0 }?.toString())
                    HostBridge.commitBaseSettings()
                }
                key == REVERSE -> {
                    write("UI/FullscreenUIGameSortReverse", "bool", prefs.getBoolean(REVERSE, false).toString())
                    HostBridge.commitBaseSettings()
                }
                key == "romsDirs" || key == "romsDirsWithoutSubfolders" -> gameFoldersChanged()
                key == "bios" -> biosChanged(prefs.getString("bios", null))
                key.startsWith(GAME) -> gameChanged(key.removePrefix(GAME))
            }
        }
    }

    private fun globalChanged() {
        val now = emitted(ConfigStore.loadGlobal())
        val changed = now.filter { (id, v) -> written[id] != v }
        val gone = written.keys - now.keys
        written = now
        if (changed.isEmpty() && gone.isEmpty()) return
        for ((id, v) in changed) write(id, v.first, v.second)
        for (id in gone) write(id, "string", null)
        HostBridge.commitBaseSettings()
    }

    private fun gameFoldersChanged() {
        val prefs = MainActivityRuntime.prefs
        val all = runCatching { JSONArray(prefs.getString("romsDirs", "[]")).let { a -> List(a.length()) { a.getString(it) } } }.getOrDefault(emptyList())
        val top = prefs.getStringSet("romsDirsWithoutSubfolders", null).orEmpty()
        fun paths(l: List<String>) = l.mapNotNull { MainActivityRuntime.resolveTreeUriToPosix(it) }.joinToString("\n").ifEmpty { null }
        write("GameList/RecursivePaths", "list", paths(all.filter { it !in top }))
        write("GameList/Paths", "list", paths(all.filter { it in top }))
        HostBridge.commitBaseSettings()
    }

    private fun biosChanged(path: String?) {
        val file = File(path ?: return)
        write("Filenames/BIOS", "string", file.name)
        if (file.parentFile != folder("Bios", "bios")) {
            write("Folders/Bios", "string", file.parent)
            folders = folders + ("Bios" to file.parent)
        }
        HostBridge.commitBaseSettings()
    }

    // ---- Per-game files ----

    /** <serial>_<CRC>.ini. A game has one unless the player has two versions of it. */
    private fun gameFile(serial: String): File? = folder("GameSettings", "gamesettings").listFiles { _, n -> n.endsWith(".ini", true) && n.substringBeforeLast('_').equals(serial, true) }
        ?.minByOrNull { it.name }

    override fun exists(serial: String): Boolean = gameFile(serial) != null

    // A copied deviation stays explicit when the next edit touches another setting.
    // Limit this to keys already present so editing one field cannot claim a whole group.
    override fun pinnedKeys(serial: String): Set<String> {
        val overrides = ConfigStore.loadOverrides(serial) ?: return emptySet()
        val file = gameFile(serial) ?: return emptySet()
        val defaults = Settings()
        val stock = defaults.emittedKeys()
        val explicit = Settings.merge(defaults, overrides).emittedKeys()
        return ConfigStore.parseIni(file.readText()).keys.filterTo(HashSet()) { explicit[it] != stock[it] }
    }

    override fun foreignKeys(serial: String?, known: Set<String>): Map<String, String> {
        val file = gameFile(serial ?: return emptyMap()) ?: return emptyMap()
        // The writer clears only these sections; keys in others stay by themselves.
        return ConfigStore.parseIni(file.readText()).filterKeys { id -> id !in known && OWNED.any { id.startsWith("$it/") && !id.startsWith("$it/Hosts/Host") } }
    }

    @Synchronized
    fun copyGameSettings(serial: String, crc: String): Boolean {
        if (!ConfigStore.canExport(serial)) return false
        return Settings.holdingGameIni {
            val entries = HostBridge.copyGameSettings(serial, crc) ?: return@holdingGameIni false
            val layer = buildMap {
                for (i in entries.indices step 2) put(entries[i], entries[i + 1])
            }
            // The native layer is sparse. Keep its explicit choices pinned even when
            // they currently equal global, without sending a second write to disk.
            val defaults = Settings()
            val overrides = Settings.diff(defaults, defaults.readFromIni(layer))
            importing = true
            try { ConfigStore.saveOverrides(serial, overrides) } finally { importing = false }
        }
    }

    private fun gameChanged(serial: String) {
        // With no file yet, the launch stages one: only the core knows the number in its name.
        if (gameFile(serial) == null) return
        runCatching { ConfigStore.resolveForGame(serial).writeGameSettingsIni(ConfigStore.loadGlobal(), serial) }
            .onFailure { android.util.Log.e("SettingsSync", "cannot write the settings of $serial", it) }
    }

    /** Takes over what the files say wherever it is not what the app has. */
    private fun importGames(prefs: SharedPreferences, global: Settings) {
        val base = written.mapValues { it.value.second }
        val changed = LinkedHashMap<String, String?>()
        for (f in folder("GameSettings", "gamesettings").listFiles { _, n -> n.endsWith(".ini", true) && '_' in n }.orEmpty().sortedByDescending { it.name }) runCatching {
            val serial = f.name.substringBeforeLast('_')
            val mine = prefs.getString(GAME + serial, null)?.let { JSONObject(it) }
            val old = if (mine == null) global else Settings.merge(global, mine)
            val now = old.readFromIni(base + ConfigStore.parseIni(f.readText()))
            if (now != old) changed[GAME + serial] = Settings.diff(global, now).takeIf { it.length() > 0 }?.toString()
        }.onFailure { android.util.Log.w("SettingsSync", "cannot read ${f.name}", it) }
        if (changed.isEmpty()) return
        val e = prefs.edit()
        for ((k, v) in changed) e.putString(k, v)
        e.apply()
    }

    private val OWNED = listOf("EmuCore", "Framerate", "MemoryCards", "DEV9", "SPU2", "USB1", "Achievements")
    private val DONE_MIGRATIONS = listOf(
        "achievementsToSettings", "blendBasic", "rendererUpscale", "orientationDriver", "outputScale", "osdDefaultOff", "osdScale65",
        "folderReconcile", "lowLatencyDefault", "lowLatencyOff", "iopThreadLag",
    )
}
