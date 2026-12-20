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
 * Saved per controller, by [PadRouter.Pad.key] (the descriptor, or descriptor#N when two live
 * pads share a descriptor) as [PadRouter] keeps its pins: the axis that is the left trigger on
 * one pad is the right stick on the next.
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
        picks[descriptor]?.let { return it }
        // Android can restore the remote play viewer in a new process, before the main screen has
        // opened the preferences. Auto until then.
        val saved = runCatching { MainActivityRuntime.prefs.getString(PREF_PREFIX + descriptor, null) }
            .getOrElse { return allAuto }
        return AxisResolver.Overrides.decode(saved).also { picks[descriptor] = it }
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
                ranges[axis] = AxisResolver.Range(r.min, r.max, r.flat)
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

    /**
     * The axes one pad's sticks and triggers are read from, after the player's picks. A trigger with a
     * scaled axis is that axis through [AxisResolver.normalizeTrigger]; any other is the highest of its
     * three (modern, legacy, raw; -1 = absent).
     */
    class PadAxes internal constructor(
        internal val layout: SonyPadLayout.Layout?,
        val pad: AxisResolver.Device,
        internal val picks: AxisResolver.Overrides,
    ) {
        private val resolved = AxisResolver.resolve(pad, picks)
        val leftStick = resolved.leftX to resolved.leftY
        val rightStick = resolved.rightX to resolved.rightY
        val leftScaledTrigger = AxisResolver.scaledTriggerAxis(pad, true, picks.leftTrigger)
        val rightScaledTrigger = AxisResolver.scaledTriggerAxis(pad, false, picks.rightTrigger)
        val leftTrigger = autoTrigger(MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE, MotionEvent.AXIS_Z)
        val rightTrigger = autoTrigger(MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS, MotionEvent.AXIS_RZ)

        private fun autoTrigger(modern: Int, legacy: Int, raw: Int) =
            Triple(modern, legacy, if (pad.min(raw)?.let { it >= 0f } == true) raw else -1)
    }

    private val axesCache = HashMap<Int, PadAxes>()

    /** [deviceId]'s axes, for events [SonyPadLayout] has corrected. Asked for on every motion event, so
     *  worked out once, until the picks or the correction change or [forget] is called. UI thread only. */
    fun axes(deviceId: Int): PadAxes {
        val layout = SonyPadLayout.layoutOf(deviceId)
        val cached = axesCache[deviceId]?.takeIf { it.layout == layout }
        val pad = cached?.pad ?: device(deviceId)
        val key = if (deviceId >= 0) PadRouter.pinKeyForDevice(deviceId) ?: pad.descriptor else pad.descriptor
        val picks = overrides(key)
        if (cached != null && cached.picks === picks) return cached
        return PadAxes(layout, pad, picks).also { axesCache[deviceId] = it }
    }

    /** The picks for the controller behind a live [deviceId], resolving its collision-safe key. */
    fun overridesForDevice(deviceId: Int): AxisResolver.Overrides =
        overrides(if (deviceId >= 0) PadRouter.pinKeyForDevice(deviceId) else null)

    /** Call when a device is added, changed or removed. */
    fun forget(deviceId: Int) {
        axesCache.remove(deviceId)
    }

    /** A control's mapping for display: the chosen axis, or "Auto (resolved)" when auto. */
    fun display(override: Int, resolved: Int): String {
        val name = if (resolved < 0) "—" else axisName(resolved)
        return if (override == AxisResolver.AUTO) "Auto ($name)" else name
    }
}
