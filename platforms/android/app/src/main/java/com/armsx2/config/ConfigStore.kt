package com.armsx2.config

import androidx.compose.runtime.mutableIntStateOf
import com.armsx2.runtime.MainActivityRuntime
import org.json.JSONObject
import androidx.core.content.edit
import java.io.File

/**
 * Persistence + resolution for emu [Settings].
 *
 * Two storage tiers, both in `MainActivityRuntime.prefs`:
 *   - **Global** under `config.global` — the user's baseline. Stored as a
 *     full Settings JSON.
 *   - **Per-game** under `config.game.<serial>` — sparse JSON containing
 *     ONLY the fields the user explicitly overrode for that title. Sparse
 *     storage means future global tweaks still flow through fields the
 *     user hasn't touched per-game.
 *
 * [resolveForGame] is the only method anyone outside the settings UI
 * should call. It returns the merged Settings to push at VM launch.
 *
 * No caching — load on demand. Writes are rare (user clicked Save) and
 * reads happen at game launch (once per launch). Both well within
 * SharedPreferences' overhead.
 */
object ConfigStore {
    private const val KEY_GLOBAL = "config.global"
    private const val KEY_ACHIEVEMENTS_MIGRATED = "config.migrated.achievementsToSettings"
    private const val KEY_BLEND_BASIC_MIGRATED = "config.migrated.blendBasic"
    // One-time seed of the (now per-game) renderer/upscale fields from the legacy
    // global prefs, so updating doesn't reset everyone's backend/resolution.
    private const val KEY_RENDERER_MIGRATED = "config.migrated.rendererUpscale"
    // One-time seed of the (now per-game) screen orientation + custom Vulkan driver from
    // their legacy global prefs, so updating doesn't reset a user's rotation lock or GPU driver.
    private const val KEY_ORIENTATION_DRIVER_MIGRATED = "config.migrated.orientationDriver"
    // One-time seed of the (now per-game) output-scaler fields from their legacy
    // global-only prefs, so updating doesn't reset a user's display resolution.
    private const val KEY_OUTPUT_SCALE_MIGRATED = "config.migrated.outputScale"
    // One-time flip of existing all-on OSD saves to the new default-off.
    private const val KEY_OSD_OFF_MIGRATED = "config.migrated.osdDefaultOff"
    private const val KEY_OSD_SCALE_MIGRATED = "config.migrated.osdScale65"
    // One-time reconcile for the fresh-install + reused-data-folder case (people who
    // can't update in place and re-point setup at their old folder). See reconcileReusedFolder.
    private const val KEY_FOLDER_RECONCILE = "config.migrated.folderReconcile"
    // Mirror of the settings, written INTO the data folder so a later fresh install that
    // reuses the same folder can restore them (SharedPreferences don't survive uninstall).
    internal const val BACKUP_FILENAME = "armsx2-settings.json"
    private fun keyForGame(serial: String) = "config.game.$serial"

    /** Per-game fields no setting reads any more. A blob that still holds them (the thread switches
     *  of one imported after [migrateGameThreadChoices] ran, the Affinity Control Mode of any) loses
     *  them at its next save instead of pinning them again. */
    private val RETIRED_GAME_FIELDS = setOf("mtvu", "iopThread", "gsBackThreadMode", "affinityMode")

    /** A game's on/off thread switches as older builds stored them, each with the choice that replaced it. */
    private val OLD_THREAD_SWITCHES = listOf(
        "mtvu" to "vu1ThreadChoice",
        "iopThread" to "iopThreadChoice",
        "gsBackThreadMode" to "gsSplitChoice",
    )

    /** An old switch's value: mtvu and iopThread were booleans, gsBackThreadMode a number with 0 for off. */
    private fun oldSwitchOn(value: Any?): Boolean? = when (value) {
        is Boolean -> value
        is Number -> value.toInt() != 0
        else -> null
    }

    /**
     * [blob], a game's own settings, with its old thread switches turned into the Auto/On/Off choices, or null when it
     * has none. A blob holds a field only because the player set it for that game, so an old on is On and an old off
     * is Off. A choice the blob already holds stays.
     *
     * Auto-tune also wrote iopThread and gsBackThreadMode into a game's blob. Where [priors] (AutoTuneStore's record of
     * what it committed, and of the player's value before) says the blob still holds auto-tune's value, the player's
     * earlier value is used, and none when there was none.
     */
    internal fun withThreadChoicesMigrated(blob: JSONObject, priors: JSONObject?): JSONObject? {
        if (OLD_THREAD_SWITCHES.none { blob.has(it.first) }) return null
        val out = JSONObject(blob.toString())
        for ((old, choice) in OLD_THREAD_SWITCHES) {
            if (!out.has(old)) continue
            var on = oldSwitchOn(out.get(old))
            out.remove(old)
            if (out.has(choice)) continue
            val record = priors?.optJSONObject(old)
            if (record != null && record.has("committed") && oldSwitchOn(record.get("committed")) == on)
                on = if (record.has("prior")) oldSwitchOn(record.get("prior")) else null
            on?.let { out.put(choice, if (it) Settings.THREAD_ON else Settings.THREAD_OFF) }
        }
        return out
    }

