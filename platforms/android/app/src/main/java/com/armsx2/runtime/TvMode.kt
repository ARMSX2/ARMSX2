package com.armsx2.runtime

import android.app.Activity
import android.app.Presentation
import android.content.Context
import android.graphics.Color
import android.hardware.display.DisplayManager
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.Display
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.FrameLayout
import androidx.compose.runtime.mutableStateOf

/**
 * TV mode: while a game runs and a TV (or any presentation display) is connected, the game is drawn
 * on that display itself, in a window of its own, instead of on the handheld.
 *
 * Why: when a handheld like the Odin 3 mirrors to a TV, Android leaves the TV "inactive". The TV
 * gets a copy of the handheld panel's output and shows it at its own refresh clock, while the app
 * paces itself to the panel's. The two clocks drift, so the TV judders, falls behind, and can freeze
 * after the app is backed out of, even with the handheld screen switched off. A window ON the TV is
 * composed for the TV and paced by its own refresh, so none of that applies.
 *
 * The handheld keeps ARMSX2's window: the controllers, the touch controls and the menus stay there,
 * with black behind them where the game was. The emulator only ever draws into one window, the one
 * [EmulationSurface.output] names.
 */
object TvMode {
    /** True while the game is on the TV; the handheld draws black behind its controls. */
    val active = mutableStateOf(false)

    private val handler = Handler(Looper.getMainLooper())
    private var presentation: Screen? = null
    private var gameActive = false
    private var appContext: Context? = null

    /** Start or stop TV mode for the current state: a game up, and a presentation display connected. */
    fun refresh(activity: Activity, gameActive: Boolean = this.gameActive) {
        this.gameActive = gameActive
        handler.post { apply(activity) }
    }

    /** The TV mode setting: on (default), ARMSX2 moves to a TV or monitor as soon as one is
     *  connected; off, a connected screen just mirrors the handheld as Android does by itself. */
    val enabled = mutableStateOf(true)
    private const val PREF_ENABLED = "tv.mode"
    private var enabledLoaded = false

    fun load() {
        if (enabledLoaded) return
        enabledLoaded = true
        enabled.value = runCatching { MainActivityRuntime.prefs.getBoolean(PREF_ENABLED, true) }.getOrDefault(true)
    }

