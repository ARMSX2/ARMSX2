package com.armsx2

import android.app.Presentation
import android.content.Context
import android.graphics.Color
import android.hardware.display.DisplayManager
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.Display
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.TextView
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.graphics.toArgb
import com.armsx2.config.Settings
import com.armsx2.gamepanel.BarColours
import com.armsx2.gamepanel.BarText
import com.armsx2.gamepanel.GamePanel
import com.armsx2.gamepanel.GamePanelPage
import com.armsx2.gamepanel.GamePanelRules
import com.armsx2.gamepanel.GamePanelSwitch
import com.armsx2.gamepanel.GamePanelView
import com.armsx2.gamepanel.PanelBar
import com.armsx2.i18n.I18n
import com.armsx2.runtime.MainActivityRuntime
import com.armsx2.runtime.TvMode
import com.armsx2.ui.InGameOverlay
import com.armsx2.ui.InGameOverlay.OsdMode
import com.armsx2.ui.achievements.baseSet
import kr.co.iefriends.pcsx2.NativeApp

internal enum class SecondScreenRole { Panel, Game }

internal fun secondScreenActive(
    enabled: Boolean,
    floating: Boolean,
    foreground: Boolean,
    visible: Boolean,
    inGame: Boolean,
): Boolean = enabled && if (floating) (visible && inGame) else foreground

internal fun shouldKeepFloatingOnPause(
    floating: Boolean,
    visible: Boolean,
    floatingShowing: Boolean,
): Boolean = floating && visible && floatingShowing

/** Ensures the startup "missing overlay permission" toast fires at most once until reset or granted. */
internal class FloatingPermissionGate {
    private var warned = false

    fun reset() {
        warned = false
    }

    fun markPrompted() {
        warned = true
    }

    fun onPermissionGranted() {
        warned = false
    }

    fun onMissingPermission(): Boolean {
        if (warned) return false
        warned = true
        return true
    }
}

internal fun secondScreenRoute(
    swap: Boolean, inGame: Boolean, displayId: Int, state: Int, flags: Int, type: Int, hasProduct: Boolean,
): SecondScreenRole? = when {
    !swap || !inGame -> SecondScreenRole.Panel
    state != Display.STATE_ON || flags and Display.FLAG_PRIVATE != 0 -> null
    // Built-in, wired and wireless displays. Some handhelds omit FLAG_PRESENTATION.
    type in 1..3 -> SecondScreenRole.Game
    type == -1 && (displayId == Display.DEFAULT_DISPLAY || hasProduct) -> SecondScreenRole.Game
    else -> null
}

/** The panel can temporarily suppress the game's overlay without changing the player's choice. */
internal class GameOsd(
    private val selected: () -> OsdMode,
    private val show: (OsdMode, Settings?) -> Unit,
) {
    private var onPanel = false

    @Synchronized
    fun route(toPanel: Boolean) {
        if (!toPanel && !onPanel) return
        onPanel = toPanel
        apply()
    }

    // Game startup and the UI can both reapply settings while a display is changing.
    @Synchronized
    fun apply(settings: Settings? = null) {
        val mode = selected()
        show(if (onPanel) OsdMode.Off else mode, settings)
    }
}

/**
 * Utility panel on a SECOND display — Ayn Thor, the Retroid dual-screen add-on, or anything else
 * Android reports as an extra display (requested by Mike22). Shows live stats and the actions you
 * otherwise have to pause the game to reach.
 *
 * ★ Built from plain Views, not Compose, on purpose. A [Presentation] is its own Window with its
 * own decor view, and a ComposeView inside one only works after the ViewTree lifecycle/saved-state
 * owners are attached to that decor view — get it wrong and it throws at inflate time, on hardware
 * almost nobody testing this has. A handful of buttons does not justify that risk.
 *
 * Everything it calls is already thread-safe and already used by the on-screen equivalents, so the
 * panel adds no new emulator surface — it is a second set of buttons for existing actions.
 */
object SecondScreen {

    // Panel palette, taken from the app's LIVE theme.
    //
    // This used to be a hand-written set of neutral greys, on the reasoning that a Presentation
    // sits outside the Compose tree and reading MaterialTheme from a plain View would mean
    // holding a composition alive just to get six colours. The reasoning was right; the
    // conclusion was not. ARMSX2's night theme is BLUE (0xFF0A1C36), so a grey panel was not a
    // neutral choice, it was a different app on the second screen -- which is what "it still
    // looks quite unpleasant... more like stock android instead of armsx2" was describing.
    //
    // ThemeBridge publishes the already-resolved scheme, so there is no composition to hold and
    // no second copy of the theme logic to drift: the panel follows Blue, Purple, OLED, Custom,
    // Material You and the animated RGB mode without knowing any of them exist. The old values
    // stay as the fallback for the window between process start and the first composition.
    private fun themed(
        fallback: Int,
        pick: (androidx.compose.material3.ColorScheme) -> androidx.compose.ui.graphics.Color,
    ): Int = com.armsx2.ui.theme.ThemeBridge.scheme?.let { pick(it).toArgb() } ?: fallback

    /** Scale a colour's RGB toward black, keeping alpha. For the ground gradient. */
    private fun Int.darken(factor: Float): Int {
        val a = this ushr 24 and 0xFF
        val r = ((this shr 16 and 0xFF) * factor).toInt().coerceIn(0, 255)
        val g = ((this shr 8 and 0xFF) * factor).toInt().coerceIn(0, 255)
        val b = ((this and 0xFF) * factor).toInt().coerceIn(0, 255)
        return (a shl 24) or (r shl 16) or (g shl 8) or b
    }

    private val BG_TOP get() = themed(0xFF11151C.toInt()) { it.background }
    private val BG_BOTTOM get() = BG_TOP.darken(0.55f)
    // In PS2 Mode the panel takes PS2 Mode's look instead (Ps2SecondScreen), as ARMSX3's takes the
    // XMB's in XMB mode.
    private fun ps2(): Boolean = com.armsx2.ui.ps2.Ps2SecondScreen.active()
    private val TILE_ACTION get() = if (ps2()) com.armsx2.ui.ps2.Ps2SecondScreen.TILE_ACTION else themed(0xFF1B2331.toInt()) { it.surfaceVariant }
    private val TILE_STAT get() = if (ps2()) com.armsx2.ui.ps2.Ps2SecondScreen.TILE_STAT else themed(0xFF141A23.toInt()) { it.surface }
    private val BORDER get() = if (ps2()) com.armsx2.ui.ps2.Ps2SecondScreen.BORDER else (themed(0xFFFFFFFF.toInt()) { it.outline } and 0x00FFFFFF) or 0x33000000
    private val ACCENT get() = if (ps2()) com.armsx2.ui.ps2.Ps2SecondScreen.ACCENT else themed(0xFF7FB2FF.toInt()) { it.primary }
    private val ACCENT_DIM get() = (ACCENT and 0x00FFFFFF) or 0x55000000
    private val TEXT get() = if (ps2()) com.armsx2.ui.ps2.Ps2SecondScreen.TEXT else themed(0xFFE6EAF0.toInt()) { it.onSurface }
    private val TEXT_DIM get() = if (ps2()) com.armsx2.ui.ps2.Ps2SecondScreen.TEXT_DIM else themed(0xFF9AA0A6.toInt()) { it.onSurfaceVariant }

    // ---- Background choice (requested alongside the restyle) --------------------------------
    /** 0 = the theme's own ground, 1 = the library's backdrop darkened, 2 = solid black. */
    private const val PREF_BACKGROUND = "secondScreen.background"
    const val BG_THEME = 0
    const val BG_LIBRARY = 1
    const val BG_BLACK = 2

    /** A user-supplied image, the fourth choice ("or perhaps an own background"). */
    const val BG_CUSTOM = 3
    private const val PREF_BACKGROUND_URI = "secondScreen.background.uri"

    val background = mutableStateOf(BG_THEME)
    val backgroundUri = mutableStateOf<String?>(null)

    /**
     * Adopt a picked image. Takes the persistable read grant, exactly as the library's own
     * background picker does -- without it the URI works until the process restarts and then
     * silently resolves to nothing, which reads as "my background disappeared".
     */
    fun setBackgroundImage(context: Context, uri: android.net.Uri) {
        runCatching {
            context.contentResolver.takePersistableUriPermission(
                uri, android.content.Intent.FLAG_GRANT_READ_URI_PERMISSION,
            )
        }
        backgroundUri.value = uri.toString()
        runCatching {
            MainActivityRuntime.prefs.edit().putString(PREF_BACKGROUND_URI, uri.toString()).apply()
        }
        setBackground(BG_CUSTOM)
    }

    // ---- Top bar ------------------------------------------------------------------------------
    /** Clock and battery in a slim bar across the top rather than as grid tiles ("much cleaner to
     *  just move the time and battery into a top bar similar to the ayn thors menu"). On by
     *  default: it is the same information, and it gives the grid back two cells. */
    private const val PREF_TOP_BAR = "secondScreen.topBar"
    val topBar = mutableStateOf(true)

    fun loadTopBar() {
        topBar.value = runCatching {
            MainActivityRuntime.prefs.getBoolean(PREF_TOP_BAR, true)
        }.getOrDefault(true)
    }

