package com.armsx2

import com.armsx2.runtime.MainActivityRuntime

import android.os.SystemClock
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Per-game play-time + last-played tracking, persisted by the host or in [MainActivityRuntime.prefs] keyed by
 * PS2 serial. A "session" runs while the VM is RUNNING; pausing, stopping or
 * backgrounding accumulates the elapsed time into the per-serial total. Shown in
 * the Game Properties info tab.
 *
 * Session length uses the monotonic [SystemClock.elapsedRealtime] (immune to
 * wall-clock changes); the last-played stamp uses real time.
 */
object PlayTime {
    private const val SECS_PREFIX = "playtime.secs."
    private const val LAST_PREFIX = "playtime.last."
    // Last-known RetroAchievements progress, per serial. The core only reports achievements for the
    // game it currently has loaded (getAchievementsJSON is VM-scoped), so the library has no way to
    // ask "how far am I in this one" — the numbers have to be remembered while the game IS running.
    // Stored here because this object already owns the per-serial pref namespace.
    private const val ACH_UNLOCKED_PREFIX = "ach.unlocked."
    private const val ACH_HARDCORE_PREFIX = "ach.hardcore."
    private const val ACH_TOTAL_PREFIX = "ach.total."

    private var sessionSerial: String? = null
    private var sessionStart: Long = 0L

    /** Bumped whenever a stored total changes. The library reads these figures inside `remember`,
     *  which would otherwise keep showing the value from before the session — play a game for an
     *  hour, come back, and the card would still say what it said on the way in. */
    val revision = androidx.compose.runtime.mutableStateOf(0)

    data class Record(val seconds: Long, val lastPlayedMillis: Long)

    // A host that records its own sessions supplies the totals when the library opens.
    private val hostHistory = androidx.compose.runtime.mutableStateOf<Map<String, Record>?>(null)

    internal fun setHostHistory(records: Map<String, Record>) {
        if (hostHistory.value == records) return
        hostHistory.value = records
        bumpRevision()
    }

    private fun bumpRevision() {
        // Called from the VM/GS threads as well as the UI thread; SnapshotState writes are safe off
        // the main thread, and Compose picks the change up on its next frame either way.
        revision.value = revision.value + 1
    }

    /** Begin counting for [serial], closing any open session first. No-op for a
     *  blank serial (BIOS boot / unidentified disc). */
    @Synchronized
    fun startSession(serial: String?) {
        endSession()
        val s = serial?.takeIf { it.isNotEmpty() } ?: return
        sessionSerial = s
        sessionStart = SystemClock.elapsedRealtime()
        hostHistory.value?.let {
            setHostHistory(it + (s to Record(playedSeconds(s), System.currentTimeMillis())))
            return
        }
        MainActivityRuntime.prefs.edit().putLong(LAST_PREFIX + s, System.currentTimeMillis()).apply()
    }

    /** Accumulate the open session's elapsed time into its serial's total. */
    @Synchronized
    fun endSession() {
        val s = sessionSerial ?: return
        sessionSerial = null
        val elapsedMs = SystemClock.elapsedRealtime() - sessionStart
        if (elapsedMs < 1000L) return
        hostHistory.value?.let {
            setHostHistory(it + (s to Record(playedSeconds(s) + elapsedMs / 1000L, lastPlayedMillis(s))))
            return
        }
        val prev = MainActivityRuntime.prefs.getLong(SECS_PREFIX + s, 0L)
        MainActivityRuntime.prefs.edit().putLong(SECS_PREFIX + s, prev + elapsedMs / 1000L).apply()
        bumpRevision()
    }

    fun playedSeconds(serial: String?): Long {
        if (serial.isNullOrEmpty()) return 0L
        hostHistory.value?.let { return it[serial]?.seconds ?: 0L }
        return MainActivityRuntime.prefs.getLong(SECS_PREFIX + serial, 0L)
    }

    fun lastPlayedMillis(serial: String?): Long {
        if (serial.isNullOrEmpty()) return 0L
        hostHistory.value?.let { return it[serial]?.lastPlayedMillis ?: 0L }
        return MainActivityRuntime.prefs.getLong(LAST_PREFIX + serial, 0L)
    }