    /** Every game's old thread switches moved to its choices ([withThreadChoicesMigrated]). A moved game no longer has
     *  the old fields, so each moves once. */
    fun migrateGameThreadChoices() {
        val moved = allOverrides().mapNotNull { (key, blob) ->
            if (!canEdit(keyForGame(key), SettingsScope.Game)) return@mapNotNull null
            withThreadChoicesMigrated(blob, AutoTuneStore.loadPriors(key))?.let { key to it }
        }.toMap()
        if (moved.isNotEmpty()) importSettings(moved)
    }

    fun loadGlobal(): Settings {
        val raw = runCatching { MainActivityRuntime.prefs.getString(KEY_GLOBAL, null) }.getOrNull()
        var parsed = if (raw != null) {
            try { Settings.fromJson(SettingsScope.Global.filterStored(JSONObject(raw))) } catch (_: Exception) { Settings() }
        } else {
            Settings()
        }
        var dirty = false

        // Legacy: the HW scaler + screen-resolution override were global-only prefs
        // before they became per-game scoped. Adopt whatever the user had set.
        if (!MainActivityRuntime.prefs.getBoolean(KEY_OUTPUT_SCALE_MIGRATED, false))
        {
            val legacyScaler = MainActivityRuntime.prefs.getInt("ui.hwScaler", 0)
            val legacyRes = MainActivityRuntime.prefs.getString("ui.screenResOverride", "auto") ?: "auto"
            if (legacyScaler != 0 || legacyRes != "auto")
            {
                parsed = parsed.copy(output = parsed.output.copy(hwScaler = legacyScaler, screenResOverride = legacyRes))
                dirty = true
            }
            MainActivityRuntime.prefs.edit { putBoolean(KEY_OUTPUT_SCALE_MIGRATED, true) }
        }

        // Legacy: "Basic" blending migration.
        if (raw != null && !MainActivityRuntime.prefs.getBoolean(KEY_BLEND_BASIC_MIGRATED, false) &&
            parsed.graphics.accurateBlendingUnit == 4) {
            parsed = parsed.copy(graphics = parsed.graphics.copy(accurateBlendingUnit = 1))
            dirty = true
        }
        if (!MainActivityRuntime.prefs.getBoolean(KEY_BLEND_BASIC_MIGRATED, false)) {
            MainActivityRuntime.prefs.edit { putBoolean(KEY_BLEND_BASIC_MIGRATED, true) }
        }

        // Seed renderer/upscale from the legacy global prefs (where they used to
        // live) into the Settings tier, once. After this they're scope-aware like
        // every other setting; the old prefs become vestigial.
        if (!MainActivityRuntime.prefs.getBoolean(KEY_RENDERER_MIGRATED, false)) {
            MainActivityRuntime.prefs.getString("renderer", null)?.takeIf { it.isNotBlank() }?.let {
                parsed = parsed.copy(output = parsed.output.copy(renderer = it))
                dirty = true
            }
            legacyUpscalePref()?.let {
                parsed = parsed.copy(output = parsed.output.copy(upscaleFloat = it))
                dirty = true
            }
            MainActivityRuntime.prefs.edit { putBoolean(KEY_RENDERER_MIGRATED, true) }
        }

        // Same one-time seed for screen orientation + the custom Vulkan driver, which used
        // to be global-only prefs ("ui.orientation" / "customDriverId"). After this they're
        // scope-aware (global ∘ per-game) like renderer; the old prefs become vestigial.
        if (!MainActivityRuntime.prefs.getBoolean(KEY_ORIENTATION_DRIVER_MIGRATED, false)) {
            val legacyOrient = MainActivityRuntime.prefs.getInt("ui.orientation", 0)
            if (legacyOrient != parsed.output.orientation) {
                parsed = parsed.copy(output = parsed.output.copy(orientation = legacyOrient))
                dirty = true
            }
            MainActivityRuntime.prefs.getString("customDriverId", null)?.takeIf { it.isNotBlank() }?.let {
                parsed = parsed.copy(output = parsed.output.copy(customDriverId = it))
                dirty = true
            }
            MainActivityRuntime.prefs.edit { putBoolean(KEY_ORIENTATION_DRIVER_MIGRATED, true) }
        }

        // The perf OSD (FPS/stats counters) now defaults OFF — it read as clutter.
        // Flip existing saves that still sit at the old all-on default ONCE; a user
        // who'd already turned any element off is left untouched, and the in-game
        // "OSD" toggle re-enables everything. (The bottom-left/right summaries are
        // handled by their own absent-key default for pre-2.6 saves.)
        if (raw != null && !MainActivityRuntime.prefs.getBoolean(KEY_OSD_OFF_MIGRATED, false) &&
            parsed.osd.osdShowFps && parsed.osd.osdShowVps && parsed.osd.osdShowSpeed &&
            parsed.osd.osdShowCpu && parsed.osd.osdShowGpu && parsed.osd.osdShowResolution &&
            parsed.osd.osdShowGsStats && parsed.osd.osdShowFrameTimes &&
            parsed.osd.osdShowHardwareInfo && parsed.osd.osdShowVersion) {
            parsed = parsed.copy(
                osd = parsed.osd.copy(
                    osdShowFps = false,
                    osdShowVps = false,
                    osdShowSpeed = false,
                    osdShowCpu = false,
                    osdShowGpu = false,
                    osdShowResolution = false,
                    osdShowGsStats = false,
                    osdShowFrameTimes = false,
                    osdShowHardwareInfo = false,
                    osdShowVersion = false,
                ),
            )
            dirty = true
        }
        if (!MainActivityRuntime.prefs.getBoolean(KEY_OSD_OFF_MIGRATED, false)) {
            MainActivityRuntime.prefs.edit { putBoolean(KEY_OSD_OFF_MIGRATED, true) }
        }

        // OSD text now defaults to 65% (was 100%) to match NetherSX2 — at 100 the stats block eats
        // a handheld screen. Only saves sitting on the exact old default are moved; anyone who
        // picked their own size keeps it.
        if (raw != null && !MainActivityRuntime.prefs.getBoolean(KEY_OSD_SCALE_MIGRATED, false) &&
            parsed.osd.osdScale == 100) {
            parsed = parsed.copy(osd = parsed.osd.copy(osdScale = 65))
            dirty = true
        }
        if (!MainActivityRuntime.prefs.getBoolean(KEY_OSD_SCALE_MIGRATED, false)) {
            MainActivityRuntime.prefs.edit { putBoolean(KEY_OSD_SCALE_MIGRATED, true) }
        }

        if (dirty) saveGlobal(parsed)
        return parsed
    }

