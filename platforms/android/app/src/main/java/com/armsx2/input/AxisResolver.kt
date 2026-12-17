// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import android.view.MotionEvent

/**
 * Pure resolution of which MotionEvent axis feeds each stick and trigger. Shared by the runtime
 * (MainActivityRuntime) and the Controller Preview so the two can never drift apart, and written
 * with no Android calls — the caller hands in what the pad exposes — so it is unit-testable on the
 * JVM. MotionEvent.AXIS_* are compile-time constants and inline to plain ints.
 */
object AxisResolver {
    /** No override: use the pad's detected default. -1 because AXIS_X is 0. */
    const val AUTO: Int = -1

    /** A pad axis's reported range, and the dead zone its kernel driver declares around the centre. */
    data class Range(val min: Float, val max: Float, val flat: Float = 0f)

    /** What a pad exposes: the axes it has with their ranges, and its vendor id. [descriptor] is which
     *  pad it is (InputDevice.descriptor), null when Android has no such device. */
    data class Device(val ranges: Map<Int, Range>, val vendorId: Int = 0, val descriptor: String? = null) {
        fun has(axis: Int) = axis >= 0 && ranges.containsKey(axis)
        fun min(axis: Int): Float? = ranges[axis]?.min
    }

    /** The six mappable controls. */
    enum class Slot { LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger }

    /** User overrides per slot; [AUTO] means Auto (the pad's detected default). */
    data class Overrides(
        val leftX: Int = AUTO, val leftY: Int = AUTO,
        val rightX: Int = AUTO, val rightY: Int = AUTO,
        val leftTrigger: Int = AUTO, val rightTrigger: Int = AUTO,
    ) {
        fun get(slot: Slot): Int = when (slot) {
            Slot.LeftX -> leftX
            Slot.LeftY -> leftY
            Slot.RightX -> rightX
            Slot.RightY -> rightY
            Slot.LeftTrigger -> leftTrigger
            Slot.RightTrigger -> rightTrigger
        }

        fun with(slot: Slot, value: Int): Overrides = when (slot) {
            Slot.LeftX -> copy(leftX = value)
            Slot.LeftY -> copy(leftY = value)
            Slot.RightX -> copy(rightX = value)
            Slot.RightY -> copy(rightY = value)
            Slot.LeftTrigger -> copy(leftTrigger = value)
            Slot.RightTrigger -> copy(rightTrigger = value)
        }

        /** As one preference value: the axes in [Slot] order. */
        fun encode(): String = Slot.entries.joinToString(",") { get(it).toString() }

        companion object {
            /** What [encode] wrote; everything on Auto for anything else. */
            fun decode(saved: String?): Overrides {
                val axes = saved?.split(',')?.map { it.toIntOrNull() ?: return Overrides() }
                if (axes?.size != Slot.entries.size) return Overrides()
                return Slot.entries.foldIndexed(Overrides()) { i, o, slot -> o.with(slot, axes[i]) }
            }
        }
    }

    /** The axis each control reads, after overrides; -1 means absent on this pad. */
    data class Resolved(
        val leftX: Int, val leftY: Int,
        val rightX: Int, val rightY: Int,
        val leftTrigger: Int, val rightTrigger: Int,
    ) {
        fun get(slot: Slot): Int = when (slot) {
            Slot.LeftX -> leftX
            Slot.LeftY -> leftY
            Slot.RightX -> rightX
            Slot.RightY -> rightY
            Slot.LeftTrigger -> leftTrigger
            Slot.RightTrigger -> rightTrigger
        }
    }

    /**
     * Whether Linux's Xbox driver (xpad) runs this pad under Android's generic layout file, as it does
     * an Xbox clone Android has no file for. The right stick is then on RX/RY and the triggers on Z/RZ,
     * which Android scales to -1..1 like a stick.
     *
     * A generic HID pad can have the same axes the other way round. The dead zones tell them apart: xpad
     * gives the sticks one and the triggers none, the HID driver gives every axis of a pad the same.
     */
    private fun isXpadClone(dev: Device): Boolean {
        fun flat(axis: Int) = dev.ranges[axis]?.flat
        return STICKS_ON_XPAD.all { (flat(it) ?: 0f) > 0f } &&
            flat(MotionEvent.AXIS_Z) == 0f && flat(MotionEvent.AXIS_RZ) == 0f
    }

    private val STICKS_ON_XPAD =
        intArrayOf(MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_RX, MotionEvent.AXIS_RY)

