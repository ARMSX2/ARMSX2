// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import android.view.InputDevice
import android.view.MotionEvent
import com.armsx2.runtime.MainActivityRuntime

/**
 * User-overridable axis mapping for sticks and triggers. When an override is set (not
 * [AxisResolver.AUTO]), it takes precedence over the auto-detected axis.
 */
object AxisMapping {
    const val PREF_LEFT_STICK_X = "axis.leftStickX"
    const val PREF_LEFT_STICK_Y = "axis.leftStickY"
    const val PREF_RIGHT_STICK_X = "axis.rightStickX"
    const val PREF_RIGHT_STICK_Y = "axis.rightStickY"
    const val PREF_LEFT_TRIGGER = "axis.leftTrigger"
    const val PREF_RIGHT_TRIGGER = "axis.rightTrigger"

    /** All axes the user can pick from, with their MotionEvent constants. */
    val AVAILABLE_AXES = listOf(
        MotionEvent.AXIS_X to "X",
        MotionEvent.AXIS_Y to "Y",
        MotionEvent.AXIS_Z to "Z",
        MotionEvent.AXIS_RZ to "RZ",
        MotionEvent.AXIS_RX to "RX",
        MotionEvent.AXIS_RY to "RY",
        MotionEvent.AXIS_LTRIGGER to "LTRIGGER",
        MotionEvent.AXIS_RTRIGGER to "RTRIGGER",
        MotionEvent.AXIS_BRAKE to "BRAKE",
        MotionEvent.AXIS_GAS to "GAS",
        MotionEvent.AXIS_HAT_X to "HAT X",
        MotionEvent.AXIS_HAT_Y to "HAT Y",
    )

    fun axisName(axis: Int): String =
        AVAILABLE_AXES.firstOrNull { it.first == axis }?.second ?: "AXIS_$axis"

    fun leftStickX(): Int = MainActivityRuntime.prefs.getInt(PREF_LEFT_STICK_X, AxisResolver.AUTO)
    fun leftStickY(): Int = MainActivityRuntime.prefs.getInt(PREF_LEFT_STICK_Y, AxisResolver.AUTO)
    fun rightStickX(): Int = MainActivityRuntime.prefs.getInt(PREF_RIGHT_STICK_X, AxisResolver.AUTO)
    fun rightStickY(): Int = MainActivityRuntime.prefs.getInt(PREF_RIGHT_STICK_Y, AxisResolver.AUTO)
    fun leftTrigger(): Int = MainActivityRuntime.prefs.getInt(PREF_LEFT_TRIGGER, AxisResolver.AUTO)
    fun rightTrigger(): Int = MainActivityRuntime.prefs.getInt(PREF_RIGHT_TRIGGER, AxisResolver.AUTO)

    fun setLeftStickX(v: Int) { MainActivityRuntime.prefs.edit().putInt(PREF_LEFT_STICK_X, v).apply() }
    fun setLeftStickY(v: Int) { MainActivityRuntime.prefs.edit().putInt(PREF_LEFT_STICK_Y, v).apply() }
    fun setRightStickX(v: Int) { MainActivityRuntime.prefs.edit().putInt(PREF_RIGHT_STICK_X, v).apply() }
    fun setRightStickY(v: Int) { MainActivityRuntime.prefs.edit().putInt(PREF_RIGHT_STICK_Y, v).apply() }
    fun setLeftTrigger(v: Int) { MainActivityRuntime.prefs.edit().putInt(PREF_LEFT_TRIGGER, v).apply() }
    fun setRightTrigger(v: Int) { MainActivityRuntime.prefs.edit().putInt(PREF_RIGHT_TRIGGER, v).apply() }

    /** Every override at once; [AxisResolver.AUTO] = Auto per control. */
    fun overrides(): AxisResolver.Overrides = AxisResolver.Overrides(
        leftX = leftStickX(), leftY = leftStickY(),
        rightX = rightStickX(), rightY = rightStickY(),
        leftTrigger = leftTrigger(), rightTrigger = rightTrigger(),
    )

    /** Persist every override at once (used by the picker's hand-over and Reset all). */
    fun set(o: AxisResolver.Overrides) {
        MainActivityRuntime.prefs.edit()
            .putInt(PREF_LEFT_STICK_X, o.leftX).putInt(PREF_LEFT_STICK_Y, o.leftY)
            .putInt(PREF_RIGHT_STICK_X, o.rightX).putInt(PREF_RIGHT_STICK_Y, o.rightY)
            .putInt(PREF_LEFT_TRIGGER, o.leftTrigger).putInt(PREF_RIGHT_TRIGGER, o.rightTrigger)
            .apply()
    }

    /** Put every control back on Auto. */
    fun resetAll() = set(AxisResolver.Overrides())

    /** What [deviceId] (-1 = no pad) exposes, so the shared resolver needs no Android calls.
     *  Corrected PlayStation pads (SonyPadLayout.fixMotion) have the corrected axes and ranges. */
    fun device(deviceId: Int): AxisResolver.Device {
        val dev = if (deviceId >= 0) runCatching { InputDevice.getDevice(deviceId) }.getOrNull() else null
        if (dev == null) return AxisResolver.Device(emptyMap())
        val ranges = LinkedHashMap<Int, AxisResolver.Range>()
        val corrected = SonyPadLayout.hasAxis(deviceId, MotionEvent.AXIS_X) != null
        if (corrected) {
            for (axis in CANDIDATE_AXES) {
                if (SonyPadLayout.hasAxis(deviceId, axis) != true) continue
                ranges[axis] = when (axis) {
                    MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_RTRIGGER,
                    MotionEvent.AXIS_BRAKE, MotionEvent.AXIS_GAS -> AxisResolver.Range(0f, 1f)
                    else -> AxisResolver.Range(-1f, 1f)
                }
            }
        } else {
            for (axis in CANDIDATE_AXES) {
                val r = runCatching { dev.getMotionRange(axis) }.getOrNull() ?: continue
                ranges[axis] = AxisResolver.Range(r.min, r.max)
            }
        }
        return AxisResolver.Device(ranges, dev.vendorId)
    }

    private val CANDIDATE_AXES = intArrayOf(
        MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z,
        MotionEvent.AXIS_RX, MotionEvent.AXIS_RY, MotionEvent.AXIS_RZ,
        MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_RTRIGGER,
        MotionEvent.AXIS_BRAKE, MotionEvent.AXIS_GAS,
        MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_HAT_Y,
    )

    /**
     * What each control reads right now on [deviceId], from the same [AxisResolver] the runtime
     * uses — so the preview and gameplay cannot drift apart.
     */
    fun resolve(deviceId: Int): AxisResolver.Resolved =
        AxisResolver.resolve(device(deviceId), overrides())

    /** A control's mapping for display: the chosen axis, or "Auto (resolved)" when auto. */
    fun display(override: Int, resolved: Int): String {
        val name = if (resolved < 0) "—" else axisName(resolved)
        return if (override == AxisResolver.AUTO) "Auto ($name)" else name
    }
}