    /** Read the legacy global upscale pref (float, or older int/string), or null. */
    private fun legacyUpscalePref(): Float? {
        val all = MainActivityRuntime.prefs.all
        fun coerce(raw: Any?): Float? = when (raw) {
            is Float -> raw
            is Double -> raw.toFloat()
            is Int -> raw.toFloat()
            is Long -> raw.toFloat()
            is String -> raw.toFloatOrNull()
            else -> null
        }?.coerceIn(0.25f, 8.0f)
        return coerce(all["upscaleFloat"]) ?: coerce(all["upscale"])
    }

    // Setup runs before the data folder is pinned. Only the two wizard answers
    // can override a later restore. Keep them across a restart if the read fails.
    private const val SETUP_AUTO_TUNE = "setup.pendingAutoTune"
    private const val SETUP_DRIVER = "setup.pendingDriver"

    @Synchronized
    internal fun saveSetupChoices(autoTune: Boolean? = null, driver: String? = null) {
        val prefs = MainActivityRuntime.prefs
        if (autoTune != null || driver != null) prefs.edit {
            if (autoTune != null) putBoolean(SETUP_AUTO_TUNE, autoTune)
            if (driver != null) putString(SETUP_DRIVER, driver)
        }
        if (!prefs.contains(SETUP_AUTO_TUNE) && !prefs.contains(SETUP_DRIVER)) return
        val global = forEdit(prefs.getString(KEY_GLOBAL, null), SettingsScope.Global) ?: return
        if (prefs.contains(SETUP_AUTO_TUNE)) global.put("autoTune", prefs.getBoolean(SETUP_AUTO_TUNE, false))
        prefs.getString(SETUP_DRIVER, null)?.let { global.put("customDriverId", it) }
        prefs.edit {
            putString(KEY_GLOBAL, global.toString())
            remove(SETUP_AUTO_TUNE)
            remove(SETUP_DRIVER)
        }
        written()
    }

    fun saveGlobal(s: Settings) {
        if (!canEdit(KEY_GLOBAL, SettingsScope.Global)) return
        MainActivityRuntime.prefs.edit { putString(KEY_GLOBAL, s.toGlobalJson().toString()) }
        written()
    }

    /**
     * Persist capability-aware defaults only when this is genuinely a fresh install.
     *
     * Call after [reconcileReusedFolder]: a reused data directory gets first chance to
     * restore its prior global settings, while an empty install starts with the
     * zero-frame GS queue on capable devices. Low-end devices retain the smoother
     * two-frame queue. Once persisted, this never changes an existing user's choice.
     */
    fun seedFreshInstallDefaults(
        context: android.content.Context,
        hasVulkan11: () -> Boolean = { deviceHasVulkan11(context) },
    ) {
        if (MainActivityRuntime.prefs.contains(KEY_GLOBAL)) return
        if (!MainActivityRuntime.prefs.getBoolean(KEY_FOLDER_RECONCILE, false)) return
        // Low Latency (zero-frame GS queue) is NOT the default any more — it was briefly seeded on
        // capable devices, but a zero-frame queue gives the GS thread no slack and cost smoothness
        // on too many setups. Everyone starts on PCSX2's two-frame queue and can opt in from the
        // Performance tab. Settings.vsyncQueueSize already defaults to 2, so this just materialises
        // the global save that the rest of the config layer keys "is this a fresh install?" off.
        saveGlobal(freshInstallSettings(hasVulkan11()))
    }

