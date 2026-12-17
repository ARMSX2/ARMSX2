package com.armsx2.runtime

import android.content.Context
import android.os.Handler
import android.os.HandlerThread
import android.os.IBinder
import android.os.Parcel
import android.os.PowerManager
import android.os.SystemClock
import androidx.compose.runtime.mutableIntStateOf
import java.io.File

/**
 * Underclocking on AYN and Retroid handhelds: Off, Light, Medium, Strong, or Auto, with its own
 * choice for TV mode (Auto by default there).
 *
 * Why TV mode needs it: Android switches the TV off once the device reports critical heat, and on
 * the Odin that is the "skin" sensor at 60 C, which a long session reaches. Clocks a few steps below
 * the top cost little speed and a good share of the heat (power grows faster than clock speed).
 *
 * Clocks are system files, and these handhelds' firmware has a system service for exactly this
 * (PServerBinder): an app hands it a shell command and it runs it with the rights to write them.
 * No root and no setup. Devices without it are left alone. The protocol (transaction 0, an int32
 * count and that many strings, no interface token, the last string "0" for no output, commands up
 * to 255 bytes) is as documented by ClusterTune (github.com/AurelioB/ClusterTune, MIT), whose
 * underclocking is where the idea for this comes from.
 *
 * Ported from ARMSX3's AynClocks (its TV mode, 12-17), with one difference for ARMSX2: PS2 games
 * run far cooler than PS3 games, so on a TV Auto touches nothing until the heat calls for it. A
 * game starts at full clocks there (not Light), and the GPU's own load steps wait for warmth
 * ([GPU_WARM]). The set point that keeps the TV on is ARMSX3's, unchanged.
 *
 * A level is how many clock steps below the top each domain (every CPU cluster, and the GPU) is
 * held. Rules, so it lives alongside ClusterTune or anything else that sets clocks:
 *  - A limit already below the hardware top when ARMSX2 starts capping is someone else's: left
 *    alone, never raised.
 *  - Only a limit still at exactly the value ARMSX2 set is put back; a later change is kept.
 *  - The cap holds only while ARMSX2 is in front. Leaving lifts it, coming back applies it again,
 *    and for a kill (no callback runs) each write starts a small watcher through the same service
 *    that puts the limit back as soon as the ARMSX2 process is gone. A record in prefs covers what
 *    is left after that.
 *
 * Auto: every [AUTO_PERIOD_MS] it reads two numbers, both cheap (one frame counter, one thermal
 * forecast), and only writes when the level changes. Frames on target with time to spare: one
 * step down. Frames late: one step back up, and it stays there a while. Heat heading for Android's
 * limit, on its own trend: a step down before it arrives, and no step back up while that cooling is
 * still reaching the skin. On a TV, heat wins over frames and is held at a set point (tvStep), as the
 * TV being cut is worse than a few frames. The level that held each game's speed is remembered for
 * its next session, and on a TV the level that held its heat.
 */
object AynClocks {
    private const val TAG = "ARMSX2"
    private const val PREF_OURS = "clocks.ours"
    private const val PREF_MODE = "clocks.mode"
    private const val PREF_TV_MODE = "clocks.tvMode"
    private const val PREF_GAME = "clocks.auto."
    private const val GPU_MAX = "/sys/class/kgsl/kgsl-3d0/max_gpuclk"
    private const val GPU_STEPS = "/sys/class/kgsl/kgsl-3d0/gpu_available_frequencies"
    private const val CPUFREQ = "/sys/devices/system/cpu/cpufreq"

    const val OFF = 0
    const val LIGHT = 1
    const val MEDIUM = 2
    const val STRONG = 3
    const val AUTO = 4

