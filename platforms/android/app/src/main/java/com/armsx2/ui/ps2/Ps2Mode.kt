package com.armsx2.ui.ps2

import android.view.KeyEvent
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.core.content.edit
import com.armsx2.EmuState
import com.armsx2.runtime.MainActivityRuntime
import java.util.concurrent.ConcurrentLinkedQueue

/**
 * PS2 Mode: the library replaced by the PS2's own menu software, rebuilt from the user's BIOS:
 * its boot, the main menu, the Browser and System Configuration, with ARMSX2's settings.
 *
 * Entered from the drawer with the console's boot, and remembered: an app closed in PS2 Mode starts
 * in it again, and the PS2 boot then plays in place of the app's own intro (BootSplashActivity reads
 * [PREF_KEY]).
 */
object Ps2Mode {
    /** In the "ARMSX2" preferences, which BootSplashActivity opens before the runtime exists. */
    const val PREF_KEY = "ps2.mode.active"

    /** PS2 Mode is shown in place of the library. */
    val active = mutableStateOf(false)

    /** Changes on every entry, so the boot plays again. */
    val bootCount = mutableIntStateOf(0)

    /** The boot has played and the main menu is up (set by the scene). Prompts that would hold the
     *  boot (a dialog stops the scene) wait for it: the update offer on launch. */
    val menuShown = androidx.compose.runtime.mutableStateOf(false)

    private var loaded = false

    /** Restore the mode an earlier run was closed in. Once, at startup, before the first frame.
     *  Once per process: TV mode reopens the app in a new window on the TV (and DeX in one on its
     *  monitor), and that window must carry on where it was, not boot the PS2 again. */
    fun load() {
        if (loaded) return
        loaded = true
        val on = MainActivityRuntime.prefs.getBoolean(PREF_KEY, false)
        active.value = on
        if (on) run { bootCount.intValue++; menuShown.value = false }
    }

    /** Into PS2 Mode, boot first. */
    fun enter() {
        Ps2Input.clear()
        // Leaving PS2 Mode lands on the library, wherever it was entered from.
        com.armsx2.navigation.UiNavigator.home()
        active.value = true
        run { bootCount.intValue++; menuShown.value = false }
        MainActivityRuntime.prefs.edit { putBoolean(PREF_KEY, true) }
    }

    /**
     * The BIOS could not be read as a PS2 menu (its scene, or its letters): said, and back to the
     * library, where another BIOS can be chosen, never a black screen with no word of why.
     */
    fun unreadable(context: android.content.Context) {
        if (!active.value) return
        android.widget.Toast.makeText(context.applicationContext, com.armsx2.i18n.I18n.get("ps2.biosUnreadable"), android.widget.Toast.LENGTH_LONG).show()
        exit()
    }

    /** Back to the regular library. */
    fun exit() {
        Ps2Music.stop()
        Ps2Ui.controller.closeAll()
        active.value = false
        com.armsx2.memcard.MemcardCovers.forPs2Mode.value = false
        Ps2Input.clear()
        MainActivityRuntime.prefs.edit { putBoolean(PREF_KEY, false) }
    }
}

/**
 * PS2 Mode's shape: widened to the screen's edges (the scene's camera seeing further to the sides),
 * or the console's own 4:3 with bars at the sides. Browser > Settings and System Configuration.
 */
object Ps2Aspect {
    /** The old on/off for 4:3, read once for a player who chose it before there were three shapes. */
    private const val KEY_43 = "ps2.aspect43"
    private const val KEY = "ps2.aspectMode"

    /** The whole screen, no bars: the rooms and scenes run on under the top bar and the hints and, on a screen taller than 4:3, above and below the BIOS's 448 rows. */
    const val FULL = 0
    /** As the BIOS lays its screens out: widened to the sides, its black strips above and below. */
    const val WIDE = 1
    /** The console's 4:3, black at the sides. */
    const val FOUR_THREE = 2

    val mode = androidx.compose.runtime.mutableIntStateOf(
        runCatching {
            val p = MainActivityRuntime.prefs
            p.getInt(KEY, -1).takeIf { it in FULL..FOUR_THREE } ?: if (p.getBoolean(KEY_43, false)) FOUR_THREE else FULL
        }.getOrDefault(FULL),
    )

    val fourThree: Boolean get() = mode.intValue == FOUR_THREE
    val full: Boolean get() = mode.intValue == FULL

    fun set(value: Int) {
        mode.intValue = value.coerceIn(FULL, FOUR_THREE)
        MainActivityRuntime.prefs.edit { putInt(KEY, mode.intValue) }
    }
}

/** A button press in PS2 terms; the GL thread takes them from [Ps2Input]. */
enum class Ps2Button { UP, DOWN, LEFT, RIGHT, CROSS, CIRCLE, TRIANGLE, SQUARE, START, L1, R1 }

