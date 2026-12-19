package com.armsx2

import android.content.Context
import android.net.Uri
import com.armsx2.config.ConfigStore
import com.armsx2.config.GameSettingsTransfer
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.data.library.GameLibraryRepository
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay
import java.io.File
import java.io.OutputStream

/**
 * [GameSettingsTransfer] on this install: the library names the games, the BIOS folder and the
 * installed drivers say what a set's picks can find here, and [ConfigStore] stores the import.
 */
object GameSettingsFiles {
    /** Why a file gives nothing to import, as the string that says so. */
    enum class Problem(val messageKey: String) {
        NOTHING("app.gameSettings.empty"),
        ONE_GAME("app.gameSettings.single"),
        NO_MATCH("info.importSettings.noMatch"),
    }

    class Reading(val plan: GameSettingsTransfer.Plan?, val problem: Problem?)

    fun suggestedName(): String = "ARMSX2-game-settings-${BuildConfig.VERSION_NAME}.json"

    /** How many games have settings of their own. */
    fun gamesWithSettings(): Int = ConfigStore.allOverrides().count { it.value.length() > 0 }

    /** Blocking. Writes every game's own settings, and the global settings when [withGlobal], to
     *  [out]. Returns how many games it wrote. */
    fun export(context: Context, out: OutputStream, withGlobal: Boolean, only: String? = null): Int {
        val games = if (only == null) ConfigStore.allOverrides().filterValues { it.length() > 0 }
            else mapOf(only to (ConfigStore.loadOverrides(only) ?: org.json.JSONObject()))
        val source = GameSettingsTransfer.Source(BuildConfig.VERSION_NAME, BuildConfig.VERSION_CODE, BuildConfig.CHANNEL)
        val global = if (withGlobal) ConfigStore.loadGlobal().toGlobalJson() else null
        val file = GameSettingsTransfer.export(games, libraryTitles(context), global, source)
        out.write(file.toString(1).toByteArray(Charsets.UTF_8))
        out.flush()
        return games.size
    }

    /** Blocking. Reads [uri] and works out what importing it would store. [only]: the game an Info
     *  page imports for. */
    fun read(context: Context, uri: Uri, only: String? = null): Reading {
        val contents = context.contentResolver.openInputStream(uri)?.use { GameSettingsTransfer.read(it) }
            ?: return Reading(null, Problem.NOTHING)
        if (only == null && contents.games.none { it.key != null } && contents.global == null)
            return Reading(null, if (contents.games.isEmpty()) Problem.NOTHING else Problem.ONE_GAME)
        val biosDir = MainActivityRuntime.internalBiosDir(context)
        val drivers = runCatching { CustomDriver.listInstalled(context).map { it.id }.toSet() }.getOrDefault(emptySet())
        val titles = libraryTitles(context)
        val plan = GameSettingsTransfer.plan(contents, { File(biosDir, it).isFile }, { it in drivers }, { titles[it] }, only)
        if (only != null && plan.games.isEmpty()) return Reading(null, Problem.NO_MATCH)
        if (plan.games.isEmpty() && plan.global == null) return Reading(null, Problem.NOTHING)
        return Reading(plan, null)
    }

    /** Blocking. Stores [plan]'s game sets, and its global settings laid over the ones in use when
     *  [withGlobal]. A setting the file does not have keeps its value here. */
    fun apply(plan: GameSettingsTransfer.Plan, withGlobal: Boolean) {
        val stopped = MainActivityRuntime.eState.value == EmuState.STOPPED
        if (stopped && !MainActivityRuntime.beginDataRootChange())
            error(com.armsx2.i18n.I18n.get("library.stopGameFirst"))
        try {
            val games = plan.applied.mapNotNull { e -> e.key?.let { it to e.checked.settings } }.toMap()
            val global = plan.global?.takeIf { withGlobal }?.let { g ->
                val current = ConfigStore.loadGlobal().toJson()
                for (key in g.checked.settings.keys()) current.put(key, g.checked.settings.get(key))
                Settings.fromJson(current)
            }
            ConfigStore.importSettings(games, global)
            // Rewrite imported titles' existing CRC-keyed files even when a game's override set
            // becomes empty. Otherwise startup skips its empty set and the old native INI survives.
            // Do not reload the running VM: imports are stored for the next boot.
            if (MainActivityRuntime.nativeReady.value) {
                val base = ConfigStore.loadGlobal()
                for (key in games.keys) ConfigStore.resolveForGame(key).writeGameSettingsIni(base, key)
            }
        } finally {
            if (stopped) MainActivityRuntime.endDataRootChange()
        }
    }

    /** The settings screens edit a copy of what is stored and save that copy back whole, so the copy
     *  is read again after an import. Main thread. */
    fun refreshShownSettings(plan: GameSettingsTransfer.Plan, withGlobal: Boolean) {
        val globalChanged = withGlobal && plan.global != null
        val serial = InGameOverlay.currentSerial.value
        when {
            InGameOverlay.settingsScope.value == SettingsScope.Global ->
                if (globalChanged) InGameOverlay.settingsState.value = ConfigStore.loadGlobal()
            serial != null && (globalChanged || plan.applied.any { it.key == serial }) ->
                InGameOverlay.settingsState.value = ConfigStore.resolveForDisplay(serial)
        }
    }

    /** The library's games by the key their settings are stored under, named as the library names them. */
    private fun libraryTitles(context: Context): Map<String, String> = runCatching {
        val english = EnglishTitles.enabled.value
        GameLibraryRepository(context).loadCached().games
            .mapNotNull { g -> g.settingsKey?.let { it to g.displayTitle(english) } }
            .toMap()
    }.getOrDefault(emptyMap())
}
