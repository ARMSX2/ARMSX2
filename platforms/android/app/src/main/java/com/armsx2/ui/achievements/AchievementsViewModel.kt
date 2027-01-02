package com.armsx2.ui.achievements

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import com.armsx2.EmuState
import com.armsx2.config.ConfigStore
import com.armsx2.config.Settings
import com.armsx2.config.SettingsScope
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.ui.InGameOverlay
import kr.co.iefriends.pcsx2.NativeApp
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject

data class AchievementItem(
    val id: Int,
    val title: String,
    val description: String,
    val points: Int,
    val unlocked: Boolean,
    // rc_client RC_CLIENT_ACHIEVEMENT_UNLOCKED_* bits: 1 = softcore, 2 = hardcore. A hardcore
    // unlock also sets the softcore bit. -1 when the native side did not report it.
    val unlockedMask: Int = -1,
    val progress: String,
    val iconUrl: String,
    // Which RA subset this achievement belongs to (0 = base/shared set). Used to split
    // base-game vs bonus-subset achievements into tabs.
    val subsetId: Int = 0,
    // ACTIVE CHALLENGE (RA "primed") — a can-do-right-now challenge; sorted to the top.
    val primed: Boolean = false,
    // RA achievement type (rc_client): 0 = Standard, 1 = Missable, 2 = Progression, 3 = Win.
    // Drives the type badge on each row — the "Missable" pill was lost in the 2026-07 UI
    // rebuild (b970da7e) when this field was dropped from the model; native still emits it.
    val type: Int = 0,
    // "Unlocked Mar 12, 2016" for one the player has, when the date is known; else empty.
    val unlockedOn: String = "",
)

/** "Unlocked Mar 12, 2016": [date] in the user's own date style. */
internal fun unlockedOnText(date: java.util.Date): String = runCatching {
    com.armsx2.i18n.I18n.get("ra.library.unlockedOn")
        .format(java.text.DateFormat.getDateInstance(java.text.DateFormat.MEDIUM).format(date))
}.getOrDefault("")

/** An RA subset (base set or a bonus subset) for the achievements tab selector. */
data class Subset(
    val id: Int,
    val title: String,
    val numAchievements: Int,
)

data class AchievementsUiState(
    val loggedIn: Boolean = false,
    val userName: String = "",
    val hardcore: Boolean = false,
    val score: Long = 0,
    val softcoreScore: Long = 0,
    // RA UserPic URL (empty if not logged in / unknown). Loaded via Coil.
    val avatarUrl: String = "",
    val items: List<AchievementItem> = emptyList(),
    // RA subsets (base + any bonus subsets). >1 entry → the UI shows subset tabs.
    val subsets: List<Subset> = emptyList(),
    val richPresence: String = "",
    // RetroAchievements on or off, and every option below, are STANDARD settings now: read for this
    // screen's scope (the running game, or global from the library) and saved in it.
    val enabled: Boolean = true,
    // True when this screen edits a game's own settings rather than the global ones.
    val perGame: Boolean = false,
    // A game is loaded, so the list beside the options is its set; with none, it is the library's.
    val gameLoaded: Boolean = false,
    // The game's title, for the scope line; empty in global scope.
    val scopeTitle: String = "",
    // True when the game has RetroAchievements settings of its own, i.e. "use global" would do something.
    val hasGameOverrides: Boolean = false,
    // Presentation options (mirrored from getAchievementsJSON, set via setAchievementsOption).
    val notifications: Boolean = true,
    val leaderboardNotifications: Boolean = true,
    val overlays: Boolean = true,
    val lbOverlays: Boolean = true,
    val soundEffects: Boolean = true,
    // Notification durations (seconds, clamped 3..30 natively) and the two overlay positions,
    // stored as the native enum's int value. NotificationPosition is an OsdOverlayPos (TopLeft=1..
    // BottomRight=9); OverlayPosition an AchievementOverlayPosition (TopLeft=0..BottomRight=8).
    // Written via setAchievementsOptionInt.
    val notificationsDuration: Int = 5,
    val leaderboardsDuration: Int = 10,
    val notificationPosition: Int = 1,
    val overlayPosition: Int = 8,
    // Popup + indicator size, percent of the stock layout (50..250).
    val notificationScale: Int = 100,
    // Achievement modes (default off). Encore = re-notify already-unlocked achievements;
    // Spectator = treat all as locked, send nothing to the server; Unofficial = list
    // unpromoted test sets (unlocks aren't saved). Native rc_client already supports them.
    val encoreMode: Boolean = false,
    val spectatorMode: Boolean = false,
    val unofficialTestMode: Boolean = false,
    // Bonus sets (default off): off, only a game's base set loads.
    val bonusSets: Boolean = false,
    // Display name of the user's custom achievement-unlock sound, or null for the default.
    val unlockSoundName: String? = null,
    // Volume of the unlock sound effect, 0..100 % (app-side, applied in NativeApp.playSound).
    val soundVolume: Int = 100,
    // Non-null while the hardcore confirm dialog is up; holds the target state.
    val pendingHardcore: Boolean? = null,
    val loading: Boolean = false,
    val error: String? = null,
)