    /** Steps below the top for each preset, and the range Auto moves in. */
    private val PRESET_STEPS = intArrayOf(0, 2, 4, 6)
    private const val AUTO_MAX = 7
    /** How far Auto may go on a TV, where keeping the picture is worth more speed than on the
     *  handheld: NHL on the Odin 3 (12-17) reached [AUTO_MAX] in two minutes and still crept warmer. */
    private const val AUTO_MAX_TV = 10
    private const val GPU_BUSY = "/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage"
    /** The GPU's own steps below the level go no lower than this share of its top speed. */
    private const val GPU_FLOOR = 0.35f
    /** On a TV the GPU's own steps wait until the heat is this far to the TV cut (on the Odin 3,
     *  Android's "severe", about 50 C), and are handed back a step a judge once it falls under
     *  [GPU_COOL]. ARMSX3 steps the GPU by its load whatever the heat; a PS2 game that never warms
     *  up would only lose the speed a heavy scene needs. */
    private const val GPU_WARM = 0.75f
    private const val GPU_COOL = 0.65f
    /**
     * On a TV, where Auto keeps the heat: this share of the way to the critical status that cuts the
     * TV (headroom()). It cools when the heat is heading above [TV_AIM] + [TV_BAND], cools two levels
     * at once when heading for [TV_DANGER], and gives a level back only when well under
     * [TV_AIM] - [TV_BAND] and not rising.
     */
    // 0.78 +- 0.06 held NHL on the Odin 3 at 53 C with Auto at its coolest level for good (12-17):
    // flat, 7 C under the cut, and frames given up for margin nobody needed. Aimed nearer the cut it
    // settles around 55-56 C a level or two faster; heading for danger still cools two levels at once.
    private const val TV_AIM = 0.87f
    private const val TV_BAND = 0.03f
    private const val TV_DANGER = 0.95f
    /** Lower clocks take this long to show in the heat (the Odin 3's skin lags its chip): no level is
     *  given back sooner after cooling, or Auto undoes its own step before it could work. */
    private const val TV_SETTLE_MS = 45_000L
    /** How long a cool, steady stretch lasts before a level is given back. */
    private const val TV_COOL_JUDGES = 4
    /** How long a level has to hold the heat before it is remembered for the game's next TV session. */
    private const val TV_LEARN_MS = 90_000L
    private const val PREF_TV_GAME = "clocks.tv."
    private const val AUTO_PERIOD_MS = 4_000L
    /** How often a cap the system put back to the top is set again (the Odin does every 10 s). */
    private const val TICK_MS = 1_000L
    private const val TICKS_PER_AUTO = (AUTO_PERIOD_MS / TICK_MS).toInt()

    /** The setting for the handheld screen, and the one used while ARMSX2 is on a TV. */
    val mode = mutableIntStateOf(OFF)
    val tvMode = mutableIntStateOf(AUTO)

    /** A short notice each time Auto changes the clock level (the XMB shows it as its own notice). */
    val notices = androidx.compose.runtime.mutableStateOf(true)
    private const val PREF_NOTICES = "clocks.notices"

    private val thread = HandlerThread("armsx2-clocks").apply { start() }
    private val handler = Handler(thread.looper)

    private var context: Context? = null
    @Volatile private var foreground = false
    @Volatile private var gameRunning = false
    private var loaded = false

    // ----- settings -----

    fun load() {
        if (loaded) return
        loaded = true
        runCatching {
            mode.intValue = MainActivityRuntime.prefs.getInt(PREF_MODE, OFF).coerceIn(OFF, AUTO)
            tvMode.intValue = MainActivityRuntime.prefs.getInt(PREF_TV_MODE, AUTO).coerceIn(OFF, AUTO)
            notices.value = MainActivityRuntime.prefs.getBoolean(PREF_NOTICES, true)
        }
    }

    fun setMode(value: Int) {
        mode.intValue = value.coerceIn(OFF, AUTO)
        runCatching { MainActivityRuntime.prefs.edit().putInt(PREF_MODE, mode.intValue).apply() }
        refresh()
    }