    /** Whether the system Vulkan driver reports version 1.1 or newer, the version the Vulkan renderer asks for.
     *  True when the package manager cannot be asked, so the default stands. */
    private fun deviceHasVulkan11(context: android.content.Context): Boolean = runCatching {
        context.packageManager.hasSystemFeature(android.content.pm.PackageManager.FEATURE_VULKAN_HARDWARE_VERSION, 0x00401000)
    }.getOrDefault(true)

    /**
     * The settings a new install starts with: [Settings] defaults, with the renderer the default Vulkan, or Auto on a
     * device without Vulkan 1.1 ([hasVulkan11] false), where an explicit Vulkan pick could not start a game.
     */
    internal fun freshInstallSettings(hasVulkan11: Boolean): Settings {
        val defaults = Settings()
        return if (hasVulkan11) defaults else defaults.copy(output = defaults.output.copy(renderer = "auto"))
    }

    // Migration 1 (config.migrated.lowLatencyDefault) flipped existing capable devices ON. It is
    // retired rather than deleted: the key must never be reused, or an install that already ran it
    // would skip the correction below.
    private const val KEY_LOWLATENCY_OFF_MIGRATED = "config.migrated.lowLatencyOff"
    /**
     * One-time correction that undoes migration 1: puts existing installs back on the two-frame GS
     * queue. Keyed separately so it runs exactly once even on devices that already took the earlier
     * flip, and after it runs the user's own choice sticks.
     *
     * Caveat, deliberately accepted: this cannot distinguish "queue 0 because migration 1 set it"
     * from "queue 0 because the user chose it", so anyone who opted in during the short window that
     * shipped the ON default gets reset once and has to re-enable it.
     */
    fun migrateLowLatencyOff(context: android.content.Context) {
        if (MainActivityRuntime.prefs.getBoolean(KEY_LOWLATENCY_OFF_MIGRATED, false)) return
        MainActivityRuntime.prefs.edit().putBoolean(KEY_LOWLATENCY_OFF_MIGRATED, true).apply()
        // Fresh installs are handled by seedFreshInstallDefaults; only touch an existing global save.
        if (MainActivityRuntime.prefs.getString(KEY_GLOBAL, null) == null) return
        val g = loadGlobal()
        if (g.hwFixes.vsyncQueueSize == 0) saveGlobal(g.copy(hwFixes = g.hwFixes.copy(vsyncQueueSize = 2)))
    }

    /**
     * One-time: carry the RetroAchievements options over from the native config into global
     * settings, where they now live so a game can have its own (Settings.achievements.hardcore and
     * friends). They used to be written straight into PCSX2-Android.ini by the RetroAchievements
     * screen, so that file is the only record of anything a player already changed; without this
     * the new defaults would quietly undo it at the next launch. Only [Achievements] keys are read
     * -- the rest of that file holds whatever the last game ran with, not global choices.
     */
    fun migrateAchievementsToSettings() {
        if (MainActivityRuntime.prefs.getBoolean(KEY_ACHIEVEMENTS_MIGRATED, false)) return
        MainActivityRuntime.prefs.edit().putBoolean(KEY_ACHIEVEMENTS_MIGRATED, true).apply()
        // A fresh install has nothing to carry over: reconcileReusedFolder already seeded it from
        // the folder's INI (readFromIni reads these keys too), or the defaults are right.
        if (MainActivityRuntime.prefs.getString(KEY_GLOBAL, null) == null) return
        val root = MainActivityRuntime.currentInitDataRoot()?.takeIf { it.isNotBlank() } ?: return
        val ini = File(root, "PCSX2-Android.ini")
        if (!ini.exists() || ini.length() == 0L) return
        runCatching {
            val ra = parseIni(ini.readText()).filterKeys { it.startsWith("Achievements/") }
            if (ra.isNotEmpty()) saveGlobal(loadGlobal().readFromIni(ra))
        }
    }

    private const val KEY_IOP_THREAD_LAG_MIGRATED = "config.migrated.iopThreadLag"

    /** What [CpuSettings.iopThreadLag] defaulted to before it became one frame (IopThread::kDefaultSettingLag). */
    internal const val IOP_THREAD_LAG_OLD_DEFAULT = 24576

    /**
     * [settings] with an iopThreadLag of exactly [IOP_THREAD_LAG_OLD_DEFAULT] moved to the current default, one frame.
     * Any other lag stays, and so does everything else.
     * Returns [settings] itself when nothing changes.
     *
     * The old default cannot be told from a choice. Settings.toJson wrote every field, so a global save holds
     * iopThreadLag=24576 whether the player picked it or never touched it, and the player who did pick it is moved
     * with the rest, once. That is the accepted cost: after this has run, a
     * lag the player picks, 24576 included, stays.
     */
    internal fun withIopThreadLagMigrated(settings: Settings): Settings {
        if (settings.cpu.iopThreadLag != IOP_THREAD_LAG_OLD_DEFAULT) return settings
        return settings.copy(cpu = settings.cpu.copy(iopThreadLag = Settings().cpu.iopThreadLag))
    }

