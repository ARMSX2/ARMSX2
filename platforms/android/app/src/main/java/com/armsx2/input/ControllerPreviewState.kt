package com.armsx2.input

import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf

/**
 * Live snapshot of one physical controller, fed by MainActivityRuntime while the Controls
 * screen's Preview section is open.
 *
 * The settings screen is not the game: its frontend navigation consumes D-pad and stick
 * events, so the Preview section would either scroll away or never see a press. The runtime
 * therefore samples every pad event here BEFORE the navigation gates, and (when
 * [captureInput] is on) consumes it so the diagram can be tested without leaving the screen.
 * Purely observational from the app's point of view: nothing here changes how the pad plays.
 */
object ControllerPreviewState {
    val active = mutableStateOf(false)
    val captureInput = mutableStateOf(true)

    val deviceId = mutableIntStateOf(-1)
    val deviceName = mutableStateOf<String?>(null)
    val vendorId = mutableIntStateOf(0)
    val productId = mutableIntStateOf(0)

    val leftX = mutableFloatStateOf(0f)
    val leftY = mutableFloatStateOf(0f)
    val rightX = mutableFloatStateOf(0f)
    val rightY = mutableFloatStateOf(0f)
    /** 0..1, or -1 when this pad has no analog trigger on that side. */
    val leftTrigger = mutableFloatStateOf(-1f)
    val rightTrigger = mutableFloatStateOf(-1f)
    val hatX = mutableIntStateOf(0)
    val hatY = mutableIntStateOf(0)

    /** Keyed by Android keycode; only held buttons are present. */
    val buttons = mutableStateMapOf<Int, Boolean>()
    /** Raw values for the axes this device actually reports. */
    val rawAxes = mutableStateMapOf<Int, Float>()
    val presentAxes = mutableStateOf<List<Int>>(emptyList())

    private val RAW_AXES = intArrayOf(
        MotionEvent.AXIS_X,
        MotionEvent.AXIS_Y,
        MotionEvent.AXIS_RX,
        MotionEvent.AXIS_RY,
        MotionEvent.AXIS_Z,
        MotionEvent.AXIS_RZ,
        MotionEvent.AXIS_LTRIGGER,
        MotionEvent.AXIS_RTRIGGER,
        MotionEvent.AXIS_BRAKE,
        MotionEvent.AXIS_GAS,
        MotionEvent.AXIS_HAT_X,
        MotionEvent.AXIS_HAT_Y,
    )

    fun reset() {
        deviceId.intValue = -1
        deviceName.value = null
        vendorId.intValue = 0
        productId.intValue = 0
        leftX.floatValue = 0f
        leftY.floatValue = 0f
        rightX.floatValue = 0f
        rightY.floatValue = 0f
        leftTrigger.floatValue = -1f
        rightTrigger.floatValue = -1f
        hatX.intValue = 0
        hatY.intValue = 0
        buttons.clear()
        rawAxes.clear()
        presentAxes.value = emptyList()
    }

    /** Seed the name/axis list from a connected pad before it has sent anything. */
    fun selectDevice(id: Int) {
        if (id < 0 || id == deviceId.intValue) return
        noteDevice(id)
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
        for (axis in presentAxes.value) {
            val value = ev.getAxisValue(axis)
            if (rawAxes[axis] != value) rawAxes[axis] = value
        }
    }

    fun onKey(ev: KeyEvent, keyCode: Int) {
        if (!active.value || ev.deviceId < 0) return
        noteDevice(ev.deviceId)
        when (ev.action) {
            KeyEvent.ACTION_DOWN -> buttons[keyCode] = true
            KeyEvent.ACTION_UP -> buttons.remove(keyCode)
        }
    }

    private fun noteDevice(id: Int) {
        if (id < 0 || id == deviceId.intValue) return
        deviceId.intValue = id
        val dev = runCatching { InputDevice.getDevice(id) }.getOrNull()
        deviceName.value = dev?.name ?: "Controller"
        vendorId.intValue = dev?.vendorId ?: 0
        productId.intValue = dev?.productId ?: 0
        val axes = RAW_AXES.filter { dev?.getMotionRange(it) != null }
        presentAxes.value = axes
        rawAxes.clear()
        axes.forEach { rawAxes[it] = 0f }
    }

    private fun readHat(ev: MotionEvent, hatAxis: Int): Int {
        val hat = ev.getAxisValue(hatAxis)
        return when {
            hat < 0f -> -1
            hat > 0f -> 1
            else -> 0
        }
    }
}
