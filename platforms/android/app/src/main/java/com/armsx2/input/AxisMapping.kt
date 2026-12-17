// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import android.view.InputDevice
import android.view.MotionEvent
import com.armsx2.runtime.MainActivityRuntime

/**
 * The axes the player picked for a controller's sticks and triggers, in place of the ones
 * [AxisResolver] detects ([AxisResolver.AUTO]).
 *
 * Saved per controller, by InputDevice.descriptor as [PadRouter] keeps its pins: the axis that is the
 * left trigger on one pad is the right stick on the next.
 */
object AxisMapping {
    private const val PREF_PREFIX = "axis_mapping:"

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

    private val picks = HashMap<String, AxisResolver.Overrides>()
    private val allAuto = AxisResolver.Overrides()

    /** The picks for one controller. Asked for on every motion event, so each is read from the
     *  preferences once. UI thread only. */
    fun overrides(descriptor: String?): AxisResolver.Overrides {
        if (descriptor == null) return allAuto
        return picks.getOrPut(descriptor) {
            AxisResolver.Overrides.decode(MainActivityRuntime.prefs.getString(PREF_PREFIX + descriptor, null))
        }
    }

    fun set(descriptor: String, o: AxisResolver.Overrides) {
        picks[descriptor] = o
        val edit = MainActivityRuntime.prefs.edit()
        if (o == allAuto) edit.remove(PREF_PREFIX + descriptor) else edit.putString(PREF_PREFIX + descriptor, o.encode())
        edit.apply()
    }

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
        return AxisResolver.Device(ranges, dev.vendorId, dev.descriptor)
    }

    private val CANDIDATE_AXES = intArrayOf(
        MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z,
        MotionEvent.AXIS_RX, MotionEvent.AXIS_RY, MotionEvent.AXIS_RZ,
        MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_RTRIGGER,
        MotionEvent.AXIS_BRAKE, MotionEvent.AXIS_GAS,
        MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_HAT_Y,
    )

    /** A control's mapping for display: the chosen axis, or "Auto (resolved)" when auto. */
    fun display(override: Int, resolved: Int): String {
        val name = if (resolved < 0) "—" else axisName(resolved)
        return if (override == AxisResolver.AUTO) "Auto ($name)" else name
    }
}