    /**
     * One-time: moves the stored global settings' old default lag to the current one (see [withIopThreadLagMigrated]).
     * Runs against the live store, `config.global` in SharedPreferences; the `armsx2-settings.json` in the data folder is
     * only a mirror that [saveGlobal] writes through to, and is read back only when `config.global` is missing, so it
     * needs nothing here.
     *
     * The per-game blobs (`config.game.<serial>`) are NOT touched. A blob is sparse: it holds a key only because the
     * player changed that setting for that game, and a key once pinned stays pinned ([save]), so an iopThreadLag in one
     * is that game's own choice, not a stored default.
     */
    fun migrateIopThreadLag() {
        if (MainActivityRuntime.prefs.getBoolean(KEY_IOP_THREAD_LAG_MIGRATED, false)) return
        MainActivityRuntime.prefs.edit().putBoolean(KEY_IOP_THREAD_LAG_MIGRATED, true).apply()
        // A genuinely empty install has no save to move; Settings() already holds the new default.
        if (MainActivityRuntime.prefs.getString(KEY_GLOBAL, null) == null) return
        val global = loadGlobal()
        val migrated = withIopThreadLagMigrated(global)
        if (migrated !== global) saveGlobal(migrated)
    }

    /** Load the sparse per-game override blob, or null if there are none. */
    fun loadOverrides(serial: String): JSONObject? {
        return try {
            val raw = MainActivityRuntime.prefs.getString(keyForGame(serial), null) ?: return null
            SettingsScope.Game.filterStored(JSONObject(raw)).takeIf { it.length() > 0 }
        } catch (_: Exception) {
            null
        }
    }

    fun saveOverrides(serial: String, overrides: JSONObject): Boolean {
        if (!canEdit(keyForGame(serial), SettingsScope.Game)) return false
        importSettings(mapOf(serial to overrides))
        return true
    }

    fun clearOverrides(serial: String) {
        if (!canEdit(keyForGame(serial), SettingsScope.Game)) return
        MainActivityRuntime.prefs.edit { remove(keyForGame(serial)) }
        written()
    }

    /** Every game's own settings, by the key each is stored under. */
    fun allOverrides(): Map<String, JSONObject> = buildMap {
        for ((k, v) in MainActivityRuntime.prefs.all) {
            if (!k.startsWith("config.game.") || v !is String) continue
            runCatching { SettingsScope.Game.filterStored(JSONObject(v)) }.getOrNull()
                ?.takeIf { it.length() > 0 }?.let { put(k.removePrefix("config.game."), it) }
        }
    }

    /**
     * Each of [games] stored in place of that game's own settings (an empty set clears them), and
     * [global] in place of the global settings when given: an import, in one write. The sets have to
     * be ones [Settings.merge] reads, which is what [GameSettingsTransfer] checks.
     */
    fun importSettings(games: Map<String, JSONObject>, global: Settings? = null) {
        MainActivityRuntime.prefs.edit {
            for ((key, raw) in games) {
                val settings = SettingsScope.Game.filterStored(raw)
                if (settings.length() == 0) remove(keyForGame(key)) else putString(keyForGame(key), settings.toString())
            }
            if (global != null) putString(KEY_GLOBAL, global.toGlobalJson().toString())
        }
        written()
    }

    /**
     * Resolve effective Settings for a VM launch:
     *   per-game override (if present) ∘ global ∘ defaults.
     *
     * Pass null serial to skip the per-game tier (BIOS boots, anonymous
     * launches via Swap/Boot Disc when no GameInfo was carried through).
     */
    fun resolveForGame(serial: String?): Settings {
        val global = loadGlobal()
        if (serial == null) return global
        val overrides = loadOverrides(serial) ?: return global
        return runCatching { Settings.merge(global, overrides) }.getOrDefault(global)
    }

    /**
     * What a game's settings screens should show: [resolveForGame] with the value the game
     * database sets put in wherever one of its entries is in force, so a row shows what the game
     * really runs. For showing only. Whatever decides which database entries apply, and whatever
     * is written to the game's file, must use [resolveForGame].
     */
    fun resolveForDisplay(serial: String?): Settings {
        val stored = resolveForGame(serial)
        if (serial == null) return stored
        return runCatching {
            val values = GameDbOverrides.displayValues(serial, stored, loadGlobal(), loadOverrides(serial))
            if (values.isEmpty()) stored
            else Settings.fromJson(stored.toJson().also { json -> values.forEach { (field, value) -> json.put(field, value) } })
        }.getOrDefault(stored)
    }