    /** The right-stick pair the pad's own layout gives, before overrides (mirrors rightStickAxes). */
    fun autoRightPair(dev: Device): Pair<Int, Int> {
        val hasRxRy = dev.has(MotionEvent.AXIS_RX) || dev.has(MotionEvent.AXIS_RY)
        val rzMin = dev.min(MotionEvent.AXIS_RZ)
        val rzIsTrigger = rzMin != null && rzMin >= 0f
        return when {
            // Joy-Cons expose RX/RY for the right stick; prefer it even if Z/RZ also exist.
            dev.vendorId == 0x057E && hasRxRy -> MotionEvent.AXIS_RX to MotionEvent.AXIS_RY
            isXpadClone(dev) -> MotionEvent.AXIS_RX to MotionEvent.AXIS_RY
            // RZ is really a trigger — the right stick can't live on it; use RX/RY when present.
            rzIsTrigger && hasRxRy -> MotionEvent.AXIS_RX to MotionEvent.AXIS_RY
            // Any pad with no Z/RZ at all but with RX/RY: that IS its right stick.
            !dev.has(MotionEvent.AXIS_Z) && !dev.has(MotionEvent.AXIS_RZ) && hasRxRy ->
                MotionEvent.AXIS_RX to MotionEvent.AXIS_RY
            else -> MotionEvent.AXIS_Z to MotionEvent.AXIS_RZ
        }
    }

    /** The one axis to read a side's trigger from, through [normalizeTrigger]: a pick when the pad has
     *  it, or an Xbox clone's Z/RZ. [AUTO] for a pad whose triggers are read as Android gives them. */
    fun scaledTriggerAxis(dev: Device, left: Boolean, override: Int): Int = when {
        override != AUTO && dev.has(override) -> override
        isXpadClone(dev) -> if (left) MotionEvent.AXIS_Z else MotionEvent.AXIS_RZ
        else -> AUTO
    }

    /** The trigger axis for a side: a pick when the pad has it, else the detected one. */
    fun triggerAxis(dev: Device, left: Boolean, override: Int): Int {
        val scaled = scaledTriggerAxis(dev, left, override)
        if (scaled != AUTO) return scaled
        // The pad's own trigger: Z/RZ when it is a trigger (min >= 0), else the modern or legacy axis.
        val raw = if (left) MotionEvent.AXIS_Z else MotionEvent.AXIS_RZ
        if (dev.min(raw)?.let { it >= 0f } == true) return raw
        val modern = if (left) MotionEvent.AXIS_LTRIGGER else MotionEvent.AXIS_RTRIGGER
        if (dev.has(modern)) return modern
        val legacy = if (left) MotionEvent.AXIS_BRAKE else MotionEvent.AXIS_GAS
        return if (dev.has(legacy)) legacy else -1
    }

    /** Resolve every control for [dev] under [o]. Right stick is per-axis: either override alone wins.
     *  An override for an axis this pad does not expose falls back to the pad's own choice. */
    fun resolve(dev: Device, o: Overrides): Resolved {
        val (autoRx, autoRy) = autoRightPair(dev)
        fun pick(override: Int, fallback: Int) =
            if (override != AUTO && dev.has(override)) override else fallback
        return Resolved(
            leftX = pick(o.leftX, MotionEvent.AXIS_X),
            leftY = pick(o.leftY, MotionEvent.AXIS_Y),
            rightX = pick(o.rightX, autoRx),
            rightY = pick(o.rightY, autoRy),
            leftTrigger = triggerAxis(dev, left = true, override = o.leftTrigger),
            rightTrigger = triggerAxis(dev, left = false, override = o.rightTrigger),
        )
    }

    /** Rescale a signed trigger axis (resting at [Range.min], e.g. -1) to 0..1 travel; a 0..1 axis passes through.
     *  Android reports 0 on every axis until the pad sends a change; on a signed (rests at -1) axis that
     *  initial 0 means released, not half pressed. */
    fun normalizeTrigger(raw: Float, range: Range?): Float {
        if (range != null && range.min < 0f && range.max > range.min) {
            if (raw == 0f) return 0f
            return ((raw - range.min) / (range.max - range.min)).coerceIn(0f, 1f)
        }
        return raw.coerceIn(0f, 1f)
    }

    /**
     * Axes driven by more than one control, with the controls in slot order. The preview warns with
     * this; one physical axis must never quietly feed two inputs.
     */
    fun duplicates(r: Resolved): List<Pair<Int, List<Slot>>> {
        val byAxis = LinkedHashMap<Int, MutableList<Slot>>()
        for (slot in Slot.entries) {
            val axis = r.get(slot)
            if (axis < 0) continue
            byAxis.getOrPut(axis) { mutableListOf() }.add(slot)
        }
        return byAxis.filterValues { it.size > 1 }.map { it.key to it.value }
    }

    /**
     * Pick [axis] for [slot]; any other control holding that same explicit axis goes back to Auto,
     * the same hand-over the triggers use. [AUTO] clears only [slot].
     */
    fun applyPick(o: Overrides, slot: Slot, axis: Int): Overrides {
        var next = o.with(slot, axis)
        if (axis != AUTO) {
            for (other in Slot.entries) {
                if (other != slot && next.get(other) == axis) next = next.with(other, AUTO)
            }
        }
        return next
    }
}