    fun setTvMode(value: Int) {
        tvMode.intValue = value.coerceIn(OFF, AUTO)
        runCatching { MainActivityRuntime.prefs.edit().putInt(PREF_TV_MODE, tvMode.intValue).apply() }
        refresh()
    }

    fun setNotices(on: Boolean) {
        notices.value = on
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(PREF_NOTICES, on).apply() }
    }

    /** What Auto's level is called: the preset it is at or nearest below. */
    private fun levelName(steps: Int): String = com.armsx2.i18n.I18n.get(
        when {
            steps <= 0 -> "underclock.full"
            steps <= PRESET_STEPS[LIGHT] -> "underclock.light"
            steps <= PRESET_STEPS[MEDIUM] -> "underclock.medium"
            else -> "underclock.strong"
        },
    )

    private fun notice(steps: Int) {
        if (!notices.value) return
        val text = com.armsx2.i18n.I18n.get("underclock.notice").replace("%s", levelName(steps))
        android.os.Handler(android.os.Looper.getMainLooper()).post { com.armsx2.ui.WelcomeBanner.show(text, compact = true) }
    }

    /** The TV's setting while anything of ARMSX2's is on a TV: the whole app, or a game drawn there
     *  from the handheld. */
    private fun effectiveMode(): Int = if (TvMode.appOnTv || TvMode.active.value) tvMode.intValue else mode.intValue

    /** Underclocking will cap the clocks here and now (for the note beside Sustained Performance). */
    fun capping(): Boolean = supported && effectiveMode() != OFF

    // ----- what the app tells it -----

    fun onForeground(ctx: Context, inFront: Boolean) {
        context = ctx.applicationContext
        foreground = inFront
        refresh()
    }

    fun onGameRunning(running: Boolean) {
        if (gameRunning == running) return
        gameRunning = running
        handler.post { autoReset() }
        refresh()
    }

    /** Re-reads every input and applies the level they call for. Cheap; safe to call often. */
    fun refresh() {
        handler.post { applyNow() }
    }

    // ----- the firmware service -----

    private fun binder(): IBinder? = runCatching {
        val sm = Class.forName("android.os.ServiceManager")
        sm.getMethod("checkService", String::class.java).invoke(null, "PServerBinder") as? IBinder
    }.getOrNull()?.takeIf { it.isBinderAlive }

    /** True on a handheld whose firmware has the clock service (most AYN and Retroid ones). */
    fun available(): Boolean = binder() != null

    /** [available], looked up once: what the menus show. */
    val supported: Boolean by lazy { available() }

    /**
     * Runs [command] through the service. [wait] = false sends it one-way, for the watchers: the
     * service waits for a command's output to close, and a watcher runs until ARMSX2 is gone, so a
     * call that waited for it would hold this thread, and every later change, for good.
     */
    private fun run(command: String, wait: Boolean = true): Boolean {
        if (command.toByteArray().size > 255) {
            android.util.Log.w(TAG, "Clocks: command too long (${command.toByteArray().size} bytes)")
            return false
        }
        val b = binder() ?: return false
        val data = Parcel.obtain()
        val reply = Parcel.obtain()
        return try {
            data.writeInt(2)
            data.writeString(command)
            data.writeString("0")
            b.transact(0, data, if (wait) reply else null, if (wait) 0 else IBinder.FLAG_ONEWAY)
        } catch (e: Exception) {
            android.util.Log.w(TAG, "Clocks: the system service refused: ${e.message}")
            false
        } finally {
            data.recycle()
            reply.recycle()
        }
    }

    /** Puts [d] back to its top once ARMSX2 (pid) is gone, unless it changed meanwhile; ends by
     *  itself as soon as the limit is no longer [cap]. Its output is closed so the service doesn't
     *  wait on it. */
    private fun watch(d: Domain, cap: Long, pid: Int) {
        run("f=${d.path};(while [ -d /proc/$pid ]&&[ \"$(cat ${'$'}f)\" = $cap ];do sleep 3;done;" +
            "[ \"$(cat ${'$'}f)\" = $cap ]&&echo ${d.top} >${'$'}f)</dev/null >/dev/null 2>&1 &", wait = false)
    }

    // ----- clock domains -----

    private fun read(path: String): String? = runCatching { File(path).readText().trim() }.getOrNull()

    private fun steps(text: String?): List<Long> =
        text?.split(' ')?.mapNotNull { it.trim().toLongOrNull() }?.distinct()?.sortedDescending() ?: emptyList()

    /** One limit file: its hardware top and its steps from the top down. */
    private class Domain(val path: String, val top: Long, val steps: List<Long>) {
        fun at(level: Int): Long = steps[level.coerceIn(0, steps.size - 1)]
        val name: String get() = path.substringAfterLast("cpufreq/").substringAfterLast("kgsl-3d0/")
    }

    /** Every CPU cluster's limit and the GPU's, read once. */
    private val all: List<Domain> by lazy {
        val out = mutableListOf<Domain>()
        File(CPUFREQ).listFiles { f -> f.name.startsWith("policy") }?.sortedBy { it.name }?.forEach { p ->
            val top = read("${p.path}/cpuinfo_max_freq")?.toLongOrNull() ?: return@forEach
            val st = steps(read("${p.path}/scaling_available_frequencies")).filter { it <= top }
            if (st.size > 1) out += Domain("${p.path}/scaling_max_freq", st.first(), st)
        }
        val gpuSteps = steps(read(GPU_STEPS))
        if (gpuSteps.size > 1 && File(GPU_MAX).exists()) out += Domain(GPU_MAX, gpuSteps.first(), gpuSteps)
        out
    }

    /**
     * Every value ARMSX2 has written to each limit, kept across runs. The service runs commands in
     * the background, so reading a limit just after writing it can still show the value before;
     * and a run can end before a limit is put back. Knowing its own values, ARMSX2 can tell a limit
     * it set (any of them, any run) from one someone else set, without timing.
     */
    private val ours = HashMap<String, MutableSet<Long>>()
    private var oursLoaded = false

    private fun loadOurs() {
        if (oursLoaded) return
        oursLoaded = true
        runCatching { MainActivityRuntime.prefs.getString(PREF_OURS, null) }.getOrNull()?.split(';')?.forEach { e ->
            val p = e.split('=')
            if (p.size == 2) ours.getOrPut(p[0]) { HashSet() } += p[1].split(',').mapNotNull { it.toLongOrNull() }
        }
    }

    private fun noteOurs(d: Domain, value: Long) {
        if (!ours.getOrPut(d.path) { HashSet() }.add(value)) return
        runCatching {
            MainActivityRuntime.prefs.edit().putString(PREF_OURS,
                ours.entries.joinToString(";") { (k, v) -> "$k=${v.joinToString(",")}" }).apply()
        }
    }

    /** At its top, or at a value ARMSX2 set: ARMSX2's to change. Anything else is someone else's. */
    private fun mine(d: Domain, now: Long?): Boolean = now != null && (now >= d.top || ours[d.path]?.contains(now) == true)

    // ----- applying a level (handler thread only) -----

    private var level = 0
    private var holding = false

    private fun applyNow() {
        val m = effectiveMode()
        autoGpu = foreground && m == AUTO && gameRunning
        if (!autoGpu) gpuExtra = 0
        val want = when {
            !foreground -> 0
            m == OFF -> 0
            m == AUTO -> if (gameRunning) autoLevel else PRESET_STEPS[LIGHT]
            else -> PRESET_STEPS[m]
        }
        setLevel(want)
        // The tick: Auto's check during a game, and any cap the system resets, put back.
        if (foreground && (level > 0 || autoGpu)) scheduleAuto() else handler.removeCallbacks(autoTick)
    }

    /**
     * Brings every limit that is ARMSX2's to [want] (0 = its top). Cheap when nothing changed: a
     * read per limit, and a write only where the value differs. Called each tick as well, which
     * is how a limit the system put back to the top (the Odin does every 10 s in a game) or one
     * that came free is taken in again.
     */
    private fun setLevel(want: Int) {
        val extra = if (want > 0 || autoGpu) gpuExtra else 0
        val capping = want > 0 || extra > 0
        if (!capping && !holding) { level = 0; return }
        if (capping && !holding && !available()) return
        loadOurs()
        val pid = android.os.Process.myPid()
        var set = 0
        var held = 0
        for (d in all) {
            val now = read(d.path)?.toLongOrNull()
            if (!mine(d, now)) continue
            held++
            val step = index(d, want, extra)
            val target = d.at(step)
            if (now == target) continue
            if (step > 0) noteOurs(d, target)
            if (run("echo $target > ${d.path}")) set++
            if (step > 0) watch(d, target, pid)
        }
        val changed = want != level || extra != lastExtra
        level = want
        lastExtra = extra
        holding = capping
        if (changed || set > 0) android.util.Log.w(TAG, if (!capping) "Clocks: back to normal, $set of $held limits put back"
            else "Clocks: level $want${if (extra > 0) " (GPU +$extra)" else ""}, $set written, $held of ${all.size} limits ARMSX2's: " +
                all.joinToString { "${it.name} ${it.at(index(it, want, extra))}" })
    }

    private var lastExtra = 0

    /** A domain's step for a level: the level itself, and for the GPU also the steps its own load
     *  allows below it ([gpuExtra]), down to [GPU_FLOOR] of its top. */
    private fun index(d: Domain, want: Int, extra: Int): Int {
        if (d.path != GPU_MAX || extra <= 0) return want
        val floor = d.steps.indexOfLast { it >= d.top * GPU_FLOOR }.coerceAtLeast(0)
        return maxOf(want, minOf(want + extra, floor))
    }

    // ----- Auto (handler thread only) -----

    private var autoLevel = 0
    private var calm = 0
    private var holdUntil = 0L
    private var gameKey: String? = null
    // TV controller: the last judge's heat, its smoothed change per judge, when Auto last cooled,
    // how many cool judges in a row, since when the level has held, and the level learned for this
    // game on a TV.
    private var lastHeat = Float.NaN
    private var heatSlope = 0f
    private var cooledAt = 0L
    private var coolJudges = 0
    private var steadySince = 0L
    private var tvLearned = -1
    // The GPU's own steps below the level while Auto runs a game: it follows the GPU's load, so a
    // game held back by the CPU does not keep a GPU waiting at a speed it never uses (NHL on the
    // Odin 3, 12-17: 35% busy at 607 MHz with the TV getting too warm).
    private var gpuExtra = 0
    @Volatile private var autoGpu = false
    private var gpuBusyMissing = false
    /** On a TV, whether the heat has reached [GPU_WARM] (until it falls back under [GPU_COOL]). */
    private var gpuWarm = false

    private val autoTick = Runnable { autoStep() }

    private var ticks = 0

    private fun scheduleAuto() {
        handler.removeCallbacks(autoTick)
        handler.postDelayed(autoTick, TICK_MS)
    }

    private fun autoReset() {
        calm = 0
        holdUntil = 0L
        val key = titleId()
        gameKey = key
        autoLevel = if (TvMode.appOnTv || TvMode.active.value) 0
            else if (key != null) runCatching { MainActivityRuntime.prefs.getInt(PREF_GAME + key, PRESET_STEPS[LIGHT]) }
                .getOrDefault(PRESET_STEPS[LIGHT]).coerceIn(0, AUTO_MAX) else PRESET_STEPS[LIGHT]
        gpuWarm = false
        lastHeat = Float.NaN
        heatSlope = 0f
        cooledAt = 0L
        coolJudges = 0
        steadySince = 0L
        gpuExtra = 0
        tvLearned = if (key != null) runCatching { MainActivityRuntime.prefs.getInt(PREF_TV_GAME + key, -1) }
            .getOrDefault(-1).coerceIn(-1, AUTO_MAX_TV) else -1
    }

    private fun titleId(): String? =
        runCatching { kr.co.iefriends.pcsx2.NativeApp.getGameSerial() }.getOrNull()?.trim()?.ifEmpty { null }

    /**
     * The game's title, once it is known. Auto starts with the game's window, before the game has
     * loaded far enough to have an ID, so nothing was ever remembered or recalled for it: NHL on
     * the Odin 3 (12-17) started from scratch each session. Asked again at each judge until it comes.
     */
    private fun learnTitle() {
        if (gameKey != null) return
        val key = titleId() ?: return
        gameKey = key
        tvLearned = runCatching { MainActivityRuntime.prefs.getInt(PREF_TV_GAME + key, -1) }.getOrDefault(-1).coerceIn(-1, AUTO_MAX_TV)
        android.util.Log.w(TAG, "Clocks: auto for $key${if (tvLearned >= 0) ", its TV level $tvLearned" else ""}")
    }

    /**
     * Auto on a TV: keeps the heat at a set point instead of trading levels for frames.
     *
     * Android turns the TV off at the critical status, and losing the picture is worse than losing
     * frames, so here the heat decides and the frame rate only says whether a level given back is
     * wanted. The old rules (cool at 97% of the way, speed back up whenever the game fell behind)
     * let NHL on the Odin 3 climb from Strong-and-cooling to the TV cut in under a minute on 12-17:
     * each step down in clocks slowed the game, the next judge saw it late and stepped back up, and
     * the skin, which answers clocks tens of seconds late, kept rising through all of it.
     *
     * So: it looks ahead along the heat's own trend, cools before the heat arrives (two levels when
     * it is heading for danger), waits [TV_SETTLE_MS] after cooling before it will give anything
     * back, and gives back one level at a time only after a cool, steady stretch while the game is
     * behind. The level that held the heat for [TV_LEARN_MS] is where the game starts on a TV next
     * time.
     */
    private fun tvStep(heat: Float, fps: Float, target: Float, late: Boolean, now: Long) {
        // Where the heat is heading over the next ~20 s on its present trend, on top of Android's
        // own 10 s forecast. Only a rise counts: a falling trend is no reason to give speed back yet.
        val ahead = heat + maxOf(0f, heatSlope) * 5f
        // A game's first judge on a TV starts from what held the heat for it last time.
        if (tvLearned > autoLevel) {
            moveTo(tvLearned, now)
            log(heat, ahead, fps, target, "the level that held it on a TV last time")
            return
        }
        when {
            ahead >= TV_DANGER -> {
                moveTo(autoLevel + 2, now)
                log(heat, ahead, fps, target, "heading for the TV cut")
            }
            ahead >= TV_AIM + TV_BAND -> {
                moveTo(autoLevel + 1, now)
                log(heat, ahead, fps, target, "warming")
            }
            heat < TV_AIM - TV_BAND && heatSlope <= 0.005f -> {
                if (++coolJudges >= TV_COOL_JUDGES && late && now - cooledAt >= TV_SETTLE_MS) {
                    moveTo(autoLevel - 1, now)
                    log(heat, ahead, fps, target, "cool and the game is behind")
                }
            }
            else -> coolJudges = 0
        }
        // A level that has held the heat a while without needing more is this game's TV level.
        if (steadySince > 0 && now - steadySince >= TV_LEARN_MS && autoLevel > 0) {
            gameKey?.let { k ->
                runCatching { MainActivityRuntime.prefs.edit().putInt(PREF_TV_GAME + k, autoLevel).apply() }
                android.util.Log.w(TAG, "Clocks: TV level $autoLevel remembered for $k")
            }
            steadySince = 0L
        }
    }

    /**
     * The GPU's own steps: down one while it is mostly idle at its cap, up one as soon as it is
     * busy, or busy-ish with the game behind. Its load is a percentage of the speed it runs at, so
     * each step down raises it, and it settles where the GPU is working rather than waiting.
     */
    private fun gpuStep(late: Boolean, onTv: Boolean, heat: Float) {
        if (onTv) {
            if (heat >= GPU_WARM) gpuWarm = true else if (heat < GPU_COOL) gpuWarm = false
            if (!gpuWarm) {
                // Cool on a TV: the GPU runs as the level says, its own steps handed back one a judge.
                if (gpuExtra > 0) { gpuExtra--; setLevel(level) }
                return
            }
        }
        val busy = read(GPU_BUSY)?.substringBefore('%')?.trim()?.toIntOrNull()
        if (busy == null) {
            if (!gpuBusyMissing) android.util.Log.w(TAG, "Clocks: GPU load unreadable, the GPU follows the level only")
            gpuBusyMissing = true
            return
        }
        val before = gpuExtra
        when {
            busy > 80 || (late && busy > 65) -> gpuExtra = maxOf(0, gpuExtra - 1)
            busy < 50 && !late -> gpuExtra = minOf(gpuExtra + 1, 8)
            busy < 40 -> gpuExtra = minOf(gpuExtra + 1, 8)
        }
        if (gpuExtra != before) setLevel(level)
    }

    private fun moveTo(level: Int, now: Long) {
        val next = level.coerceIn(0, AUTO_MAX_TV)
        tvLearned = -1
        coolJudges = 0
        if (next == autoLevel) return
        if (next > autoLevel) cooledAt = now
        steadySince = now
        val shown = levelName(autoLevel)
        autoLevel = next
        setLevel(next)
        if (levelName(next) != shown) notice(next)
    }

    private fun log(heat: Float, ahead: Float, fps: Float, target: Float, why: String) {
        android.util.Log.w(TAG, "Clocks: TV auto level $autoLevel, heat %.2f heading %.2f, %.0f%% of %.0f%% speed: %s"
            .format(heat, ahead, fps, target, why))
    }

    private fun autoStep() {
        if (!foreground) return
        if (level > 0 || gpuExtra > 0) setLevel(level)
        if (!(gameRunning && effectiveMode() == AUTO)) { if (level > 0) scheduleAuto(); return }
        // Auto judges every few ticks; the ticks between only keep the cap in place.
        if (++ticks % TICKS_PER_AUTO != 0) { scheduleAuto(); return }
        val now = SystemClock.elapsedRealtime()
        // ARMSX2 knows its own speed against the console's (100% = full speed, whatever the game's
        // frame rate), so that is the judge's measure rather than counted frames: "fps" below is
        // that percentage, and the target is 100.
        val fps = runCatching { kr.co.iefriends.pcsx2.NativeApp.getEmuSpeedPercent() }.getOrDefault(0f)
        // Paused or loading: nothing to judge.
        if (fps < 1f) { scheduleAuto(); return }
        val target = 100f
        val heat = headroom()
        val onTv = TvMode.appOnTv || TvMode.active.value
        val late = fps < target * 0.95f
        gpuStep(late, onTv, heat)
        learnTitle()
        // The heat's trend, smoothed over a few judges, so one noisy reading doesn't move a level.
        if (!lastHeat.isNaN()) heatSlope = heatSlope * 0.5f + (heat - lastHeat) * 0.5f
        lastHeat = heat
        if (onTv) {
            tvStep(heat, fps, target, late, now)
            scheduleAuto()
            return
        }
        // On the handheld, frames come first, but with the TV's foresight: where the heat is heading
        // on its trend, and time for a cooling step to show in the skin before it is undone.
        val ahead = heat + maxOf(0f, heatSlope) * 5f
        val settling = now - cooledAt < TV_SETTLE_MS
        var next = autoLevel
        var cooled = false
        when {
            // Heading past the point Android cuts in itself: its own throttling would slow the game
            // far more than a step does, so cooler even when the game is behind.
            ahead >= 1.0f -> { next = autoLevel + 1; cooled = true }
            // Heading for it: cooler, before the heat arrives, unless the game is behind.
            ahead >= 0.92f && !late -> { next = autoLevel + 1; cooled = true }
            // Behind: speed back, unless a cooling step is still taking effect while it is warm,
            // which would only bring the same heat back.
            late && !(settling && heat >= 0.85f) -> {
                next = autoLevel - 1
                holdUntil = now + 30_000L
                calm = 0
            }
            heat >= 0.85f || late -> calm = 0 // warm, or behind but settling: hold where it is
            now >= holdUntil && ++calm >= 2 -> {
                next = autoLevel + 1
                calm = 0
            }
        }
        next = next.coerceIn(0, AUTO_MAX)
        if (cooled && next != autoLevel) cooledAt = now
        if (next != autoLevel) {
            android.util.Log.w(TAG, "Clocks: auto level $autoLevel -> $next, heat %.2f heading %.2f, %.0f%% of %.0f%% speed"
                .format(heat, ahead, fps, target))
            // The level that held full speed is the one remembered: after a step back up, this one.
            if (late) gameKey?.let { k -> runCatching { MainActivityRuntime.prefs.edit().putInt(PREF_GAME + k, next).apply() } }
            val shown = levelName(autoLevel)
            autoLevel = next
            setLevel(next)
            // Named only when it crosses into another preset's range, so it isn't a notice every few seconds.
            if (levelName(next) != shown) notice(next)
        }
        scheduleAuto()
    }

    /**
     * How close the device will be in 10 s to the heat that cuts the TV, 1.0 = there. Android's
     * own forecast puts 1.0 at "severe", which on the Odin is 50 C, ten degrees before the TV is
     * cut at "critical" (60 C); aiming at severe gave up frames for nothing. So the forecast is
     * scaled by where critical sits on it (Android 15 says), or used as it is where it can't tell.
     */
    private fun headroom(): Float {
        val ctx = context ?: return 0f
        if (android.os.Build.VERSION.SDK_INT < android.os.Build.VERSION_CODES.R) return 0f
        val pm = ctx.getSystemService(Context.POWER_SERVICE) as PowerManager
        val raw = runCatching { pm.getThermalHeadroom(10) }.getOrDefault(Float.NaN)
        if (raw.isNaN()) return 0f
        return raw / criticalAt(pm)
    }

    private var critical = Float.NaN

    /** Where "critical" sits on the forecast's scale; 1.0 (severe) where Android can't say. */
    private fun criticalAt(pm: PowerManager): Float {
        if (!critical.isNaN()) return critical
        critical = 1f
        if (android.os.Build.VERSION.SDK_INT >= 35) {
            runCatching {
                pm.thermalHeadroomThresholds[PowerManager.THERMAL_STATUS_CRITICAL]
                    ?.takeIf { !it.isNaN() && it > 0f }?.let { critical = it }
            }
        }
        android.util.Log.w(TAG, "Clocks: TV heat limit at $critical on Android's forecast")
        return critical
    }

    // ----- crash leftovers -----

    @Volatile private var checkedAtStart = false

    /** Once per process: a limit still at a value ARMSX2 set in an earlier run is put back. */
    fun restoreLeftover() {
        if (checkedAtStart) return
        checkedAtStart = true
        handler.post {
            if (holding || !available()) return@post
            loadOurs()
            var put = 0
            for (d in all) {
                val now = read(d.path)?.toLongOrNull() ?: continue
                if (now < d.top && ours[d.path]?.contains(now) == true && run("echo ${d.top} > ${d.path}")) put++
            }
            if (put > 0) android.util.Log.w(TAG, "Clocks: put back $put limits left from the last run")
        }
    }

    /** The app is closing for good: everything back as it was. */
    fun restore() {
        foreground = false
        handler.post { gpuExtra = 0; autoGpu = false; setLevel(0) }
    }
}