class AchievementsViewModel(application: Application) : AndroidViewModel(application) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)

    var state = androidx.compose.runtime.mutableStateOf(AchievementsUiState())
        private set

    fun refresh() {
        val snapshot = runCatching { parse(NativeApp.getAchievementsJSON().orEmpty()) }.getOrNull()
        // Remember this game's progress while it is loaded — the core only reports achievements for
        // the running VM, so this poll is the only moment the numbers exist. The library reads them
        // back from PlayTime to show progress on games that are not running.
        // The game's own set, as the library's count from RetroAchievements' site is.
        val base = snapshot?.items?.baseSet(snapshot.subsets).orEmpty()
        if (base.isNotEmpty()) {
            runCatching {
                com.armsx2.PlayTime.recordAchievements(
                    com.armsx2.runtime.MainActivityRuntime.currentGame.value?.serial
                        ?: NativeApp.getGameSerial(),
                    // Mask when present, boolean otherwise; a hardcore unlock counts as softcore too.
                    base.count {
                        if (it.unlockedMask >= 0) it.unlockedMask != 0 else it.unlocked
                    },
                    // Guard the unknown case: -1 has every bit set, so a bare mask test would
                    // report an unearned hardcore unlock for any build that omits the field.
                    base.count { it.unlockedMask > 0 && (it.unlockedMask and 2) != 0 },
                    base.size,
                )
            }
        }
        if (snapshot != null) state.value = snapshot.copy(
            richPresence = runCatching { NativeApp.getRichPresence() }.getOrDefault(""),
            // Preserve the transient confirm-dialog state across the 3s poll.
            pendingHardcore = state.value.pendingHardcore,
        )
    }

    fun login(userName: String, password: String) {
        if (userName.isBlank() || password.isBlank()) {
            state.value = state.value.copy(error = "Enter your RetroAchievements username and password.")
            return
        }
        scope.launch {
            state.value = state.value.copy(loading = true, error = null)
            val error = withContext(Dispatchers.IO) { NativeApp.loginAchievements(userName.trim(), password) }
            if (error.isNullOrBlank()) {
                refresh()
                state.value = state.value.copy(loading = false)
            } else {
                state.value = state.value.copy(loading = false, error = error)
            }
        }
    }

    fun logout() {
        scope.launch {
            // The CPU thread logs out. It can be busy for seconds, with a game that starts or ends.
            // Finish both halves if the panel closes while waiting for the CPU.
            withContext(NonCancellable) {
                withContext(Dispatchers.IO) { NativeApp.logoutAchievements() }
                com.armsx2.RaLibrary.logout()
            }
            state.value = AchievementsUiState()
        }
    }

    // Hardcore toggle is gated behind a confirm dialog (both directions): enabling
    // resets the running game and disables save states/cheats; disabling drops you
    // to casual so new unlocks stop counting for hardcore.
    fun requestToggleHardcore() {
        state.value = state.value.copy(pendingHardcore = !state.value.hardcore)
    }

    fun confirmToggleHardcore() {
        val target = state.value.pendingHardcore ?: return
        saveRa { it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(hardcore = target))) }
        state.value = state.value.copy(hardcore = target, pendingHardcore = null)
        // Enabling hardcore only takes hold on a system reset. Reboot the game now — so
        // "Enable & restart" actually restarts — but ONLY when a game is actually running.
        // This screen is the GLOBAL (library) RA tab too, where there's no VM; restart()
        // would fall into start() and boot the BIOS. With no game, the persisted
        // ChallengeMode simply engages on the next game boot. Disabling needs no reboot
        // (casual mode applies live).
        if (target && com.armsx2.runtime.MainActivityRuntime.eState.value != com.armsx2.EmuState.STOPPED) {
            com.armsx2.runtime.MainActivityRuntime.restart()
            com.armsx2.ui.WindowImpl.dismissInGameScreen()
        }
        refresh()
    }

    fun cancelToggleHardcore() {
        state.value = state.value.copy(pendingHardcore = null)
    }

    fun setOption(key: String, enabled: Boolean) {
        saveRa {
            when (key) {
                "notifications" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(notifications = enabled)))
                "leaderboardNotifications" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(leaderboardNotifications = enabled)))
                "overlays" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(overlays = enabled)))
                "lbOverlays" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(lbOverlays = enabled)))
                "soundEffects" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(soundEffects = enabled)))
                "encoreMode" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(encoreMode = enabled)))
                "spectatorMode" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(spectatorMode = enabled)))
                "unofficialTestMode" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(unofficialTestMode = enabled)))
                "bonusSets" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(bonusSets = enabled)))
                else -> it
            }
        }
        state.value = when (key) {
            "notifications" -> state.value.copy(notifications = enabled)
            "leaderboardNotifications" -> state.value.copy(leaderboardNotifications = enabled)
            "overlays" -> state.value.copy(overlays = enabled)
            "lbOverlays" -> state.value.copy(lbOverlays = enabled)
            "soundEffects" -> state.value.copy(soundEffects = enabled)
            "encoreMode" -> state.value.copy(encoreMode = enabled)
            "spectatorMode" -> state.value.copy(spectatorMode = enabled)
            "unofficialTestMode" -> state.value.copy(unofficialTestMode = enabled)
            "bonusSets" -> state.value.copy(bonusSets = enabled)
            else -> state.value
        }
    }

    /** Integer-valued options: notification/leaderboard durations and the two overlay positions.
     *  Persisted + live-applied natively; the local state is updated optimistically so the slider
     *  / position grid tracks the change immediately (the 3s poll would otherwise lag it). */
    fun setOptionInt(key: String, value: Int) {
        saveRa {
            when (key) {
                "notificationsDuration" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(notificationsDuration = value)))
                "leaderboardsDuration" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(leaderboardsDuration = value)))
                "notificationPosition" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(notificationPosition = value)))
                "overlayPosition" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(overlayPosition = value)))
                "notificationScale" -> it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(notificationScale = value)))
                else -> it
            }
        }
        state.value = when (key) {
            "notificationsDuration" -> state.value.copy(notificationsDuration = value)
            "leaderboardsDuration" -> state.value.copy(leaderboardsDuration = value)
            "notificationPosition" -> state.value.copy(notificationPosition = value)
            "overlayPosition" -> state.value.copy(overlayPosition = value)
            "notificationScale" -> state.value.copy(notificationScale = value)
            else -> state.value
        }
    }

    fun dismissError() {
        state.value = state.value.copy(error = null)
    }

    /** RetroAchievements on or off, in this screen's scope. The core starts or stops it live. */
    fun setEnabled(enabled: Boolean) {
        saveRa { it.copy(emuCore = it.emuCore.copy(achievements = it.emuCore.achievements.copy(enabled = enabled))) }
        state.value = state.value.copy(enabled = enabled, hasGameOverrides = state.value.perGame)
    }

    /** Drop this game's own RetroAchievements settings, so it follows the global ones again. */
    fun useGlobalSettings() {
        val serial = scopeSerial() ?: return
        val overrides = ConfigStore.loadOverrides(serial) ?: return
        Settings.ACHIEVEMENTS_KEYS.forEach(overrides::remove)
        if (overrides.length() == 0) ConfigStore.clearOverrides(serial) else ConfigStore.saveOverrides(serial, overrides)
        applySaved(serial)
        refresh()
    }

    /**
     * The game whose RetroAchievements settings this screen edits: the running one, or null for
     * the global settings when it is opened from the library. What is chosen for a game applies to
     * that game and outranks the global value, like any other per-game setting.
     */
    private fun scopeSerial(): String? =
        if (MainActivityRuntime.eState.value != EmuState.STOPPED)
            MainActivityRuntime.currentGame.value?.settingsKey?.takeIf { it.isNotBlank() }
        else null

    /** Save one change to the RetroAchievements settings in this screen's scope, and apply it. */
    private fun saveRa(change: (Settings) -> Settings) {
        val serial = scopeSerial()
        val previous = ConfigStore.resolveForGame(serial)
        val updated = change(previous)
        if (updated == previous) return
        ConfigStore.save(if (serial != null) SettingsScope.Game else SettingsScope.Global, serial, updated, previous)
        applySaved(serial)
    }

    /**
     * Put a stored change into effect. With this screen's game running, straight away, in the same
     * order as a settings save in the in-game menu: the game's file, the core's copy of it, then
     * the commit. With nothing running there is nothing to apply; the next launch picks it up.
     */
    private fun applySaved(serial: String?) {
        if (serial == null || !MainActivityRuntime.nativeReady.value ||
            MainActivityRuntime.eState.value == EmuState.STOPPED) return
        val resolved = ConfigStore.resolveForGame(serial)
        runCatching { resolved.applyToRunningGame(serial) }
        // Keep the in-game menu's copy in step, or its next save would write the old value back.
        if (InGameOverlay.currentSerial.value == serial) InGameOverlay.settingsState.value = ConfigStore.resolveForDisplay(serial)
    }

    private fun parse(json: String): AchievementsUiState {
        if (json.isBlank()) return state.value
        val root = JSONObject(json)
        // The options come from the settings for this screen's scope, not from the core: with a
        // game running the core holds that game's values, and from the library it holds whatever
        // the last game ran with, which is neither the global value nor any game's own.
        val serial = scopeSerial()
        val cfg = ConfigStore.resolveForGame(serial)
        val gameOverrides = serial?.let { ConfigStore.loadOverrides(it) }
        return AchievementsUiState(
            loggedIn = root.optBoolean("loggedIn"),
            userName = root.optString("userName").also {
                // Persist it: a library-wide progress sync runs with no game loaded, so the
                // panel is the only place the signed-in name is ever visible.
                com.armsx2.RaLibrary.userName = it
            },
            // Reflect the PERSISTED ChallengeMode (what takes effect on the next boot), not
            // the live rcheevos flag from the JSON — that's always off with no game running,
            // which would make the library RA tab's Hardcore toggle snap back off after you
            // enable it.
            hardcore = cfg.emuCore.achievements.hardcore,
            score = root.optLong("score").coerceAtLeast(0),
            softcoreScore = root.optLong("softcoreScore").coerceAtLeast(0),
            avatarUrl = root.optString("avatarUrl"),
            items = parseAchievementItems(json),
            subsets = parseSubsets(json),
            enabled = cfg.emuCore.achievements.enabled,
            perGame = serial != null,
            gameLoaded = MainActivityRuntime.eState.value != EmuState.STOPPED,
            scopeTitle = if (serial != null) MainActivityRuntime.currentGame.value?.title.orEmpty() else "",
            hasGameOverrides = gameOverrides != null && Settings.ACHIEVEMENTS_KEYS.any(gameOverrides::has),
            notifications = cfg.emuCore.achievements.notifications,
            leaderboardNotifications = cfg.emuCore.achievements.leaderboardNotifications,
            overlays = cfg.emuCore.achievements.overlays,
            lbOverlays = cfg.emuCore.achievements.lbOverlays,
            soundEffects = cfg.emuCore.achievements.soundEffects,
            notificationsDuration = cfg.emuCore.achievements.notificationsDuration,
            leaderboardsDuration = cfg.emuCore.achievements.leaderboardsDuration,
            notificationPosition = cfg.emuCore.achievements.notificationPosition,
            overlayPosition = cfg.emuCore.achievements.overlayPosition,
            notificationScale = cfg.emuCore.achievements.notificationScale,
            encoreMode = cfg.emuCore.achievements.encoreMode,
            spectatorMode = cfg.emuCore.achievements.spectatorMode,
            unofficialTestMode = cfg.emuCore.achievements.unofficialTestMode,
            bonusSets = cfg.emuCore.achievements.bonusSets,
            unlockSoundName = MainActivityRuntime.prefs.getString(UNLOCK_SOUND_PREF, null),
            soundVolume = MainActivityRuntime.prefs.getInt(SOUND_VOLUME_PREF, 100),
        )
    }

    /** Copy the picked audio file into app-private storage and point the native
     *  [Achievements] UnlockSoundName at it, so achievement unlocks play it. */
    fun setUnlockSound(uri: android.net.Uri) {
        val context = getApplication<Application>()
        scope.launch {
            val name = withContext(Dispatchers.IO) {
                runCatching {
                    val dir = java.io.File(context.filesDir, "achievements").apply { mkdirs() }
                    // Drop any prior custom sound so a new extension can't leave a stale file behind.
                    dir.listFiles()?.forEach { it.delete() }
                    val display = queryDisplayName(context, uri) ?: "unlock_sound.wav"
                    val ext = display.substringAfterLast('.', "wav").ifBlank { "wav" }
                    val out = java.io.File(dir, "unlock_sound.$ext")
                    val copied = context.contentResolver.openInputStream(uri)?.use { input ->
                        out.outputStream().use { input.copyTo(it) }; true
                    } ?: false
                    if (!copied) return@runCatching null
                    NativeApp.setAchievementsUnlockSound(out.absolutePath)
                    MainActivityRuntime.prefs.edit().putString(UNLOCK_SOUND_PREF, display).apply()
                    display
                }.getOrNull()
            }
            if (name != null) state.value = state.value.copy(unlockSoundName = name)
            else state.value = state.value.copy(error = "Couldn't import that sound file.")
        }
    }

    /** Remove the custom unlock sound, reverting to the bundled default. */
    fun clearUnlockSound() {
        val context = getApplication<Application>()
        runCatching { java.io.File(context.filesDir, "achievements").deleteRecursively() }
        NativeApp.setAchievementsUnlockSound("")
        MainActivityRuntime.prefs.edit().remove(UNLOCK_SOUND_PREF).apply()
        state.value = state.value.copy(unlockSoundName = null)
    }

    /** Volume for the unlock/info sound effect, 0..100 %. Applied app-side in
     *  NativeApp.playSound (MediaPlayer.setVolume) — the native core just hands it the .wav path,
     *  so this needs no [Achievements] setting. Takes effect on the next sound. */
    fun setSoundVolume(pct: Int) {
        val clamped = pct.coerceIn(0, 100)
        MainActivityRuntime.prefs.edit().putInt(SOUND_VOLUME_PREF, clamped).apply()
        NativeApp.sSoundVolume = clamped / 100f
        state.value = state.value.copy(soundVolume = clamped)
    }

    private fun queryDisplayName(context: android.content.Context, uri: android.net.Uri): String? =
        runCatching {
            context.contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
                if (it.moveToFirst()) it.getString(0) else null
            }
        }.getOrNull()

    override fun onCleared() {
        scope.cancel()
        super.onCleared()
    }

    companion object {
        const val UNLOCK_SOUND_PREF = "ra.unlockSoundName"
        const val SOUND_VOLUME_PREF = "ra.soundVolume"

        /** Push the persisted unlock-sound volume into NativeApp at app start, before any
         *  achievement can unlock — otherwise the first sound of the session plays at full
         *  volume regardless of the slider until the RA screen is opened. */
        fun syncSoundVolume() {
            NativeApp.sSoundVolume =
                MainActivityRuntime.prefs.getInt(SOUND_VOLUME_PREF, 100).coerceIn(0, 100) / 100f
        }
    }
}