    /**
     * Single entry point for overlay tabs to persist a settings change.
     * Scope picks the storage tier; serial may be null (Global is the
     * only valid scope in that case).
     *
     * Game scope stores a SPARSE override: a field the player never set for this title is
     * absent, so a later global change still reaches it.
     *
     * A field the player sets for a game is the game's own from then on, even where its value
     * equals global's, and only [clearOverrides] or a Reset gives it back to global: Cheats set
     * on for a game while global had them on too must stay on when global is turned off later.
     *
     * With [previous] (what the screen held before this change), only the fields that differ
     * between it and [updated] are taken from [updated], and every field the game already has
     * keeps the value stored for it. Every screen saves the whole settings object, so a screen
     * holding a copy read before a change made elsewhere would otherwise store the old value of
     * every such setting as the game's own, or write it over the game's own value. Without
     * [previous] the caller passes the game's stored settings with its change made, so whatever
     * differs from global is stored.
     *
     * One exception, for a setting the game database sets: a game's settings screens show the
     * value the game really runs ([resolveForDisplay]), so what the screen only showed for the
     * database is not stored, and a setting put at the database's own value is released to the
     * database instead of being kept (see [GameDbOverrides.settleDatabaseValues]). Dynamic
     * pacing keeps an explicit choice until reset, even if the database agrees.
     */
    fun save(scope: SettingsScope, serial: String?, updated: Settings, previous: Settings? = null): Boolean {
        if (!canEdit(KEY_GLOBAL, SettingsScope.Global)) return false
        if (scope == SettingsScope.Game && serial != null) {
            if (!canEdit(keyForGame(serial), SettingsScope.Game)) return false
            val global = loadGlobal()
            // Process-wide fields have to go to global even from a Game-scope save, because the
            // per-game file structurally cannot hold them. PINE is one server for the whole
            // process, so Settings.merge pins it to the global value and Settings.diff never
            // emits the key -- both deliberate. The consequence was that toggling PINE from the
            // in-game menu, which saves in Game scope, wrote it NOWHERE: the override file
            // refuses the key and global was not being written. The switch stayed on only
            // because saveSettings had already updated the in-memory Settings, so it read as
            // "enabled" until the process restarted and the store answered false again.
            //
            // Promote just those fields, by copying them onto global rather than saving
            // `updated` wholesale -- `updated` is the game's resolved settings, and writing all
            // of it to global would leak every per-game value into the global layer.
            if (updated.emuCore.pineEnabled != global.emuCore.pineEnabled || updated.emuCore.pineSlot != global.emuCore.pineSlot)
                saveGlobal(global.copy(emuCore = global.emuCore.copy(pineEnabled = updated.emuCore.pineEnabled, pineSlot = updated.emuCore.pineSlot)))
            val full = updated.toJson()
            val existing = loadOverrides(serial)?.apply { RETIRED_GAME_FIELDS.forEach { remove(it) } }
            val changedNow = LinkedHashSet<String>()
            previous?.let { Settings.diff(it, updated).keys().forEach { k -> changedNow.add(k) } }
            val overrides = if (previous != null) {
                JSONObject().also { out ->
                    for (key in changedNow) if (full.has(key)) out.put(key, full.get(key))
                    existing?.let { stored -> stored.keys().forEach { key -> if (!out.has(key)) out.put(key, stored.get(key)) } }
                }
            } else {
                Settings.diff(global, updated).also { out ->
                    existing?.let { stored ->
                        stored.keys().forEach { key -> if (!out.has(key)) out.put(key, if (full.has(key)) full.get(key) else stored.get(key)) }
                    }
                }
            }
            if (previous != null)
                GameDbOverrides.settleDatabaseValues(serial, changedNow, updated, global, existing, overrides)
            saveOverrides(serial, overrides)
        } else {
            saveGlobal(updated)
        }
        return true
    }

    // ---- Fresh-install + reused-data-folder recovery (#9) ----
    //
    // SharedPreferences (where config.global lives) are WIPED when the app is
    // uninstalled. People who can't update in place — different signing key between the
    // old-UI and new-UI builds — must uninstall+reinstall, then re-point setup at their
    // existing data folder to keep their games/BIOS/saves. That folder still holds their
    // old native config (PCSX2-Android.ini) + per-game gamesettings/*.ini, so the core
    // applies old settings while the new UI shows defaults and then clobbers them.
    //
    // Fix: mirror settings INTO the folder on every save, and on first run — when there
    // is NO config.global in prefs — restore from that mirror (lossless) or, failing that,
    // seed from the old PCSX2-Android.ini (best-effort). The `config.global == null` guard
    // means anyone ALREADY on the new UI is never touched: with settings present there is
    // nothing to recover, so this can only ADD when there are none, never overwrite.

    private fun backupFile(): File? {
        val root = MainActivityRuntime.currentInitDataRoot()?.takeIf { it.isNotBlank() } ?: return null
        return File(root, BACKUP_FILENAME)
    }