/**
 * Pad and keyboard input for PS2 Mode. The activity offers every key here first; while PS2 Mode is
 * up and no game runs, presses become [Ps2Button]s queued for the menu, and the key goes no further.
 */
object Ps2Input {
    private val queue = ConcurrentLinkedQueue<Ps2Button>()

    fun poll(): Ps2Button? = queue.poll()
    fun clear() = queue.clear()
    fun press(b: Ps2Button) { if (!Ps2Shutdown.running.value) queue.add(b) }

    /** A press from the screen (a hint tapped, Back): to PS2 Mode's screens, or to the main menu. */
    fun dispatch(b: Ps2Button) {
        if (Ps2Shutdown.running.value) return
        if (Ps2Ui.takesPad()) Ps2Ui.handle(b) else queue.add(b)
    }

    private fun isVolumeKey(code: Int) =
        code == KeyEvent.KEYCODE_VOLUME_UP || code == KeyEvent.KEYCODE_VOLUME_DOWN || code == KeyEvent.KEYCODE_VOLUME_MUTE

    /** True when the key was PS2 Mode's. */
    fun onKey(event: KeyEvent): Boolean {
        // The pad does nothing while PS2 Mode powers down: asked first, since PS2 Mode is already
        // off behind the black and the intro, and the library there would take the presses. The
        // volume keys stay the system's, so the intro can be turned down.
        if (Ps2Shutdown.running.value) return !isVolumeKey(event.keyCode)
        if (!Ps2Mode.active.value) return false
        // Out of a game, the menus; in one, only while PS2 Mode's in-game menu is up.
        if (MainActivityRuntime.eState.value != EmuState.STOPPED && !Ps2InGame.open.value) return false
        // An app screen in a panel takes its own keys, as it does outside PS2 Mode.
        if (Ps2Ui.panelOpen()) return false
        // The app's keyboard takes the pad its own way while it is up (PS2 Mode only draws it).
        if (com.armsx2.ui.home.LibraryKeyboard.visible.value) return false
        // A button being bound takes the key itself.
        Ps2Ui.controller.keyCapture?.let { capture -> if (capture(event)) return true }
        // A hotkey being bound is taken further on, where the app binds hotkeys; a pad button,
        // stick direction or macro trigger being bound goes to the Controls tab that asked for it.
        if (com.armsx2.input.ControllerMappings.captureHotkey.value != null) return false
        if (com.armsx2.input.ControllerMappings.padCapturing.value) return false
        // The system's Back closes the in-game menu where it is; the pad's B stays Circle.
        if (event.keyCode == KeyEvent.KEYCODE_BACK && Ps2InGame.open.value) {
            if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount == 0) Ps2InGame.backKey()
            return true
        }
        val b = when (event.keyCode) {
            KeyEvent.KEYCODE_DPAD_UP -> Ps2Button.UP
            KeyEvent.KEYCODE_DPAD_DOWN -> Ps2Button.DOWN
            KeyEvent.KEYCODE_DPAD_LEFT -> Ps2Button.LEFT
            KeyEvent.KEYCODE_DPAD_RIGHT -> Ps2Button.RIGHT
            // Face buttons by position: bottom is Cross, right is Circle, top Triangle, left Square.
            KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_DPAD_CENTER -> Ps2Button.CROSS
            KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_BACK -> Ps2Button.CIRCLE
            KeyEvent.KEYCODE_BUTTON_Y -> Ps2Button.TRIANGLE
            KeyEvent.KEYCODE_BUTTON_X -> Ps2Button.SQUARE
            KeyEvent.KEYCODE_BUTTON_START -> Ps2Button.START
            KeyEvent.KEYCODE_BUTTON_L1 -> Ps2Button.L1
            KeyEvent.KEYCODE_BUTTON_R1 -> Ps2Button.R1
            else -> return false
        }
        if (event.action == KeyEvent.ACTION_DOWN && (event.repeatCount == 0 || b in REPEATS)) dispatch(b)
        return true
    }

    private val REPEATS = setOf(Ps2Button.UP, Ps2Button.DOWN, Ps2Button.LEFT, Ps2Button.RIGHT)

    /** PS2 Mode's menus take stick and HAT moves: it is up, out of a game, with no app screen over it. */
    fun takesNav(): Boolean =
        Ps2Mode.active.value && (MainActivityRuntime.eState.value == EmuState.STOPPED || Ps2InGame.open.value) && !Ps2Ui.panelOpen()

    /** A stick or HAT move (held ones repeat from the caller), as the D-pad's press. */
    fun nav(dx: Int, dy: Int) {
        when {
            dy < 0 -> dispatch(Ps2Button.UP)
            dy > 0 -> dispatch(Ps2Button.DOWN)
            dx < 0 -> dispatch(Ps2Button.LEFT)
            dx > 0 -> dispatch(Ps2Button.RIGHT)
        }
    }
}