    /** Every game with play time recorded: its serial, the seconds played and when it was last played. */
    fun allPlayed(): List<Triple<String, Long, Long>> = runCatching {
        hostHistory.value?.let { return it.map { (serial, record) -> Triple(serial, record.seconds, record.lastPlayedMillis) } }
        MainActivityRuntime.prefs.all.mapNotNull { (key, value) ->
            if (!key.startsWith(SECS_PREFIX)) return@mapNotNull null
            val serial = key.removePrefix(SECS_PREFIX)
            Triple(serial, (value as? Long) ?: 0L, lastPlayedMillis(serial))
        }
    }.getOrDefault(emptyList())

    /** Softcore and hardcore unlock counts against the set size. RetroAchievements tracks the two
     *  separately — a hardcore unlock requires save states, cheats and slow-motion to be off — and
     *  they are not interchangeable, so the library must not present one as the other. Hardcore
     *  unlocks always also count as softcore, hence [softcore] >= [hardcore]. */
    data class Progress(val softcore: Int, val hardcore: Int, val total: Int) {
        /** Every achievement earned under hardcore rules: RA "mastered". */
        val masteredHardcore: Boolean get() = total > 0 && hardcore >= total
        val masteredSoftcore: Boolean get() = total > 0 && softcore >= total
    }

    /** Remember achievement progress for [serial] so the library can show it later. Ignores a
     *  total of 0 — that means the set had not loaded yet, and writing it would blank a real
     *  figure every time a game starts. */
    fun recordAchievements(serial: String?, softcore: Int, hardcore: Int, total: Int) {
        val s = serial?.takeIf { it.isNotEmpty() } ?: return
        if (total <= 0) return
        runCatching {
            MainActivityRuntime.prefs.edit()
                .putInt(ACH_UNLOCKED_PREFIX + s, softcore.coerceIn(0, total))
                .putInt(ACH_HARDCORE_PREFIX + s, hardcore.coerceIn(0, total))
                .putInt(ACH_TOTAL_PREFIX + s, total)
                .apply()
        }
        bumpRevision()
    }

    /** Commit the account and its progress together. Leave play times and history alone. */
    internal fun clearAchievements(editor: android.content.SharedPreferences.Editor) {
        for (key in MainActivityRuntime.prefs.all.keys) {
            if (key.startsWith(ACH_UNLOCKED_PREFIX) || key.startsWith(ACH_HARDCORE_PREFIX) ||
                key.startsWith(ACH_TOTAL_PREFIX)) editor.remove(key)
        }
        editor.apply()
        bumpRevision()
    }

    /** Last-known progress, or null if this game has never reported a set. */
    fun achievements(serial: String?): Progress? {
        val s = serial?.takeIf { it.isNotEmpty() } ?: return null
        val prefs = MainActivityRuntime.prefs
        val total = runCatching { prefs.getInt(ACH_TOTAL_PREFIX + s, 0) }.getOrDefault(0)
        if (total <= 0) return null
        val softcore = runCatching { prefs.getInt(ACH_UNLOCKED_PREFIX + s, 0) }.getOrDefault(0)
        val hardcore = runCatching { prefs.getInt(ACH_HARDCORE_PREFIX + s, 0) }.getOrDefault(0)
        return Progress(softcore, hardcore, total)
    }

    /** "" when zero, else e.g. "2h 15m", "45m", "30s". */
    fun formatPlayed(seconds: Long): String {
        if (seconds <= 0L) return ""
        val h = seconds / 3600L
        val m = (seconds % 3600L) / 60L
        return when {
            h > 0L -> "${h}h ${m}m"
            m > 0L -> "${m}m"
            else -> "${seconds}s"
        }
    }

    /** "" when never played, else e.g. "Jun 26, 2026 04:02". */
    fun formatLastPlayed(millis: Long): String {
        if (millis <= 0L) return ""
        return SimpleDateFormat("MMM d, yyyy HH:mm", Locale.getDefault()).format(Date(millis))
    }
}