    internal fun readMirror(file: File): Map<String, String>? {
        if (java.nio.file.Files.notExists(file.toPath(), java.nio.file.LinkOption.NOFOLLOW_LINKS)) return null
        val root = parseObject(file.readText())
        require(root.has("global") || root.has("games"))
        return buildMap {
            if (root.has("global")) {
                val global = root.getJSONObject("global")
                put(KEY_GLOBAL, checkNotNull(forEdit(global.toString(), SettingsScope.Global)).toString())
            }
            if (root.has("games")) {
                val games = root.getJSONObject("games")
                for (serial in games.keys()) {
                    val game = checkNotNull(forEdit(games.getJSONObject(serial).toString(), SettingsScope.Game))
                    if (game.length() > 0) put(keyForGame(serial), game.toString())
                }
            }
        }
    }

    // A null preference is new. An existing one must be readable in full
    // before any read-modify-write, including before rebuilding the mirror.
    internal fun forEdit(raw: String?, scope: SettingsScope): JSONObject? {
        if (raw == null) return null
        val json = parseObject(raw)
        val checked = if (scope == SettingsScope.Game) GameSettingsTransfer.checkGame(json)
            else GameSettingsTransfer.checkGlobal(json)
        require(GameSettingsTransfer.Skip.UNREADABLE !in checked.skipped.values)
        return scope.filterStored(json)
    }

    private fun parseObject(raw: String): JSONObject {
        val tokens = org.json.JSONTokener(raw)
        val json = tokens.nextValue() as JSONObject
        require('\u0000' !in raw && tokens.nextClean() == '\u0000')
        return json
    }

    internal fun canSeedGlobal(reconciled: Boolean, hasGlobal: Boolean): Boolean = reconciled || hasGlobal

    internal fun validForExport(global: String?, game: String?): Boolean = runCatching {
        forEdit(global, SettingsScope.Global)
        forEdit(game, SettingsScope.Game)?.let { Settings.merge(Settings(), it) }
    }.isSuccess

    internal fun canExport(serial: String?): Boolean = runCatching {
        val prefs = MainActivityRuntime.prefs
        if (!canSeedGlobal(prefs.getBoolean(KEY_FOLDER_RECONCILE, false), prefs.contains(KEY_GLOBAL))) return false
        validForExport(prefs.getString(KEY_GLOBAL, null), serial?.let { prefs.getString(keyForGame(it), null) })
    }.getOrDefault(false)

    private fun canEdit(key: String, scope: SettingsScope): Boolean = runCatching {
        if (key == KEY_GLOBAL) {
            val prefs = MainActivityRuntime.prefs
            // Setup also writes defaults. Keep recovery possible after a transient read error.
            check(canSeedGlobal(prefs.getBoolean(KEY_FOLDER_RECONCILE, false), prefs.contains(KEY_GLOBAL)))
        }
        forEdit(MainActivityRuntime.prefs.getString(key, null), scope)
    }.onFailure { println("Refusing to overwrite unreadable settings for $key") }.isSuccess

    internal fun mirrorSnapshot(values: Map<String, *>): JSONObject {
        val root = JSONObject()
        val games = JSONObject()
        for ((key, raw) in values) {
            if (key == KEY_GLOBAL) root.put("global", forEdit(raw as String, SettingsScope.Global))
            if (key.startsWith("config.game.")) {
                val game = forEdit(raw as String, SettingsScope.Game)
                if (game != null && game.length() > 0) games.put(key.removePrefix("config.game."), game)
            }
        }
        if (games.length() > 0) root.put("games", games)
        return root
    }

    internal fun replaceMirror(file: File, write: (java.io.FileOutputStream) -> Unit) {
        val temp = File.createTempFile(file.name, ".tmp", checkNotNull(file.parentFile))
        try {
            temp.outputStream().use { out ->
                write(out)
                out.fd.sync()
            }
            java.nio.file.Files.move(temp.toPath(), file.toPath(), java.nio.file.StandardCopyOption.ATOMIC_MOVE)
        } finally {
            temp.delete()
        }
    }

    /** Goes up with every write to the stored settings. A write can leave the [Settings] that a screen shows equal and
     *  still change what the screen says about them, so whatever is worked out from the store and kept is kept for one
     *  value of this. Compose state: a composable that reads it runs again. */
    internal val writes = mutableIntStateOf(0)

    @Synchronized
    private fun written() {
        writes.intValue++
        writeBackupMirror()
    }

    /** Write the in-folder settings mirror (global + every per-game blob). Cheap; called
     *  on each save. Silently no-ops until the data root is known. */
    @Synchronized
    private fun writeBackupMirror() {
        val file = backupFile() ?: return
        if (!MainActivityRuntime.prefs.getBoolean(KEY_FOLDER_RECONCILE, false)) return
        runCatching {
            val root = mirrorSnapshot(MainActivityRuntime.prefs.all)
            file.parentFile?.mkdirs()
            replaceMirror(file) { it.write(root.toString().toByteArray()) }
        }.onFailure { println("Settings backup failed: $it") }
    }