    fun setEnabled(on: Boolean) {
        enabled.value = on
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(PREF_ENABLED, on).apply() }
        MainActivityRuntime.instance?.let {
            refresh(it)
            com.armsx2.SecondScreen.attach(it.applicationContext)
        }
    }

    private fun apply(activity: Activity) {
        if (activity.isFinishing) return
        load()
        val onTv = activityDisplayId(activity) != Display.DEFAULT_DISPLAY
        val tv = if (enabled.value) tvDisplay(activity) else null
        // Turned off while on the TV: back to the handheld, the same way it came.
        // Not mid-game: a game keeps its screen, and the app moves once it stops.
        // Only when TV mode put the app there: one a launcher opened on the TV stays on it.
        if (!enabled.value && onTv) {
            if (appOnTv && !gameActive) moveAppTo(activity, Display.DEFAULT_DISPLAY)
            return
        }
        // The whole app on the TV, a game running or not: its menus (the PS quick menu, pickers, the
        // keyboard) then show there too. A TV plugged back in mid-game used to get only the game's
        // picture, with every menu left on the handheld. The game carries on through the move: the
        // emulator lives in the process, and the new window's surface takes over the drawing. The
        // handheld then shows TvRemoteActivity, which passes the pads on. Only if the move fails is
        // the game drawn on the TV below, from the handheld's window.
        if (tv != null && !onTv && presentation == null) {
            if (moveAppTo(activity, tv.displayId) || !gameActive) return
        }
        if (onTv && tv != null) {
            if (!appOnTv) {
                appOnTv = true
                // The replaced activity skips onPause, so its swapped game can still own the output.
                com.armsx2.SecondScreen.detach()
                AynClocks.refresh()
            }
            tvActivity = java.lang.ref.WeakReference(activity)
            if (presentation != null) stop()
            asTvMode(activity, tv)
            if (TvRemoteActivity.current == null) showRemote(activity)
            return
        }
        if (appOnTv) {
            appOnTv = false
            com.armsx2.SecondScreen.attach(activity.applicationContext)
            AynClocks.refresh()
            // Android turns the TV off itself at critical heat (ExternalDisplayPolicy): say so,
            // so a TV picture that stopped isn't a mystery.
            val hot = android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.Q && runCatching {
                (activity.getSystemService(Context.POWER_SERVICE) as android.os.PowerManager).currentThermalStatus >=
                    android.os.PowerManager.THERMAL_STATUS_CRITICAL
            }.getOrDefault(false)
            if (hot) com.armsx2.ui.WelcomeBanner.show(com.armsx2.i18n.I18n.get("tvmode.heat"))
        }
        // Back on the handheld (the TV was unplugged): the remote screen has nothing to do.
        TvRemoteActivity.current?.let { runCatching { it.finish() } }
        val target = if (gameActive) tv else null
        val current = presentation
        if (current != null && target != null && current.display?.displayId == target.displayId) return
        if (current != null) stop()
        if (target != null) start(activity, target)
    }

    private fun activityDisplayId(activity: Activity): Int =
        runCatching {
            // The window's own display: where the app really is, not where it was asked to go.
            activity.window?.decorView?.display?.displayId
        }.getOrNull() ?: Display.DEFAULT_DISPLAY

    private var moveAsked = 0L

    /** The app is on the TV (keys then come in through the handheld's remote screen). */
    @Volatile var appOnTv = false
        private set
    private var tvActivity: java.lang.ref.WeakReference<Activity>? = null
    private var replaced: java.lang.ref.WeakReference<Activity>? = null

    /** A window TV mode closed because another took its place: it must not shut the app down. */
    fun isReplaced(activity: Activity) = replaced?.get() === activity

    /** The TV's best 1080p mode, highest refresh first (a TV that boots in 4K often only does
     *  30 Hz there), so nobody has to change display settings. */
    private fun asTvMode(activity: Activity, tv: Display?) {
        val display = tv ?: return
        runCatching {
            val best = display.supportedModes
                .filter { it.physicalHeight == 1080 || it.physicalWidth == 1080 }
                .maxByOrNull { it.refreshRate }
                ?: return
            val lp = activity.window.attributes
            if (lp.preferredDisplayModeId != best.modeId) {
                lp.preferredDisplayModeId = best.modeId
                activity.window.attributes = lp
            }
        }
    }

    /** The TV's refresh rate, for the handheld panel to match. */
    fun tvRefreshRate(context: Context): Float = tvDisplay(context)?.refreshRate ?: 60f

    /** False only when the move could not be made. */
    private fun moveAppTo(activity: Activity, displayId: Int): Boolean {
        // ARMSX2 is already on the TV (opened again from the launcher): go back to that window,
        // with everything as it was, instead of starting over.
        val onTvAlready = tvActivity?.get()?.takeIf {
            displayId != Display.DEFAULT_DISPLAY && !it.isFinishing && !it.isDestroyed && it !== activity
        }
        if (onTvAlready != null) {
            replaced = java.lang.ref.WeakReference(activity)
            (onTvAlready as? MainActivityRuntime)?.let { MainActivityRuntime.instance = it }
            runCatching {
                val am = activity.getSystemService(Context.ACTIVITY_SERVICE) as android.app.ActivityManager
                am.moveTaskToFront(onTvAlready.taskId, 0)
            }
            activity.finishAndRemoveTask()
            android.util.Log.i("ARMSX2", "TV mode: back to the app already on the TV")
            return true
        }
        val now = android.os.SystemClock.uptimeMillis()
        if (now - moveAsked < 5_000) return true
        moveAsked = now
        replaced = java.lang.ref.WeakReference(activity)
        return runCatching {
            // Android does not move a task that already exists to another display, so the app opens
            // anew in a task of its own on the TV and the handheld's one closes. The process and
            // the emulator stay as they are: the old window stands down quietly (instance moves on).
            val intent = android.content.Intent(activity, activity.javaClass)
                .addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK or android.content.Intent.FLAG_ACTIVITY_MULTIPLE_TASK)
                .putExtra(EXTRA_TV_MOVE, true)
            activity.startActivity(intent, android.app.ActivityOptions.makeBasic().setLaunchDisplayId(displayId).toBundle())
            activity.finishAndRemoveTask()
            android.util.Log.i("ARMSX2", "TV mode: moving the app to display $displayId${if (gameActive) ", game running" else ""}")
        }.onFailure { e ->
            android.util.Log.w("ARMSX2", "TV mode: could not move the app: ${e.message}")
            replaced = null
        }.isSuccess
    }

    private var remoteAsked = 0L

    private fun showRemote(activity: Activity) {
        val now = android.os.SystemClock.uptimeMillis()
        if (now - remoteAsked < 3_000) return
        remoteAsked = now
        runCatching {
            val intent = android.content.Intent(activity, TvRemoteActivity::class.java)
                .addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK or android.content.Intent.FLAG_ACTIVITY_MULTIPLE_TASK)
            activity.startActivity(intent, android.app.ActivityOptions.makeBasic().setLaunchDisplayId(Display.DEFAULT_DISPLAY).toBundle())
        }.onFailure { e -> android.util.Log.w("ARMSX2", "TV mode: no remote screen on the handheld: ${e.message}") }
    }

    const val EXTRA_TV_MOVE = "com.armsx2.TV_MOVE"

    private fun tvDisplay(context: Context): Display? {
        val dm = context.getSystemService(Context.DISPLAY_SERVICE) as? DisplayManager ?: return null
        val all = runCatching { dm.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION) }.getOrNull() ?: return null
        val tv = all.firstOrNull { it.displayId != Display.DEFAULT_DISPLAY && it.state != Display.STATE_OFF && isTv(it) }
        val seen = all.joinToString { "${it.displayId} ${it.name} type ${typeOf(it)} flags ${it.flags}" }
        if (seen != lastSeen) {
            lastSeen = seen
            android.util.Log.i("ARMSX2", "TV mode: presentation displays [$seen], TV ${tv?.displayId ?: "none"}")
        }
        return tv
    }

    private var lastSeen = ""

    // Display.getType(), hidden: 1 = built in, 2 = a TV or monitor on a cable, 3 = a Wi-Fi display,
    // 4 = overlay, 5 = virtual. -1 where it can't be read.
    internal fun typeOf(d: Display): Int =
        runCatching { Display::class.java.getMethod("getType").invoke(d) as Int }.getOrDefault(-1)

    /** "Play on this screen" on the handheld: TV mode off, and the app comes back now, mid-game too. */
    fun playOnHandheld() {
        enabled.value = false
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(PREF_ENABLED, false).apply() }
        val activity = MainActivityRuntime.instance ?: return
        handler.post {
            if (activityDisplayId(activity) != Display.DEFAULT_DISPLAY) moveAppTo(activity, Display.DEFAULT_DISPLAY)
            else apply(activity)
        }
    }

    /**
     * A TV or monitor someone can see: one on a cable (HDMI, USB-C) or a Wi-Fi display. Not one
     * built into the device: ARMSX2 runs on dual-screen handhelds (AYN Thor, Retroid's add-on
     * screen) whose second panel is a presentation display too, and that one belongs to the
     * second-screen panel (SecondScreen). Not a virtual display either (screen recording, an app's
     * floating window, the developer option that simulates a second display): those are
     * presentation displays too, and moving ARMSX2 there hid it (ARMSX3 #409). Android has no
     * public display type, so the hidden one is asked; where it can't be read, a display that
     * reports a product (a real device) counts.
     */
    fun isTv(display: Display): Boolean {
        if (display.flags and Display.FLAG_PRIVATE != 0) return false
        return when (typeOf(display)) {
            2, 3 -> true
            -1 -> android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.S && display.deviceProductInfo != null
            else -> false
        }
    }

    private fun start(activity: Activity, display: Display) {
        appContext = activity.applicationContext
        runCatching {
            // The second-screen panel would take the same display.
            com.armsx2.SecondScreen.detach()
            val screen = Screen(activity, display)
            screen.showGame()
            presentation = screen
            active.value = true
            AynClocks.refresh()
            android.util.Log.i("ARMSX2", "TV mode: game on display ${display.displayId} (${display.name}, ${display.mode.physicalWidth}x${display.mode.physicalHeight} @ ${display.mode.refreshRate} Hz)")
        }.onFailure { e ->
            android.util.Log.w("ARMSX2", "TV mode: could not show on display ${display.displayId}: ${e.message}")
            presentation?.closeGame()
            presentation = null
            active.value = false
        }
    }

    private fun stop() {
        val screen = presentation ?: return
        presentation = null
        active.value = false
        AynClocks.refresh()
        screen.closeGame()
        handler.post {
            // The second-screen panel may have the display again, if it is turned on.
            appContext?.let { runCatching { com.armsx2.SecondScreen.attach(it) } }
        }
        android.util.Log.i("ARMSX2", "TV mode: game back on the handheld")
    }

    internal class Screen(activity: Activity, display: Display) : Presentation(activity, display) {
        private val surface = EmulationSurface(context, isTv = true)

        fun showGame() {
            // The first surface callback can arrive during show().
            EmulationSurface.showOn(surface)
            try {
                show()
                surface.setGameActive(true)
            } catch (e: Exception) {
                closeGame()
                throw e
            }
        }

        fun closeGame() {
            // Queue the handheld's surface before dismissing the window the game was using.
            EmulationSurface.returnFrom(surface)
            runCatching { surface.setGameActive(false) }
            handler.post { runCatching { dismiss() } }
        }

        override fun onCreate(savedInstanceState: Bundle?) {
            super.onCreate(savedInstanceState)
            // Never take the controllers or touches from the handheld's window.
            window?.addFlags(
                WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                    WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE or
                    WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON,
            )
            val root = FrameLayout(context).apply { setBackgroundColor(Color.BLACK) }
            root.addView(
                surface,
                FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT),
            )
            setContentView(root)
        }
    }
}