    fun setTopBar(on: Boolean) {
        topBar.value = on
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(PREF_TOP_BAR, on).apply() }
        rebuild()
    }

    fun loadBackground() {
        background.value = runCatching {
            MainActivityRuntime.prefs.getInt(PREF_BACKGROUND, BG_THEME)
        }.getOrDefault(BG_THEME).coerceIn(BG_THEME, BG_CUSTOM)
        backgroundUri.value = runCatching {
            MainActivityRuntime.prefs.getString(PREF_BACKGROUND_URI, null)
        }.getOrNull()
    }

    // ---- Thermal polling interval -----------------------------------------------------------
    /** Seconds between sensor reads: 1, 2, 3 or 5. Not "realtime" — these are sysfs reads on the
     *  UI thread, and a temperature that moves slower than a second is not worth the syscalls. */
    private const val PREF_TEMP_INTERVAL = "secondScreen.tempInterval"
    val tempIntervalSec = mutableStateOf(2)

    fun loadTempInterval() {
        tempIntervalSec.value = runCatching {
            MainActivityRuntime.prefs.getInt(PREF_TEMP_INTERVAL, 2)
        }.getOrDefault(2).coerceIn(1, 5)
    }

    fun setTempInterval(seconds: Int) {
        tempIntervalSec.value = seconds.coerceIn(1, 5)
        runCatching {
            MainActivityRuntime.prefs.edit().putInt(PREF_TEMP_INTERVAL, tempIntervalSec.value).apply()
        }
    }

    private fun tempIntervalMs(): Long = tempIntervalSec.value * 1000L

    fun setBackground(value: Int) {
        background.value = value.coerceIn(BG_THEME, BG_CUSTOM)
        runCatching { MainActivityRuntime.prefs.edit().putInt(PREF_BACKGROUND, background.value).apply() }
        rebuild()
    }

    private const val PREF_KEY = "secondScreen.enabled"
    private const val PREF_OSD_KEY = "secondScreen.moveOsd"
    private const val PREF_SWAP = "secondScreen.swap"
    private const val PREF_FLOATING = "secondScreen.floating"
    private const val PREF_FLOATING_KEEP_ASPECT = "secondScreen.floating.keepAspect"
    private const val PREF_FLOATING_X = "secondScreen.floating.x"
    private const val PREF_FLOATING_Y = "secondScreen.floating.y"
    private const val PREF_FLOATING_W = "secondScreen.floating.w"
    private const val PREF_FLOATING_H = "secondScreen.floating.h"
    private const val PREF_FLOATING_ZOOM = "secondScreen.floating.zoom"
    private const val TICK_MS = 500L
    /** As often as the emulator takes a sample of a game's gauges. */
    private const val GAUGES_TICK_MS = 50L

    /** Move the performance OSD off the game and onto this panel while it is showing (Shane [TDD]:
     *  "OSD down there instead of up top"). Uses the LIVE-only flag apply, so the user's saved
     *  per-stat OSD selection is never overwritten — it is restored the moment the panel goes away. */
    val moveOsd = mutableStateOf(true)

    fun setMoveOsd(value: Boolean) {
        moveOsd.value = value
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(PREF_OSD_KEY, value).apply() }
        applyOsdRouting()
    }

    /** Suppress the on-game OSD while the panel is up; restore the user's own flags when it isn't. */
    private fun applyOsdRouting() {
        runCatching { InGameOverlay.gameOsd.route(toPanel = moveOsd.value && isUp) }
    }

    /** User toggle (App settings). Default OFF — dual-screen owners turn it on themselves, and it
     *  should never surprise someone who plugs into a TV or casts (asked for by Shane [TDD]). The
     *  setup wizard offers it on a page of its own where there is a second display, and only moving
     *  on from that page sets it. */
    val enabled = mutableStateOf(false)

    /** What the user has set, or null when they never have. */
    val choice: Boolean?
        get() = runCatching {
            MainActivityRuntime.prefs.run { if (contains(PREF_KEY)) getBoolean(PREF_KEY, false) else null }
        }.getOrNull()

    /** Swap screens: while a game is up it is drawn on the second display, and the panel on the main screen. */
    val swap = mutableStateOf(false)

    /** Show the second-screen panel as a draggable, resizable floating overlay on the main screen. */
    val floating = mutableStateOf(false)
    val floatingKeepAspect = mutableStateOf(true)
    val floatingZoom = mutableStateOf(FloatingSecondScreenGeometry.DEFAULT_ZOOM)
    private val floatingPermissionGate = FloatingPermissionGate()

    fun setFloating(context: Context, value: Boolean) {
        if (floating.value == value && (!value || floatingWindow?.isShowing == true)) return
        floating.value = value
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(PREF_FLOATING, value).apply() }
        if (value && !android.provider.Settings.canDrawOverlays(context)) {
            floatingPermissionGate.markPrompted()
            com.armsx2.ui.ps2.ps2Toast(context, I18n.get("secondScreen.floating.permission"), long = true)
            runCatching {
                val intent = android.content.Intent(
                    android.provider.Settings.ACTION_MANAGE_OVERLAY_PERMISSION,
                    android.net.Uri.parse("package:${context.packageName}"),
                ).addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK)
                context.startActivity(intent)
            }
            detach()
            return
        }
        if (enabled.value && foreground) {
            detach()
            refresh(context)
        }
    }

    fun setFloatingKeepAspect(value: Boolean) {
        if (floatingKeepAspect.value == value) return
        floatingKeepAspect.value = value
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(PREF_FLOATING_KEEP_ASPECT, value).apply() }
        embeddedPanel?.setStretch(!value)
        floatingWindow?.setKeepAspect(value)
    }

    internal fun saveFloatingZoom(zoom: Float) {
        val clamped = FloatingSecondScreenGeometry.clampZoom(zoom)
        floatingZoom.value = clamped
        runCatching {
            MainActivityRuntime.prefs.edit().putFloat(PREF_FLOATING_ZOOM, clamped).apply()
        }
    }

    internal fun loadFloatingBounds(): FloatingRect? = runCatching {
        val prefs = MainActivityRuntime.prefs
        if (!prefs.contains(PREF_FLOATING_W) || !prefs.contains(PREF_FLOATING_H)) return@runCatching null
        val w = prefs.getFloat(PREF_FLOATING_W, 0f)
        val h = prefs.getFloat(PREF_FLOATING_H, 0f)
        if (w <= 0f || h <= 0f) return@runCatching null
        FloatingRect(
            x = prefs.getFloat(PREF_FLOATING_X, 0f),
            y = prefs.getFloat(PREF_FLOATING_Y, 0f),
            width = w,
            height = h,
        )
    }.getOrNull()

    internal fun saveFloatingBounds(rect: FloatingRect) {
        runCatching {
            MainActivityRuntime.prefs.edit()
                .putFloat(PREF_FLOATING_X, rect.x)
                .putFloat(PREF_FLOATING_Y, rect.y)
                .putFloat(PREF_FLOATING_W, rect.width)
                .putFloat(PREF_FLOATING_H, rect.height)
                .apply()
        }
    }

    fun setSwap(context: Context, value: Boolean, hotkey: Boolean = false): Boolean {
        val error = when {
            !enabled.value -> "secondScreen.swap.disabled"
            floating.value -> "secondScreen.swap.floating"
            hotkey && !inGame -> "secondScreen.swap.noGame"
            inGame && (TvMode.active.value || TvMode.appOnTv) -> "secondScreen.swap.tv"
            hotkey && !isUp -> "secondScreen.swap.unavailable"
            inGame && !trySwap(context, value) -> "secondScreen.swap.unavailable"
            else -> null
        }
        if (error != null) {
            com.armsx2.ui.ps2.ps2Toast(context, I18n.get(error), long = false)
            return false
        }
        swap.value = value
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(PREF_SWAP, value).apply() }
        return true
    }

    private fun trySwap(context: Context, value: Boolean): Boolean {
        if (!foreground) return false
        val target = freeDisplay(context, value) ?: return false
        return runCatching { show(context, target) }.onFailure {
            // Restore the previous arrangement if Android refused the new window.
            refresh(context)
        }.isSuccess
    }

    /** The panel's views while the screens are swapped, for the activity to show under its menus. */
    val mainScreenPanel = mutableStateOf<View?>(null)
    private var floatingWindow: FloatingSecondScreenWindow? = null
    private var gameScreen: TvMode.Screen? = null
    private var inGame = false

    fun setInGame(context: Context, value: Boolean) {
        if (inGame == value) return
        inGame = value
        if (swap.value || floating.value) refresh(context)
    }

    private val isUp get() = gameScreen != null || presentation?.isShowing == true || floatingWindow?.isShowing == true

    private var presentation: PanelWindow? = null
    private var embeddedPanel: Panel? = null
    private var listener: DisplayManager.DisplayListener? = null
    private val handler = Handler(Looper.getMainLooper())

    fun load() {
        floatingPermissionGate.reset()
        enabled.value = choice ?: false
        runCatching {
            moveOsd.value = MainActivityRuntime.prefs.getBoolean(PREF_OSD_KEY, true)
            swap.value = MainActivityRuntime.prefs.getBoolean(PREF_SWAP, false)
            floating.value = MainActivityRuntime.prefs.getBoolean(PREF_FLOATING, false)
            floatingKeepAspect.value = MainActivityRuntime.prefs.getBoolean(PREF_FLOATING_KEEP_ASPECT, true)
            floatingZoom.value = FloatingSecondScreenGeometry.clampZoom(
                MainActivityRuntime.prefs.getFloat(PREF_FLOATING_ZOOM, FloatingSecondScreenGeometry.DEFAULT_ZOOM),
            )
        }
        runCatching { GamePanel.loadPreferences() }
        loadBackground()
        loadTempInterval()
        loadTopBar()
        loadIgnoredDisplays()
    }

    fun set(context: Context, value: Boolean) {
        if (value) floatingPermissionGate.reset()
        enabled.value = value
        runCatching { MainActivityRuntime.prefs.edit().putBoolean(PREF_KEY, value).apply() }
        if (value) attach(context) else detach()
    }

    /** Shows the panel, or takes it down, without setting anything. [endTryOut] goes back to what is set. */
    fun tryOut(context: Context, value: Boolean) {
        enabled.value = value
        if (value) attach(context) else detach()
    }

    fun endTryOut(context: Context) = tryOut(context, choice ?: false)

    /** Whether ARMSX2 is in the foreground. A Presentation belongs to the app's window token but
     *  is NOT torn down when the activity stops, so the panel stayed up on the second display while
     *  the user was off doing something else entirely — reported, and it also meant a stale FPS
     *  reading sitting on screen. Driven from the activity's onResume/onPause. */
    @Volatile private var foreground: Boolean = true
    /** Whether ARMSX2 is visible on screen (between onStart and onStop), even if a split-screen or
     *  pop-up app has focus. Used to keep the floating overlay up while ARMSX2 stays visible, and
     *  hide it when ARMSX2 is minimized. */
    @Volatile private var visible: Boolean = true

    private val isActive get() = secondScreenActive(enabled.value, floating.value, foreground, visible, inGame)

    fun setVisible(context: Context, value: Boolean) {
        val changed = visible != value
        visible = value
        if (value) {
            if (floating.value && enabled.value && inGame) attach(context)
        } else if (changed && floatingWindow?.isShowing == true) {
            detach()
        }
    }

    fun setForeground(context: Context, value: Boolean) {
        val changed = foreground != value
        foreground = value
        // Re-attach on EVERY resume, not only on a foreground change: the activity can come back
        // on a different display than it left on (dual-screen handhelds let you move the app),
        // and refresh() is the only thing that re-picks the target. Idempotent — a panel already
        // on the right display is left alone. Detach still only fires on a real change.
        if (value) attach(context) else if (changed) {
            if (!shouldKeepFloatingOnPause(floating.value, visible, floatingWindow?.isShowing == true)) detach()
        }
    }

    /** Start watching for a second display and show the panel on one if present. */
    fun attach(context: Context) {
        if (enabled.value && floating.value && visible &&
            !android.provider.Settings.canDrawOverlays(context.applicationContext) &&
            floatingPermissionGate.onMissingPermission()
        ) {
            com.armsx2.ui.ps2.ps2Toast(
                context.applicationContext,
                I18n.get("secondScreen.floating.permissionMissing"),
                long = true,
            )
        }
        if (!isActive) return
        if (listener == null) {
            val app = context.applicationContext
            listener = watchDisplays(app) { if (isActive) refresh(app) }
        }
        refresh(context)
    }

    /** Calls [changed] whenever a display comes or goes, until [unwatchDisplays] is given what this returns. */
    fun watchDisplays(context: Context, changed: () -> Unit): DisplayManager.DisplayListener? {
        val dm = context.getSystemService(Context.DISPLAY_SERVICE) as? DisplayManager ?: return null
        val l = object : DisplayManager.DisplayListener {
            override fun onDisplayAdded(displayId: Int) = changed()
            override fun onDisplayRemoved(displayId: Int) = changed()
            override fun onDisplayChanged(displayId: Int) = changed()
        }
        return runCatching { dm.registerDisplayListener(l, handler) }.map { l }.getOrNull()
    }

    fun unwatchDisplays(context: Context, l: DisplayManager.DisplayListener) {
        val dm = context.getSystemService(Context.DISPLAY_SERVICE) as? DisplayManager
        runCatching { dm?.unregisterDisplayListener(l) }
    }

    /** An edit to the panel must leave the game's window and surface alone. */
    fun rebuild() {
        if (!isUp) return
        val activity = MainActivityRuntime.instance ?: return
        val fw = floatingWindow
        if (fw != null && fw.isShowing) {
            val panel = Panel(
                activity.applicationContext,
                panelDisplay = null,
                showMenuButton = false,
                stretchGauges = !floatingKeepAspect.value,
            )
            embeddedPanel?.stopTicking()
            embeddedPanel = panel
            fw.setContent(panel.build())
            panel.startTicking()
            return
        }
        if (gameScreen != null) {
            val panel = Panel(activity)
            showEmbedded(panel, panel.build())
            return
        }
        detach()
        attach(activity.applicationContext)
    }

    private fun showFloating(context: Context) {
        if (floatingWindow?.isShowing == true) return
        val appContext = context.applicationContext
        if (!android.provider.Settings.canDrawOverlays(appContext)) {
            if (floatingPermissionGate.onMissingPermission()) {
                com.armsx2.ui.ps2.ps2Toast(appContext, I18n.get("secondScreen.floating.permissionMissing"), long = true)
            }
            return
        }
        floatingPermissionGate.onPermissionGranted()
        detach()
        val panel = Panel(
            appContext,
            panelDisplay = null,
            showMenuButton = false,
            stretchGauges = !floatingKeepAspect.value,
        )
        val win = FloatingSecondScreenWindow(
            context = appContext,
            initialKeepAspect = floatingKeepAspect.value,
            initialZoom = floatingZoom.value,
            initialContent = panel.build(),
        )
        runCatching { win.show() }.onFailure {
            runCatching { win.dismiss() }
            return
        }
        embeddedPanel = panel
        floatingWindow = win
        panel.startTicking()
        applyOsdRouting()
    }

    private fun showEmbedded(panel: Panel, views: View) {
        embeddedPanel?.stopTicking()
        embeddedPanel = panel
        mainScreenPanel.value = views
        panel.startTicking()
    }

    fun detach() {
        embeddedPanel?.stopTicking()
        embeddedPanel = null
        runCatching { presentation?.dismiss() }
        presentation = null
        mainScreenPanel.value = null
        runCatching { floatingWindow?.dismiss() }
        floatingWindow = null
        gameScreen?.let { screen ->
            gameScreen = null
            screen.closeGame()
        }
        // Hand the OSD back to the game screen the moment the panel is gone.
        applyOsdRouting()
        // The game's gauges and pictures outlive a panel that is only built again, or down while the
        // app is in the background. They go when no panel has taken this one's place.
        handler.post { if (!isUp && foreground) GamePanel.forget() }
    }

    /** Fully release (activity destroy). */
    fun release(context: Context) {
        detach()
        GamePanel.forget()
        listener?.let { l ->
            unwatchDisplays(context, l)
        }
        listener = null
    }

    /** The display ARMSX2 itself is on right now.
     *
     *  ★ NOT [Display.DEFAULT_DISPLAY]. On a dual-screen handheld the user can start (or move)
     *  ARMSX2 onto the second panel, and the whole notion of "the other display" inverts: the
     *  built-in one becomes the free display and the second one is where the game is. Anchoring
     *  on DEFAULT_DISPLAY put the panel on top of the running game whenever the app launched on
     *  the second screen — the panel covered the very thing it reports on.
     *
     *  Read from the Activity, not the app context: only a visual context knows which display it
     *  is being shown on. Falls back to DEFAULT_DISPLAY, which is right for the ordinary case of
     *  the app on the built-in panel. */
    private fun hostDisplayId(context: Context): Int {
        var current: Context? = context
        while (current is android.content.ContextWrapper) {
            if (current is android.app.Activity) break
            current = current.baseContext
        }
        val activity = current as? android.app.Activity
            ?: MainActivityRuntime.instance
            ?: return Display.DEFAULT_DISPLAY
        @Suppress("DEPRECATION")
        return runCatching {
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.R)
                activity.display?.displayId
            else
                activity.windowManager?.defaultDisplay?.displayId
        }.getOrNull() ?: Display.DEFAULT_DISPLAY
    }

    // ---- Per-display opt-out ------------------------------------------------------------------
    /**
     * Displays the user has told the panel to stay off.
     *
     * "The second screen also still appears on the external monitor when connected via usbc"
     * (NiceRon). By the display-picking rule a USB-C monitor is a perfectly good second display,
     * so this is not a bug to fix but a preference to record -- someone with a dual-screen
     * handheld wants the panel on the bottom screen and NOT on the TV they occasionally plug in,
     * and no rule about internal-vs-external gets that right for everyone. Android does not
     * expose a stable public display type before API 34 either, so guessing would be wrong on
     * old devices as well as on unusual ones.
     *
     * Keyed by NAME rather than displayId: ids are reassigned across replugs, names are not.
     */
    private const val PREF_IGNORED = "secondScreen.ignoredDisplays"
    val ignoredDisplays = mutableStateOf<Set<String>>(emptySet())

    fun loadIgnoredDisplays() {
        ignoredDisplays.value = runCatching {
            MainActivityRuntime.prefs.getStringSet(PREF_IGNORED, emptySet())?.toSet()
        }.getOrNull() ?: emptySet()
    }

    private fun persistIgnored() {
        runCatching {
            MainActivityRuntime.prefs.edit().putStringSet(PREF_IGNORED, ignoredDisplays.value).apply()
        }
    }

    /** Stop using [name] and take the panel down from it now. */
    fun ignoreDisplay(name: String) {
        if (name.isBlank()) return
        ignoredDisplays.value = ignoredDisplays.value + name
        persistIgnored()
        detach()
        MainActivityRuntime.instance?.let { refresh(it.applicationContext) }
    }

    /** Forget every opt-out, so the panel can use any second display again. */
    fun clearIgnoredDisplays() {
        ignoredDisplays.value = emptySet()
        persistIgnored()
        MainActivityRuntime.instance?.let { refresh(it.applicationContext) }
    }

    private data class Target(val display: Display, val role: SecondScreenRole)

    private fun secondaryDisplay(context: Context, swapping: Boolean): Target? {
        val dm = context.getSystemService(Context.DISPLAY_SERVICE) as? DisplayManager ?: return null
        val hostId = hostDisplayId(context)
        val ignored = ignoredDisplays.value
        // A TV or monitor is TV mode's while it is on (TvMode.isTv): the panel keeps to built-in
        // second screens then.
        fun target(d: Display): Target? {
            if (d.displayId == hostId || d.name in ignored) return null
            if (TvMode.enabled.value && TvMode.isTv(d)) return null
            val role = secondScreenRoute(
                swapping, inGame, d.displayId, d.state, d.flags, TvMode.typeOf(d),
                android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.S && d.deviceProductInfo != null,
            ) ?: return null
            return Target(d, role)
        }
        // PRESENTATION category is the one Android intends for this; fall back to "any display the
        // app itself isn't on" because some handhelds don't tag their second panel. Both paths
        // exclude the host — a display can be PRESENTATION-tagged and still be the one showing the
        // game, which is exactly the case that produced the panel-over-the-game report.
        val presentationDisplays = runCatching {
            dm.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION)
        }.getOrNull()
        presentationDisplays?.firstNotNullOfOrNull(::target)?.let { return it }
        return runCatching {
            dm.displays?.firstNotNullOfOrNull(::target)
        }.getOrNull()
    }

    /** The display the panel goes on now, or null when there is none for it. */
    private fun freeDisplay(context: Context, swapping: Boolean = swap.value): Target? {
        // TV mode has the app (or the game) on a TV: the handheld shows the remote screen or the
        // cover, and the panel would sit over it.
        if (com.armsx2.runtime.TvMode.active.value || com.armsx2.runtime.TvMode.appOnTv) return null
        return secondaryDisplay(context, swapping)
    }

    /** Whether there is a second display for the panel, on or off. */
    fun hasDisplay(context: Context): Boolean = freeDisplay(context) != null

    private fun refresh(context: Context, retry: Boolean = false) {
        // A fresh look (a display added, the app back in front) starts the retries below over, and
        // leaves none of an earlier chain waiting.
        if (!retry) {
            handler.removeCallbacks(retryRefresh)
            retries = 0
        }
        if (!isActive) { detach(); return }
        if (floating.value) { showFloating(context); return }
        val target = freeDisplay(context)
        if (target == null) { detach(); return }
        runCatching { show(context, target) }.onFailure { e ->
            // Cold start: the host window isn't visible yet, so the system rejects the panel. Retry.
            // Contributed by LuK1337 (PR #1088). Each wait twice the last, 50 ms to 1.6 s (about three
            // seconds in all), so a slow first frame is still caught without twenty quick tries.
            if (retries < RETRY_MS.size) {
                if (retries == 0) android.util.Log.w("ARMSX2", "second screen panel refused, retrying: ${e.message}")
                retryContext = context.applicationContext
                handler.postDelayed(retryRefresh, RETRY_MS[retries++])
            }
        }.onSuccess { retries = 0 }
    }

    private fun show(context: Context, target: Target) {
        val swapped = target.role == SecondScreenRole.Game
        val current = if (swapped) gameScreen else presentation
        if (current?.isShowing == true && current.display?.displayId == target.display.displayId) return
        detach()
        if (swapped) {
            showSwapped(target.display)
        } else {
            presentation = PanelWindow(context, target.display).also { it.show() }
        }
        applyOsdRouting()
    }

    private fun showSwapped(target: Display) {
        val activity = checkNotNull(MainActivityRuntime.instance)
        val screen = TvMode.Screen(activity, target)
        // Android closes the window by itself when its display goes or changes.
        screen.setOnDismissListener { if (gameScreen === screen) { detach(); refresh(activity) } }
        val panel = Panel(activity)
        val views = panel.build()
        screen.showGame()
        gameScreen = screen
        showEmbedded(panel, views)
    }

    private var retries = 0
    private var retryContext: Context? = null
    private val retryRefresh = Runnable { retryContext?.let { refresh(it, retry = true) } }
    private val RETRY_MS = longArrayOf(50, 100, 200, 400, 800, 1600)

    private class PanelWindow(context: Context, display: Display) : Presentation(context, display) {
        private val panel = Panel(this.context, display)

        override fun onCreate(savedInstanceState: Bundle?) {
            super.onCreate(savedInstanceState)
            setCancelable(false)
            setCanceledOnTouchOutside(false)
            // Tapping the panel must not cancel buttons held on the controller.
            window?.addFlags(android.view.WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE)
            setContentView(panel.build())
        }

        @Deprecated("Dialog.onBackPressed", ReplaceWith(""))
        override fun onBackPressed() = Unit

        override fun show() {
            try {
                super.show()
            } catch (e: Exception) {
                // Android can refuse a window after onStart without calling onStop.
                onStop()
                throw e
            }
        }

        override fun onStart() {
            super.onStart()
            panel.startTicking()
        }

        override fun onStop() {
            panel.stopTicking()
            super.onStop()
        }
    }

    /** A null display means the panel shares the activity with the menus. */
    private class Panel(
        private val context: Context,
        private val panelDisplay: Display? = null,
        private val showMenuButton: Boolean = panelDisplay == null,
        private var stretchGauges: Boolean = false,
    ) {

        private lateinit var stats: TextView
        private lateinit var idleLabel: TextView
        private lateinit var grid: android.widget.GridLayout
        /** Null when the top bar is off; the clock and battery are grid tiles then instead. */
        private var topBarClock: TextView? = null
        private var topBarBattery: TextView? = null

        // A game with gauges (GamePanel) has a second page beside the user's own tiles. For every
        // other game its views are hidden and take no room.
        private lateinit var bar: PanelBar
        private lateinit var barRule: View
        private lateinit var buttonsPage: View
        private lateinit var gaugesPage: GamePanelView
        /** What the bar says between the clock and the page switch: the game's speed, that it is paused, or what it waits for. */
        private lateinit var barStatus: TextView
        private lateinit var pageSwitch: TextView
        private var shownPage: GamePanelPage? = null
        private var shownSwitch: GamePanelSwitch? = null
        private var shownBar: BarColours? = null
        /** The bar's own colours, as the theme or PS2 Mode made them, for every page but a game's gauges. */
        private lateinit var barTexts: Map<TextView, android.content.res.ColorStateList>
        private lateinit var switchTile: android.graphics.drawable.Drawable
        private var dp: Float = 1f
        private val tileViews = HashMap<SecondScreenTile, View>()
        /** Rows that only make sense with a game running; hidden in the library. */
        private val gameRows = mutableListOf<View>()
        private var ticking = false
        /** Built in PS2 Mode's look; and the panel's ground, which PS2 Mode's Color Cycle turns. */
        private val ps2 = ps2()
        private var ground: View? = null
        private val tick = object : Runnable {
            override fun run() {
                if (!ticking) return
                if (ps2() != ps2) {
                    // PS2 Mode came or went (or its letters were read) while it was up: built again in the other look.
                    ticking = false
                    handler.post { rebuild() }
                    return
                }
                updateStats()
                if (ps2) ground?.background?.invalidateSelf()
                handler.postDelayed(this, TICK_MS)
            }
        }
        private val gaugesTick = object : Runnable {
            override fun run() {
                if (!ticking) return
                GamePanel.poll()
                showPage()
                gaugesPage.refresh()
                val soon = GamePanelRules.readsSoon(GamePanel.switch(), GamePanel.paused)
                handler.postDelayed(this, if (soon) GAUGES_TICK_MS else TICK_MS)
            }
        }

        fun build(): View {
            dp = context.resources.displayMetrics.density
            val pad = (dp * 14).toInt()

            // ★ Styled in code, not from a theme/XML. A Presentation gets the *system* dialog
            // theme, not the app's Compose theme, which is why the panel looked like a stock
            // Android dialog dropped onto the second screen (NiceRon: "the current stock Android
            // UI for it really doesn't look good at all"). Painting it here keeps the plain-View
            // build — see the class note on why Compose is not used in a Presentation — while
            // matching the app: dark ground, rounded surface tiles, one accent.
            val rootView = LinearLayout(context).apply {
                orientation = LinearLayout.VERTICAL
                background = panelBackground(context)
                setPadding(pad, pad, pad, pad)
            }
            ground = rootView

            // ---- Top bar: clock left, battery right -------------------------------------------
            // A status strip rather than two grid cells. Same information, but it stops the
            // clock competing for space with the things you actually press, and it gives the
            // panel the shape of a menu instead of a wall of identical boxes.
            topBarClock = if (!topBar.value) null else TextView(context).apply {
                setTextColor(TEXT)
                textSize = 15f
                gravity = Gravity.START
            }
            topBarBattery = if (!topBar.value) null else TextView(context).apply {
                setTextColor(TEXT_DIM)
                textSize = 15f
                gravity = Gravity.END
            }
            barStatus = TextView(context).apply {
                setTextColor(TEXT_DIM)
                textSize = 15f
                gravity = if (topBar.value) Gravity.CENTER else Gravity.START
            }
            pageSwitch = TextView(context).apply {
                styleAsTile(action = true)
                setPadding((dp * 16).toInt(), 0, (dp * 16).toInt(), 0)
                minLines = 1
                maxLines = 1
                minHeight = (dp * 32).toInt()
                setOnClickListener {
                    GamePanel.choose(
                        if (GamePanel.switch() == GamePanelSwitch.ToButtons) GamePanelPage.Buttons else GamePanelPage.Gauges,
                    )
                    updateStats()
                    // Taking a reading at once saves half a second of the other page.
                    handler.removeCallbacks(gaugesTick)
                    handler.post(gaugesTick)
                }
            }
            bar = PanelBar(context, topBarClock, barStatus, topBarBattery, pageSwitch, gap = (dp * 12).toInt())
            if (!showMenuButton) {
                rootView.addView(bar, lp())
            } else {
                // Reserve a real touch target even with the clock hidden or the gauges showing.
                val size = (dp * 48).toInt()
                val menu = TextView(context).apply {
                    styleAsTile(action = true)
                    setPadding(0, 0, 0, 0)
                    minLines = 1
                    maxLines = 1
                    text = "☰"
                    textSize = 20f
                    contentDescription = I18n.get("secondScreen.menu")
                    setOnClickListener { com.armsx2.ui.InGameOverlay.open() }
                }
                val header = LinearLayout(context).apply {
                    gravity = Gravity.CENTER_VERTICAL
                    addView(menu, LinearLayout.LayoutParams(size, size).apply { marginEnd = (dp * 8).toInt() })
                    addView(bar, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
                }
                rootView.addView(header, lp())
            }
            // A hairline under it, so the bar reads as chrome and not as another tile.
            barRule = View(context).apply { setBackgroundColor(BORDER) }
            rootView.addView(
                barRule,
                LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (dp * 1).toInt())
                    .apply { bottomMargin = (dp * 10).toInt() },
            )

            gaugesPage = GamePanelView(context).apply {
                contentDescription = I18n.get("secondScreen.page.gauges")
                stretch = stretchGauges
            }
            rootView.addView(gaugesPage, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f))
            val buttons = LinearLayout(context).apply { orientation = LinearLayout.VERTICAL }
            buttonsPage = buttons
            rootView.addView(buttons, lp())

            stats = TextView(context).apply {
                setTextColor(TEXT_DIM)
                textSize = 13f
                gravity = Gravity.CENTER_HORIZONTAL
                visibility = View.GONE   // the header line only shows if no TITLE tile is placed
            }
            buttons.addView(stats, lp())

            // Shown in the library, where the game actions below would all be dead buttons.
            idleLabel = TextView(context).apply {
                text = I18n.get("secondScreen.noGame")
                setTextColor(TEXT_DIM)
                textSize = 14f
                gravity = Gravity.CENTER_HORIZONTAL
                setPadding(0, pad, 0, pad)
            }
            buttons.addView(idleLabel, lp())

            // The customisable grid. Every tile is one box; the user picks which and in what order
            // (SecondScreenLayout), so this is a single loop rather than hand-placed rows.
            val columns = SecondScreenLayout.columns()
            grid = android.widget.GridLayout(context).apply {
                columnCount = columns
                useDefaultMargins = false
            }
            SecondScreenLayout.tiles().forEach { tile ->
                // The bar owns these two while it is on; leaving them in the grid as well would
                // show the time twice.
                if (topBar.value && (tile == SecondScreenTile.CLOCK || tile == SecondScreenTile.BATTERY))
                    return@forEach
                val view = buildTile(tile) ?: return@forEach
                val fixedH = SecondScreenLayout.tileHeight()
                val params = android.widget.GridLayout.LayoutParams().apply {
                    width = 0
                    // 0 means "as tall as the text needs", which is what the panel always did.
                    //
                    // The cover is the exception: WRAP_CONTENT around an image gives the cell no
                    // definite height, so FIT_CENTER had no box to fit into and the art spilled
                    // past the cell and was clipped. Box art is about 1.4 times as tall as it is
                    // wide, so the cell is given that shape at the column width and the whole
                    // cover then fits inside it.
                    height = when {
                        fixedH > 0 -> (dp * fixedH).toInt()
                        tile == SecondScreenTile.COVER -> {
                            // Sized against the DISPLAY, not the art.
                            //
                            // Giving the cell the cover's own 1.4 ratio at the column width came
                            // out as 869px on a 1080px-tall panel -- one tile taking most of the
                            // screen and shoving everything under it off the bottom. The panel is
                            // landscape; the art is portrait; deriving a height from the width is
                            // the wrong axis entirely.
                            //
                            // FIT_CENTER already guarantees the whole cover is visible in a box
                            // of ANY shape, so the box only has to be a reasonable size. A third
                            // of the panel's height reads as a cover without crowding out the
                            // tiles people actually press, and the tile-height slider overrides
                            // it for anyone who wants it bigger.
                            (context.resources.displayMetrics.heightPixels / 3).coerceAtLeast((dp * 96).toInt())
                        }
                        else -> ViewGroup.LayoutParams.WRAP_CONTENT
                    }
                    columnSpec = android.widget.GridLayout.spec(
                        android.widget.GridLayout.UNDEFINED, 1, 1f,
                    )
                    // Contributed by LuK1337 (PR #1089).
                    rowSpec = android.widget.GridLayout.spec(
                        android.widget.GridLayout.UNDEFINED, android.widget.GridLayout.TOP,
                    )
                    val m = (dp * 4).toInt()
                    setMargins(m, m, m, m)
                }
                grid.addView(view, params)
                // Actions need a VM; read-outs like the clock and battery do not, so only the
                // former are hidden in the library. Hiding the clock too would leave an empty
                // panel that looks broken.
                if (!tile.stat) gameRows += view
                tileViews[tile] = view
            }
            buttons.addView(grid, lp())
            if (ps2) com.armsx2.ui.ps2.Ps2SecondScreen.dress(rootView, dp)

            // Scrollable, because the panel has no say in how tall it gets: the user picks how
            // many tiles are on it and how tall each one is, and a fixed root simply clipped
            // whatever did not fit off the bottom of the display with no indication it was there.
            val scroll = android.widget.ScrollView(context).apply {
                isFillViewport = true
                if (panelDisplay == null) {
                    isFocusable = false
                    descendantFocusability = ViewGroup.FOCUS_BLOCK_DESCENDANTS
                }
                layoutDirection = if (!ps2 && I18n.isRtl) View.LAYOUT_DIRECTION_RTL else View.LAYOUT_DIRECTION_LTR
                addView(rootView, android.widget.FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                ))
            }
            barTexts = listOfNotNull(topBarClock, topBarBattery, barStatus, pageSwitch).associateWith { it.textColors }
            switchTile = pageSwitch.background
            showPage()
            updateStats()
            return scroll
        }

        /** Puts the bar in the colours of a game's gauges, or back in its own. */
        private fun colourBar(game: BarColours?) {
            shownBar = game
            bar.background = if (game == null) null else gaugesPage.groundAbove
            pageSwitch.background = if (game == null) switchTile else tileGround(game.ground, game.accent)
            barTexts.forEach { (view, own) ->
                if (game == null) view.setTextColor(own)
                else view.setTextColor(if (view === pageSwitch) game.accent else game.text)
            }
        }

        /** Shows the page [GamePanel] calls for, and offers the other one in the bar. */
        private fun showPage() {
            val page = GamePanel.page()
            val switch = GamePanel.switch()
            val gauges = page == GamePanelPage.Gauges
            val colours = if (gauges) GamePanel.gauges?.bar else null
            if (colours !== shownBar) colourBar(colours)
            if (page == shownPage && switch == shownSwitch) return
            shownPage = page
            shownSwitch = switch

            gaugesPage.visibility = if (gauges) View.VISIBLE else View.GONE
            buttonsPage.visibility = if (gauges) View.GONE else View.VISIBLE
            // The switch has to be there with the top bar turned off too.
            bar.visibility = if (topBar.value || switch != GamePanelSwitch.Hidden) View.VISIBLE else View.GONE
            barRule.visibility = if (gauges) View.GONE else bar.visibility
            // The panel's margin above the bar is part of the bar, where the switch reaches into it. The gauges go to the
            // edges of the screen, so the margins at the sides are the bar's too then.
            val pad = (dp * 14).toInt()
            val edge = if (gauges) 0 else pad
            ground?.setPadding(edge, if (bar.visibility == View.VISIBLE) 0 else pad, edge, edge)
            bar.setPadding(pad - edge, pad, pad - edge, (dp * 10).toInt())

            bar.show(
                withStatus = switch != GamePanelSwitch.Hidden,
                withSwitch = switch == GamePanelSwitch.ToButtons || switch == GamePanelSwitch.ToGauges,
            )
            pageSwitch.text =
                I18n.get(if (switch == GamePanelSwitch.ToButtons) "secondScreen.page.buttons" else "secondScreen.page.gauges")
            updateBarStatus()
        }

        private fun updateBarStatus() {
            bar.statusText = when {
                shownSwitch == GamePanelSwitch.Waiting -> I18n.get("secondScreen.gauges.waiting")
                shownPage == GamePanelPage.Gauges && GamePanel.paused -> I18n.get("secondScreen.gauges.paused")
                // With the OSD moved here the game's screen shows no speed, and this page has no tiles for it.
                shownPage == GamePanelPage.Gauges && moveOsd.value ->
                    I18n.get("secondScreen.tile.fps") + " " + internalFps() + BarText.GAP + I18n.get("secondScreen.tile.speed") + " " + speed()
                else -> ""
            }
            bar.write()
        }

        /** The OSD's FPS, as it shows it. Contributed by LuK1337 (PR #1092). */
        private fun internalFps(): String {
            val fps = runCatching { NativeApp.getInternalFPS() }.getOrDefault(0f)
            return if (fps < 0f) "N/A" else String.format(java.util.Locale.US, "%.2f", fps)
        }

        /** How fast the game runs against its own full speed. */
        private fun speed(): String {
            val nominal = runCatching { NativeApp.getNominalFrameRate() }.getOrDefault(0f)
            if (nominal <= 1f) return "—"
            return (runCatching { NativeApp.getFPS() }.getOrDefault(0f) / nominal * 100f).toInt().toString() + "%"
        }

        /** One box. Read-out tiles are TextViews refreshed by [updateStats]; action tiles are the
         *  same box with a press effect and a click. Returns null for a macro with nothing
         *  assigned — an empty macro tile is a button that does nothing. */
        private fun buildTile(tile: SecondScreenTile): View? {
            if (tile == SecondScreenTile.NOT_HERE && panelDisplay == null) return null
            macroFor(tile)?.let { id ->
                if (runCatching { com.armsx2.ui.touch.TouchControls.macroCodes(id).isEmpty() }
                        .getOrDefault(true)
                ) return null
                return macroAction(id).styleAsTile(action = true)
            }
            if (tile == SecondScreenTile.COVER) return buildCoverTile()
            if (tile.stat) {
                return TextView(context).styleAsTile(action = false).also {
                    (it as TextView).text = I18n.get(tile.labelKey)
                }
            }
            val label = I18n.get(tile.labelKey)
            return TextView(context).styleAsTile(action = true).also { view ->
                (view as TextView).text = tileFace(tile.icon, label)
                view.setOnClickListener { runCatching { fire(tile) } }
            }
        }

        private fun macroFor(tile: SecondScreenTile) = when (tile) {
            SecondScreenTile.MACRO1 -> com.armsx2.ui.touch.TouchButtonId.MACRO1
            SecondScreenTile.MACRO2 -> com.armsx2.ui.touch.TouchButtonId.MACRO2
            SecondScreenTile.MACRO3 -> com.armsx2.ui.touch.TouchButtonId.MACRO3
            SecondScreenTile.MACRO4 -> com.armsx2.ui.touch.TouchButtonId.MACRO4
            else -> null
        }

        /**
         * The cover art tile: the only tile that is a picture rather than text.
         *
         * Loading goes through the same two sources the library uses -- a user-set custom cover
         * file first, then the fetched cover URL -- so the panel shows whatever the library
         * shows, including a per-game cover the user chose by hand. The URL path uses Coil's
         * ImageLoader directly because a Presentation is plain Views; the file path decodes
         * inline, since it is local and already on disk.
         *
         * Re-resolved on the panel tick rather than once at build, so it follows a game change
         * without the panel being rebuilt.
         */
        private var coverImage: android.widget.ImageView? = null
        private var coverLabel: TextView? = null

        private fun buildCoverTile(): View {
            // A label UNDER the image rather than instead of it. With no game, or before the
            // fetch lands, an empty box is indistinguishable from a broken tile -- and this tile
            // is blank far more often than the text ones, because it depends on a download.
            val label = TextView(context).apply {
                gravity = Gravity.CENTER
                setTextColor(TEXT_DIM)
                textSize = 13f
                maxLines = 3
                text = I18n.get("secondScreen.tile.cover")
            }
            // Title is only a fallback: hidden whenever there is a cover to show.
            // Contributed by LuK1337 (PR #1090).
            val image = object : android.widget.ImageView(context) {
                override fun setImageDrawable(d: android.graphics.drawable.Drawable?) {
                    super.setImageDrawable(d)
                    label.visibility = if (d == null) View.VISIBLE else View.GONE
                }
            }.apply {
                // FIT_CENTER, not CENTER_CROP. Box art is portrait and a grid cell is not, so
                // cropping to fill ate the top and bottom of the cover -- the parts with the
                // logo and the title on them. Fitting shows the whole cover and letterboxes it
                // against the tile background instead.
                scaleType = android.widget.ImageView.ScaleType.FIT_CENTER
            }
            coverImage = image
            coverLabel = label
            return android.widget.FrameLayout(context).apply {
                background = android.graphics.drawable.GradientDrawable().apply {
                    cornerRadius = dp * 14f
                    setColor(TILE_STAT)
                    setStroke((dp * 1f).toInt(), BORDER)
                }
                clipToOutline = true
                outlineProvider = object : android.view.ViewOutlineProvider() {
                    override fun getOutline(v: View, o: android.graphics.Outline) {
                        o.setRoundRect(0, 0, v.width, v.height, dp * 14f)
                    }
                }
                addView(label, android.widget.FrameLayout.LayoutParams(-1, -1))
                addView(image, android.widget.FrameLayout.LayoutParams(-1, -1))
            }
        }

        /** The cover currently shown, so the tick only reloads when the game actually changes. */
        private var coverKey: String? = null

        private fun updateCover() {
            val view = coverImage ?: return
            val game = MainActivityRuntime.currentGame.value
            val key = game?.serial ?: game?.title
            if (key == coverKey) return
            coverKey = key
            // The label says what the tile IS while there is no picture, and what the GAME is
            // once there is a game but no art yet.
            coverLabel?.text = game?.title ?: I18n.get("secondScreen.tile.cover")
            // The last game's cover goes at once: with the title shown only where there is no
            // cover (PR #1090), it would otherwise stand for this game until this one's arrives.
            view.setImageDrawable(null)
            if (game == null) return
            val custom = runCatching { com.armsx2.CustomCovers.fileFor(context, game) }.getOrNull()
            if (custom != null) {
                val bmp = runCatching {
                    android.graphics.BitmapFactory.decodeFile(custom.absolutePath)
                }.getOrNull()
                if (bmp != null) { view.setImageBitmap(bmp); return }
                // Fall through to the URL when a custom cover is set but unreadable.
            }
            val url = game.coverUrl ?: run { view.setImageDrawable(null); return }
            runCatching {
                coil.ImageLoader(context).enqueue(
                    coil.request.ImageRequest.Builder(context)
                        .data(url)
                        .target(
                            onSuccess = { d -> view.setImageDrawable(d) },
                            // Leave the label showing rather than a blank box.
                            onError = { _ -> view.setImageDrawable(null) },
                        )
                        .build(),
                )
            }
        }

        /**
         * A tile's face: the glyph on its own line, larger and in the accent, over the label.
         *
         * Built as a Spannable rather than two stacked TextViews because the grid measures one
         * view per tile, and the two-line shape is what keeps every tile the same height. When a
         * tile has no glyph (the stat tiles) this is just the text, so callers need no branch.
         */
        private fun tileFace(icon: String, label: String): CharSequence {
            if (icon.isEmpty()) return label
            val text = "$icon\n$label"
            return android.text.SpannableString(text).apply {
                setSpan(
                    android.text.style.RelativeSizeSpan(1.55f), 0, icon.length,
                    android.text.Spannable.SPAN_EXCLUSIVE_EXCLUSIVE,
                )
            }
        }

        /**
         * The panel's ground, per the user's choice.
         *
         * The library's backdrop is offered because the panel sits next to the library and
         * looking like a different app was the complaint; it is darkened rather than drawn as-is
         * so tile text stays readable over whatever image is behind it. Solid black is for OLED
         * second screens, where a gradient is just power spent on something nobody asked to see.
         */
        private fun panelBackground(context: Context): android.graphics.drawable.Drawable =
            if (ps2) com.armsx2.ui.ps2.Ps2SecondScreen.Room() else when (background.value) {
                BG_BLACK -> android.graphics.drawable.ColorDrawable(Color.BLACK)
                BG_CUSTOM -> runCatching {
                    val uri = android.net.Uri.parse(backgroundUri.value ?: error("no image"))
                    val art = context.contentResolver.openInputStream(uri).use { stream ->
                        android.graphics.drawable.Drawable.createFromStream(stream, uri.toString())
                    } ?: error("undecodable")
                    // Same scrim as the library backdrop: an arbitrary photo has no contract to
                    // be dark, and tile text has to stay readable over whatever was picked.
                    android.graphics.drawable.LayerDrawable(
                        arrayOf(art, android.graphics.drawable.ColorDrawable(0xB0000000.toInt())),
                    )
                }.getOrElse { themeGround() }
                BG_LIBRARY -> runCatching {
                    // A solid library background (issue #1094) is its colour here too.
                    val art = if (com.armsx2.ui.home.LibraryBackground.solid.value) {
                        val c = com.armsx2.ui.theme.LibraryBackgroundColorPreferences.color.value
                        android.graphics.drawable.ColorDrawable(if (c == 0) com.armsx2.ui.theme.LibraryBackgroundColorPreferences.DefaultDisplayColor else c)
                    } else androidx.core.content.ContextCompat.getDrawable(
                        context, com.armsx2.R.drawable.library_bg_xmb,
                    ) ?: throw IllegalStateException("no backdrop")
                    android.graphics.drawable.LayerDrawable(
                        arrayOf(art, android.graphics.drawable.ColorDrawable(0xB0000000.toInt())),
                    )
                }.getOrElse { themeGround() }
                else -> themeGround()
            }

        private fun themeGround(): android.graphics.drawable.Drawable =
            android.graphics.drawable.GradientDrawable(
                android.graphics.drawable.GradientDrawable.Orientation.TOP_BOTTOM,
                intArrayOf(BG_TOP, BG_BOTTOM),
            )

        /** A rounded surface with a hairline border. */
        private fun tileGround(fill: Int, edge: Int) = android.graphics.drawable.GradientDrawable().apply {
            cornerRadius = dp * 14f
            setColor(fill)
            setStroke((dp * 1f).toInt(), edge)
        }

        /** Common tile chrome: rounded surface, hairline border, centred text. */
        private fun View.styleAsTile(action: Boolean): View = apply {
            background = tileGround(if (action) TILE_ACTION else TILE_STAT, if (action) ACCENT_DIM else BORDER)
            val h = (dp * 10).toInt()
            val v = (dp * 14).toInt()
            setPadding(h, v, h, v)
            if (this is TextView) {
                gravity = Gravity.CENTER
                setTextColor(if (action) ACCENT else TEXT)
                textSize = 14f
                // ALWAYS two lines, not just at most two. An active tile appends a state line
                // ("\n❚❚" on Pause, likewise Fast Forward), so with maxLines alone a tile grew
                // the moment you used it and the row went ragged. Reserving the second line makes
                // every tile the same height whether or not it is currently showing state, and it
                // scales with the text size instead of being pinned to a magic dp value.
                minLines = 2
                maxLines = 2
                if (this is Button) isAllCaps = false
            }
            if (action) isClickable = true
        }

        /** What an action tile does. Kept in one place so the tile list stays declarative. */
        private fun fire(tile: SecondScreenTile) {
            when (tile) {
                SecondScreenTile.SAVE -> MainActivityRuntime.instance?.saveState()
                SecondScreenTile.LOAD -> MainActivityRuntime.instance?.loadState()
                SecondScreenTile.FAST_FORWARD -> MainActivityRuntime.instance?.toggleFastForward()
                SecondScreenTile.PAUSE ->
                    if (MainActivityRuntime.eState.value == EmuState.PAUSED) {
                        MainActivityRuntime.resume()
                    } else {
                        // Mark it deliberate FIRST. This is the only pause that leaves the game
                        // uncovered, and the stuck-paused backstop resumes exactly that state
                        // unless it is told the user meant it. resume() clears the flag.
                        MainActivityRuntime.userHeldPause.value = true
                        MainActivityRuntime.pause()
                    }
                // The panel knows its own display; the settings screen does not.
                SecondScreenTile.NOT_HERE -> ignoreDisplay(panelDisplay?.name.orEmpty())
                SecondScreenTile.SCREENSHOT ->
                    MainActivityRuntime.instance?.applicationContext?.let { Screenshots.capture(it) }
                SecondScreenTile.ASPECT -> {
                    // Cycles the nine display modes the in-game menu offers, through the same
                    // save path, so it lands in the same scope (per-game when the game has one).
                    com.armsx2.ui.InGameOverlay.changeRunningGame {
                        it.copy(output = it.output.copy(aspectRatio = (it.output.aspectRatio + 1) % 9))
                    }
                }
                SecondScreenTile.SLOT ->
                    MainActivityRuntime.cycleQuickSlot(1)
                SecondScreenTile.HIDE ->
                    MainActivityRuntime.instance?.let { SecondScreen.set(it.applicationContext, false) }
                else -> Unit
            }
            // Reflect the new state immediately rather than at the next 500ms tick — a tile that
            // updates half a second after the tap reads as a missed press.
            updateStats()
        }

        /** A macro button: press fires every assigned pad button (honouring its turbo Frequency),
         *  release drops them — the same fireMacro path the on-screen macro widget uses. */
        private fun macroAction(id: com.armsx2.ui.touch.TouchButtonId): View =
            Button(context).apply {
                text = id.label
                isAllCaps = false
                setOnTouchListener { v, ev ->
                    when (ev.actionMasked) {
                        android.view.MotionEvent.ACTION_DOWN -> {
                            runCatching {
                                com.armsx2.ui.touch.TouchControls.fireMacro(id, "secondScreen", true) { code, pressed, owner, range ->
                                    com.armsx2.ui.touch.TouchControls.outputs.set(owner, 0, code, pressed, range)
                                }
                            }
                            v.isPressed = true
                        }
                        android.view.MotionEvent.ACTION_UP,
                        android.view.MotionEvent.ACTION_CANCEL -> {
                            runCatching {
                                com.armsx2.ui.touch.TouchControls.fireMacro(id, "secondScreen", false) { code, pressed, owner, range ->
                                    com.armsx2.ui.touch.TouchControls.outputs.set(owner, 0, code, pressed, range)
                                }
                            }
                            v.isPressed = false
                            v.performClick()
                        }
                    }
                    true
                }
            }

        private fun lp() = LinearLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT,
        )

        // MATCH_PARENT height, not WRAP_CONTENT: inside a horizontal row this stretches every
        // tile to the tallest in that row, so any residual difference (a Button's built-in
        // padding against a TextView's) is absorbed rather than showing as a ragged edge.
        private fun rowLp() = LinearLayout.LayoutParams(
            0, ViewGroup.LayoutParams.MATCH_PARENT, 1f,
        )

        private fun action(label: String, onClick: () -> Unit): View =
            Button(context).apply {
                text = label
                isAllCaps = false
                setOnClickListener { runCatching { onClick() } }
            }

        private fun updateStats() {
            // In the library there is no VM, so save/load/pause/FF/screenshot and the macros are
            // all dead buttons — hide them and say so rather than showing controls that do nothing.
            val inGame = MainActivityRuntime.eState.value == EmuState.RUNNING ||
                MainActivityRuntime.eState.value == EmuState.PAUSED
            gameRows.forEach { it.visibility = if (inGame) View.VISIBLE else View.GONE }
            idleLabel.visibility = if (inGame) View.GONE else View.VISIBLE

            val title = MainActivityRuntime.currentGame.value?.title.orEmpty()
            // Thermals are file reads, so they run on their own interval rather than on every
            // panel tick — that interval IS the mitigation Cotcho asked about. Cheap to call:
            // Thermals.poll returns immediately until the interval is up.
            runCatching { Thermals.poll(context, tempIntervalMs()) }
            // ONLY with a VM. getAchievementsJSON is VM-scoped -- the native side calls
            // Achievements::GetAchievementsAsJSON() with no guard, and with no game loaded that
            // dereferences null and takes the process down. The panel ticks whether or not a game
            // is running, so calling it unconditionally crashed the app the moment the panel
            // appeared. runCatching is no help here: a SIGSEGV is not a Throwable.
            if (MainActivityRuntime.eState.value == EmuState.RUNNING ||
                MainActivityRuntime.eState.value == EmuState.PAUSED
            ) {
                runCatching { trackAchievements() }
            } else {
                raItems = emptyList()
                raBase = emptyList()
            }

            // Read charge straight from BatteryManager rather than plumbing state over from the
            // main-display status cluster — this panel ticks on its own and the call is cheap.
            val battery = runCatching {
                (context.getSystemService(Context.BATTERY_SERVICE) as? android.os.BatteryManager)
                    ?.getIntProperty(android.os.BatteryManager.BATTERY_PROPERTY_CAPACITY) ?: -1
            }.getOrDefault(-1)
            // Charging state, so the icon can show a bolt rather than a misleading empty cell.
            val charging = runCatching {
                val bm = context.getSystemService(Context.BATTERY_SERVICE) as? android.os.BatteryManager
                bm?.isCharging == true
            }.getOrDefault(false)
            val clock = java.text.SimpleDateFormat("HH:mm", java.util.Locale.getDefault())
                .format(java.util.Date(System.currentTimeMillis()))

            // The bar, when it is the one showing these. Temps ride along on the right when the
            // user has them, because that is where a status strip is read from.
            topBarClock?.text = clock
            bar.batteryText = buildString {
                val t = Thermals.format(Thermals.cpu)
                if (t != null) append("CPU $t" + BarText.GAP)
                if (battery >= 0) append(batteryIcon(battery, charging)).append(" ").append(battery).append("%")
            }

            updateBarStatus()

            tileViews.forEach { (tile, view) ->
                val text: CharSequence? = when (tile) {
                    SecondScreenTile.TITLE -> title.ifBlank { I18n.get("secondScreen.tile.title") }
                    // FPS is meaningless with no VM — the reading would just sit at the last value.
                    SecondScreenTile.FPS -> "FPS\n" + if (inGame) internalFps() else "—"
                    SecondScreenTile.SPEED -> "SPEED\n" + if (inGame) speed() else "—"
                    SecondScreenTile.BATTERY ->
                        if (battery >= 0) batteryIcon(battery, charging) + "\n" + battery + "%" else null
                    SecondScreenTile.CLOCK -> clock
                    SecondScreenTile.VPS ->
                        if (inGame) "VPS\n" + runCatching { NativeApp.getVPS() }.getOrDefault(0f).toInt()
                        else "VPS\n—"
                    SecondScreenTile.CPU_LOAD ->
                        if (inGame) "EE\n" + runCatching { NativeApp.getCpuThreadUsage() }.getOrDefault(0f).toInt() + "%"
                        else "EE\n—"
                    SecondScreenTile.GS_LOAD ->
                        if (inGame) "GS\n" + runCatching { NativeApp.getGsThreadUsage() }.getOrDefault(0f).toInt() + "%"
                        else "GS\n—"
                    SecondScreenTile.GPU_LOAD ->
                        if (inGame) "GPU\n" + runCatching { NativeApp.getGpuUsage() }.getOrDefault(0f).toInt() + "%"
                        else "GPU\n—"
                    SecondScreenTile.FRAME_TIME ->
                        if (inGame) "FRAME\n" + String.format(
                            java.util.Locale.US, "%.1f", runCatching { NativeApp.getAverageFrameTime() }.getOrDefault(0f),
                        ) + "ms"
                        else "FRAME\n—"
                    SecondScreenTile.CPU_TEMP -> "CPU\n" + (Thermals.format(Thermals.cpu) ?: "—")
                    SecondScreenTile.GPU_TEMP -> "GPU\n" + (Thermals.format(Thermals.gpu) ?: "—")
                    SecondScreenTile.BATTERY_TEMP -> "BATT\n" + (Thermals.format(Thermals.battery) ?: "—")
                    SecondScreenTile.ACHIEVEMENTS -> achievementSummary()
                    // The picture tile updates itself; the when only produces text.
                    SecondScreenTile.COVER -> { updateCover(); null }
                    SecondScreenTile.RA_POINTS -> raPoints()
                    SecondScreenTile.RA_RECENT ->
                        I18n.get(tile.labelKey) + "\n" + (lastUnlock ?: "—")
                    // RetroAchievements' own description of where you are in the game. It is the
                    // one line that says something a number cannot.
                    SecondScreenTile.RICH_PRESENCE ->
                        (if (inGame) runCatching { NativeApp.getRichPresence() }.getOrDefault("") else "")
                            .ifBlank { null } ?: (I18n.get(tile.labelKey) + "\n—")
                    // Action tiles that carry state show it, so the panel reads as a status
                    // display and not just a remote control.
                    // State is carried by the GLYPH, not by an extra line. Appending one was
                    // what made an active tile taller than its neighbours.
                    SecondScreenTile.FAST_FORWARD -> tileFace(
                        if (runCatching { MainActivityRuntime.isFastForwardActive() }.getOrDefault(false))
                            "▶▶▶" else tile.icon,
                        I18n.get(tile.labelKey),
                    )
                    // Shows what the tap will DO: ▶ while paused, ❚❚ while running.
                    SecondScreenTile.PAUSE -> tileFace(
                        if (MainActivityRuntime.eState.value == EmuState.PAUSED) "▶" else tile.icon,
                        I18n.get(tile.labelKey),
                    )
                    SecondScreenTile.SLOT ->
                        tileFace(tile.icon, if (MainActivityRuntime.rotateQuickStates.value) I18n.get("savestate.quick.rotateChoice")
                            else (MainActivityRuntime.currentSaveSlot.intValue + 1).toString())
                    SecondScreenTile.ASPECT -> tileFace(
                        tile.icon,
                        aspectLabel(com.armsx2.ui.InGameOverlay.runningSettings().output.aspectRatio),
                    )
                    else -> null
                }
                if (text != null && view is TextView) view.text = text
            }

            // Header line, only when the user has no TITLE tile placed — otherwise the game name
            // would appear twice.
            if (SecondScreenTile.TITLE in SecondScreenLayout.tiles() || title.isBlank()) {
                stats.visibility = View.GONE
            } else {
                stats.visibility = View.VISIBLE
                stats.text = title
            }
        }

        /** "12/40  ·  Last: <title>" — the collection at a glance plus whatever unlocked most
         *  recently THIS SESSION. RetroAchievements' own snapshot carries no unlock timestamp, so
         *  "recent" is tracked by watching the locked→unlocked edge on the panel's own tick rather
         *  than invented from list order. */
        /**
         * This tick's achievements, parsed ONCE.
         *
         * Three tiles read this now, and each used to parse the JSON for itself -- so placing all
         * three meant three parses of the same string every tick, for identical results.
         */
        private var raItems: List<com.armsx2.ui.achievements.AchievementItem> = emptyList()

        /** The game's own set out of [raItems], which the counts use: RetroAchievements counts bonus sets apart. */
        private var raBase: List<com.armsx2.ui.achievements.AchievementItem> = emptyList()

        /**
         * Refresh [raItems] and note any new unlock.
         *
         * Called once per tick regardless of which tiles are placed. It used to live inside the
         * Achievements tile's own text builder, which meant the Latest-unlock tile read "—"
         * forever unless the Achievements tile happened to be on the panel as well.
         */
        private fun trackAchievements() {
            val json = runCatching { NativeApp.getAchievementsJSON() }.getOrDefault("")
            raItems = runCatching { com.armsx2.ui.achievements.parseAchievementItems(json) }
                .getOrDefault(emptyList())
            raBase = raItems.baseSet(runCatching { com.armsx2.ui.achievements.parseSubsets(json) }.getOrDefault(emptyList()))
            if (raItems.isEmpty()) return
            val ids = raItems.filter { it.unlocked }.map { it.id }.toSet()
            val fresh = ids - seenUnlocked
            // The first poll of a session seeds the set without announcing: everything already
            // unlocked is not news.
            if (seenUnlocked.isNotEmpty() && fresh.isNotEmpty())
                lastUnlock = raItems.firstOrNull { it.id in fresh }?.title
            seenUnlocked = ids
        }

        /** Earned / total points, which is the figure RA itself leads with. */
        private fun raPoints(): String {
            if (raBase.isEmpty()) return I18n.get("secondScreen.tile.raPoints") + "\n—"
            val earned = raBase.filter { it.unlocked }.sumOf { it.points }
            return I18n.get("secondScreen.tile.raPoints") + "\n$earned/${raBase.sumOf { it.points }}"
        }

        /**
         * Unlocks, split by the mode they were earned in.
         *
         * "12/40" alone does not say whether those were earned in hardcore or casual, which is
         * the distinction RetroAchievements cares most about -- so the counts carry the same
         * marks RA uses. rc_client reports a per-achievement mask: bit 1 softcore, bit 2
         * hardcore, and a hardcore unlock sets both, so the casual figure is deliberately the
         * softcore-ONLY count rather than the total.
         */
        /**
         * Which mode you are in, then how many you have.
         *
         * The first attempt showed a hardcore count and a casual count above the total, which
         * read as three unrelated numbers -- "🏆0" over "0/64" says nothing about which mode is
         * active, and both being zero made it worse. What a glance actually wants is the mode
         * you are playing in and your progress in it, so that is what it says.
         */
        private fun achievementSummary(): String {
            if (raBase.isEmpty()) return I18n.get("secondScreen.tile.achievements") + "\n—"
            val hardcore = runCatching { NativeApp.isHardcoreMode() }.getOrDefault(false)
            val mode = if (hardcore) "🏆 " + I18n.get("secondScreen.ra.hardcore")
            else "🎖 " + I18n.get("secondScreen.ra.casual")
            return mode + "\n" + raBase.count { it.unlocked } + "/" + raBase.size
        }

        /** Session-only: which achievement ids were already unlocked when we last looked. */
        private var seenUnlocked: Set<Int> = emptySet()
        private var lastUnlock: String? = null

        private fun aspectLabel(value: Int): String = when (value) {
            0 -> I18n.get("setup.aspect.stretch")
            1 -> I18n.get("setup.aspect.auto")
            2 -> "4:3"
            3 -> "16:9"
            4 -> "10:7"
            5 -> "21:9"
            6 -> "20:9"
            7 -> "19.5:9"
            else -> "Custom"
        }

        /** A battery ICON that tracks the level, not just a number (asked for on the panel).
         *  Uses the block glyphs rather than an emoji so it renders in the same weight as the
         *  surrounding text on every device, and a bolt while charging. */
        private fun batteryIcon(pct: Int, charging: Boolean): String = when {
            charging -> "⚡\uFE0E" // as a letter in the text's colour: the yellow picture is lost on a yellow bar
            pct >= 80 -> "▰▰▰▰"
            pct >= 60 -> "▰▰▰▱"
            pct >= 40 -> "▰▰▱▱"
            pct >= 20 -> "▰▱▱▱"
            else -> "▱▱▱▱"
        }

        fun setStretch(stretch: Boolean) {
            stretchGauges = stretch
            if (::gaugesPage.isInitialized) gaugesPage.stretch = stretch
        }

        fun startTicking() {
            ticking = true
            handler.post(tick)
            handler.post(gaugesTick)
        }

        fun stopTicking() {
            ticking = false
            handler.removeCallbacks(tick)
            handler.removeCallbacks(gaugesTick)
        }
    }
}