    /** One-time, guarded recovery for the fresh-install + reused-folder case. Call once at
     *  app init (after the data root is resolved). Ordered: (1) restore losslessly from the
     *  in-folder mirror a prior new-UI install left; (2) else seed config.global from the
     *  folder's PCSX2-Android.ini. NEVER runs when config.global already exists. */
    fun reconcileReusedFolder() {
        if (MainActivityRuntime.prefs.getBoolean(KEY_FOLDER_RECONCILE, false)) return
        val prefs = MainActivityRuntime.prefs
        if (prefs.contains(KEY_GLOBAL)) {
            prefs.edit { putBoolean(KEY_FOLDER_RECONCILE, true) }
            return
        }
        val mirror = backupFile() ?: return
        val recovered = runCatching { readMirror(mirror) }.getOrElse {
            println("Settings restore deferred: $it")
            return
        }
        prefs.edit {
            recovered?.forEach { (key, value) -> if (!prefs.contains(key)) putString(key, value) }
            putBoolean(KEY_FOLDER_RECONCILE, true)
        }
        if (prefs.contains(KEY_GLOBAL)) return

        // (2) Best-effort seed from the folder's old native PCSX2-Android.ini (old-UI case).
        val root = MainActivityRuntime.currentInitDataRoot()?.takeIf { it.isNotBlank() } ?: return
        val ini = File(root, "PCSX2-Android.ini")
        if (!ini.exists() || ini.length() == 0L) return
        runCatching {
            val map = parseIni(ini.readText())
            if (map.isNotEmpty()) saveGlobal(Settings().readFromIni(map))
        }
    }

    /**
     * Delete every settings layer that lives OUTSIDE SharedPreferences. Part of the full app
     * reset, and it is not optional: prefs are only one of four stores, and clearing them alone
     * leaves the reset silently undone.
     *
     *  - the in-folder mirror ([BACKUP_FILENAME]): [reconcileReusedFolder] re-seeds prefs from
     *    it precisely BECAUSE config.global is missing, which is exactly the state a reset
     *    creates — so the next launch would restore everything just wiped.
     *  - `PCSX2-Android.ini`: the fallback seed for the same recovery path.
     *  - the `gamesettings` directory of per-game INIs. The core reads those directly and they
     *    SHADOW the global tier, so leaving them behind means per-game tweaks survive a reset
     *    and then look like settings that "do nothing".
     *
     * Games, BIOS, saves, memory cards, save states, covers and texture packs are untouched.
     */
    /**
     * Delete the on-disk settings layers so a factory reset is not silently undone on next launch.
     *
     * ★ EVERY root, not just the active one.
     *
     * A device with a configured system directory has two — the SD/user root that
     * currentInitDataRoot resolves to, and app-private storage — and gamesettings/ exists under
     * BOTH on a device that has been moved between them. Purging only the active root left the
     * other one intact, and its per-game INIs are re-read on the next launch: reported as
     * 'reset app doesn't work as intended, some per-game settings still applied like affinity and
     * GS multithreading' (takanome9104, confirmed by lugnel). Deleting a settings file that is
     * already gone is free, so casting wide costs nothing and closes the hole.
     *
     * This is the same single-root assumption that hid save states from the library's long-press
     * menu; it is worth checking for wherever this codebase resolves 'the' data directory.
     */
    fun purgeAllSettingsFiles(context: android.content.Context? = null) {
        runCatching { backupFile()?.delete() }

        val roots = buildList {
            MainActivityRuntime.currentInitDataRoot()?.takeIf { it.isNotBlank() }?.let(::add)
            if (context != null) {
                runCatching { MainActivityRuntime.assetCopyRoot(context) }.getOrNull()
                    ?.takeIf { it.isNotBlank() }?.let(::add)
                runCatching { context.getExternalFilesDir(null)?.absolutePath }.getOrNull()
                    ?.takeIf { it.isNotBlank() }?.let(::add)
            }
        }.distinct()

        for (root in roots) {
            runCatching { File(root, "PCSX2-Android.ini").delete() }
            runCatching { File(root, "gamesettings").deleteRecursively() }
        }
    }

    /** Minimal INI reader: "[Section]" + "Key = Value" -> map keyed "Section/Key". Comments
     *  (# / ;) and blank lines ignored. Section text is taken verbatim (it can itself contain
     *  slashes, e.g. "EmuCore/GS"), matching the (section,key) applyTo/readFromIni use. */
    internal fun parseIni(text: String): Map<String, String> {
        val map = HashMap<String, String>()
        var section = ""
        for (raw in text.lineSequence()) {
            val line = raw.trim()
            if (line.isEmpty() || line.startsWith("#") || line.startsWith(";")) continue
            if (line.startsWith("[") && line.endsWith("]")) {
                section = line.substring(1, line.length - 1).trim()
                continue
            }
            val eq = line.indexOf('=')
            if (eq <= 0) continue
            val key = line.substring(0, eq).trim()
            val value = line.substring(eq + 1).trim()
            if (key.isNotEmpty()) map["$section/$key"] = value
        }
        return map
    }
}
