package com.armsx2.input

import android.os.Handler
import android.os.Looper
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf

/**
 * Live snapshot of one physical controller, fed by MainActivityRuntime while a Controller Preview
 * is open: the Controls screen's Preview section, or PS2 Mode's under Controls.
 *
 * Contributed by JMaio (PR #1099).
 *
 * The menus take the pad, so the runtime samples every pad event here BEFORE PS2 Mode's menus and
 * the frontend navigation see it, and while [captureInput] is on keeps it from them, so every button
 * can be tried without moving through the menus. Holding B for two seconds hands the controller back
 * to the menus ([captureInput] off); the system Back key always goes through. Nothing here changes
 * how a game reads the pad.
 */
object ControllerPreviewState {
    val active = mutableStateOf(false)
    val captureInput = mutableStateOf(true)

    val deviceId = mutableIntStateOf(-1)
    val deviceName = mutableStateOf<String?>(null)

    val leftX = mutableFloatStateOf(0f)
    val leftY = mutableFloatStateOf(0f)
    val rightX = mutableFloatStateOf(0f)
    val rightY = mutableFloatStateOf(0f)
    /** 0..1, or -1 when this pad has no analog trigger on that side. */
    val leftTrigger = mutableFloatStateOf(-1f)
    val rightTrigger = mutableFloatStateOf(-1f)
    val hatX = mutableIntStateOf(0)
    val hatY = mutableIntStateOf(0)

    /** The physical keys held now, by Android keycode. */
    val buttons = mutableStateMapOf<Int, Boolean>()

    /** How long B is held before the pad goes back to the menus. */
    private const val RELEASE_HOLD_MS = 2_000L
    private val main = Handler(Looper.getMainLooper())

    /** Run once a hold has handed the pad back: PS2 Mode's page closes itself with it. */
    @Volatile var onHeld: (() -> Unit)? = null

    /** The key being held to hand the pad back. */
    private var heldKey = KeyEvent.KEYCODE_UNKNOWN
    private val release = Runnable {
        if (active.value && buttons[heldKey] == true) {
            captureInput.value = false
            onHeld?.invoke()
        }
    }

    /** B, or whatever this player has mapped to Circle: the menus' back. */
    private fun isBack(keyCode: Int) =
        keyCode == KeyEvent.KEYCODE_BUTTON_B || ControllerMappings.targetForPhysical(keyCode) == KeyEvent.KEYCODE_BUTTON_B

    private val DPAD = setOf(KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT)

    /** A preview opened: it listens and takes the pad, starting from the first pad connected. */
    fun open() {
        reset()
        captureInput.value = true
        active.value = true
        PadRouter.connectedPads().firstOrNull()?.let { selectDevice(it.deviceId) }
    }

    /** The preview closed: the pad is the menus' again. */
    fun close() {
        active.value = false
        onHeld = null
        reset()
    }

    fun reset() {
        main.removeCallbacks(release)
        deviceId.intValue = -1
        deviceName.value = null
        clearInput()
    }

    private fun clearInput() {
        leftX.floatValue = 0f
        leftY.floatValue = 0f
        rightX.floatValue = 0f
        rightY.floatValue = 0f
        leftTrigger.floatValue = -1f
        rightTrigger.floatValue = -1f
        hatX.intValue = 0
        hatY.intValue = 0
        buttons.clear()
    }

    /** Seed the name from a connected pad before it has sent anything. */
    fun selectDevice(id: Int) {
        if (id < 0 || id == deviceId.intValue) return
        noteDevice(id)
        clearInput()
    }

    fun onMotion(
        ev: MotionEvent,
        lx: Float,
        ly: Float,
        rx: Float,
        ry: Float,
        lt: Float,
        rt: Float,
    ) {
        if (!active.value || ev.deviceId < 0) return
        noteDevice(ev.deviceId)
        leftX.floatValue = lx
        leftY.floatValue = ly
        rightX.floatValue = rx
        rightY.floatValue = ry
        leftTrigger.floatValue = lt
        rightTrigger.floatValue = rt
        hatX.intValue = readHat(ev, MotionEvent.AXIS_HAT_X)
        hatY.intValue = readHat(ev, MotionEvent.AXIS_HAT_Y)
    }

    fun onKey(ev: KeyEvent, keyCode: Int) {
        if (!active.value || ev.deviceId < 0) return
        noteDevice(ev.deviceId)
        when (ev.action) {
            KeyEvent.ACTION_DOWN -> if (buttons[keyCode] != true) {
                buttons[keyCode] = true
                if (captureInput.value && isBack(keyCode)) {
                    heldKey = keyCode
                    main.removeCallbacks(release)
                    main.postDelayed(release, RELEASE_HOLD_MS)
                }
            }
            KeyEvent.ACTION_UP -> {
                buttons.remove(keyCode)
                if (keyCode == heldKey) main.removeCallbacks(release)
            }
        }
    }

    /**
     * The PS2 buttons pressed now as a game gets them: each held key through Player 1's mapping, the
     * D-pad's hat as its four directions, and an analog trigger past halfway as L2 or R2.
     */
    fun pressedTargets(): Set<Int> {
        val out = HashSet<Int>()
        fun add(physical: Int) {
            (ControllerMappings.targetForPhysical(physical) ?: physical.takeIf { it in DPAD })?.let(out::add)
        }
        buttons.keys.toList().forEach(::add)
        val hx = hatX.intValue
        val hy = hatY.intValue
        if (hy < 0) add(KeyEvent.KEYCODE_DPAD_UP)
        if (hy > 0) add(KeyEvent.KEYCODE_DPAD_DOWN)
        if (hx < 0) add(KeyEvent.KEYCODE_DPAD_LEFT)
        if (hx > 0) add(KeyEvent.KEYCODE_DPAD_RIGHT)
        if (leftTrigger.floatValue >= 0.5f) out += KeyEvent.KEYCODE_BUTTON_L2
        if (rightTrigger.floatValue >= 0.5f) out += KeyEvent.KEYCODE_BUTTON_R2
        return out
    }

    private fun noteDevice(id: Int) {
        if (id < 0 || id == deviceId.intValue) return
        deviceId.intValue = id
        deviceName.value = runCatching { InputDevice.getDevice(id)?.name }.getOrNull() ?: "Controller"
    }

    private fun readHat(ev: MotionEvent, hatAxis: Int): Int {
        val hat = ev.getAxisValue(hatAxis)
        return when {
            hat < -0.5f -> -1
            hat > 0.5f -> 1
            else -> 0
        }
    }
}