/**
 * Parse the achievement list out of NativeApp.getAchievementsJSON(). The native
 * side (Achievements::GetAchievementsAsJSON) emits the list under the "items" key —
 * NOT "achievements" — so reading the wrong key silently yielded an empty list and
 * a bogus "No achievements" state even for recognised games. Shared by the full RA
 * screen and the in-game RetroAchievements pane.
 */
fun parseAchievementItems(json: String): List<AchievementItem> {
    if (json.isBlank()) return emptyList()
    val root = runCatching { JSONObject(json) }.getOrNull() ?: return emptyList()
    val array = root.optJSONArray("items") ?: return emptyList()
    return buildList {
        repeat(array.length()) { index ->
            val item = array.optJSONObject(index) ?: return@repeat
            add(
                AchievementItem(
                    id = item.optInt("id"),
                    title = item.optString("title"),
                    description = item.optString("description"),
                    points = item.optInt("points"),
                    unlocked = item.optBoolean("unlocked"),
                    unlockedMask = item.optInt("unlockedMask", -1),
                    progress = item.optString("measuredProgress"),
                    iconUrl = item.optString("iconUrl", item.optString("badgeUrl")),
                    subsetId = item.optInt("subsetId"),
                    primed = item.optBoolean("primed"),
                    type = item.optInt("type"),
                    // Unix seconds, 0 while locked or when the server gave no date.
                    unlockedOn = item.optLong("unlockTime").takeIf { it > 0 && item.optBoolean("unlocked") }
                        ?.let { unlockedOnText(java.util.Date(it * 1000)) }.orEmpty(),
                ),
            )
        }
    }.sortedBy { if (it.primed) 0 else 1 }
    // Float ACTIVE-CHALLENGE (primed) achievements to the top for quick identification.
    // sortedBy is stable, so every non-primed item keeps RetroAchievements' native list
    // order (its display/progression order = the story/unlock sequence); we used to
    // re-sort unlocked-first then alphabetically, which hid what to unlock next.
}

/** Parse the top-level "subsets" array (base + bonus subsets) emitted by the native side. */
fun parseSubsets(json: String): List<Subset> {
    if (json.isBlank()) return emptyList()
    val root = runCatching { JSONObject(json) }.getOrNull() ?: return emptyList()
    val array = root.optJSONArray("subsets") ?: return emptyList()
    return buildList {
        repeat(array.length()) { index ->
            val o = array.optJSONObject(index) ?: return@repeat
            add(Subset(o.optInt("id"), o.optString("title"), o.optInt("numAchievements")))
        }
    }
}

/**
 * The game's own set out of [this]: with bonus sets loaded beside it (RetroAchievements' subsets),
 * only the first subset's achievements. RetroAchievements counts that set as the game's progress,
 * and its game page lists only that set, so every count of a game's achievements uses it; the
 * bonus sets keep their own tabs.
 */
fun List<AchievementItem>.baseSet(subsets: List<Subset>): List<AchievementItem> =
    if (subsets.size > 1) filter { it.subsetId == subsets[0].id } else this

/** The game's own set ([baseSet]) out of NativeApp.getAchievementsJSON(). */
fun parseBaseSet(json: String): List<AchievementItem> = parseAchievementItems(json).baseSet(parseSubsets(json))

