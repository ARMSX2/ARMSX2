package com.armsx2.input

import android.view.MotionEvent

/**
 * Pure resolution of which MotionEvent axis feeds each stick and trigger. Shared by the runtime
 * (MainActivityRuntime) and the Controller Preview so the two can never drift apart, and written
 * with no Android calls — the caller hands in what the pad exposes — so it is unit-testable on the
 * JVM. MotionEvent.AXIS_* are compile-time constants and inline to plain ints.
 */
object AxisResolver {

    /** A pad axis's reported range. */
    data class Range(val min: Float, val max: Float)

    /** What a pad exposes: the axes it has with their ranges, and its vendor id. */
    data class Device(val ranges: Map<Int, Range>, val vendorId: Int = 0) {
        fun has(axis: Int) = axis >= 0 && ranges.containsKey(axis)
        fun min(axis: Int): Float? = ranges[axis]?.min
    }

    /** The six mappable controls. */
    enum class Slot { LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger }

    /** User overrides per slot; 0 means Auto (the pad's detected default). */
    data class Overrides(
        val leftX: Int = 0, val leftY: Int = 0,
        val rightX: Int = 0, val rightY: Int = 0,
        val leftTrigger: Int = 0, val rightTrigger: Int = 0,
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

    /** The right-stick pair the pad's own layout gives, before overrides (mirrors rightStickAxes). */
    fun autoRightPair(dev: Device): Pair<Int, Int> {
        val hasRxRy = dev.has(MotionEvent.AXIS_RX) || dev.has(MotionEvent.AXIS_RY)
        val rzMin = dev.min(MotionEvent.AXIS_RZ)
        val rzIsTrigger = rzMin != null && rzMin >= 0f
        return when {
            // Joy-Cons expose RX/RY for the right stick; prefer it even if Z/RZ also exist.
            dev.vendorId == 0x057E && hasRxRy -> MotionEvent.AXIS_RX to MotionEvent.AXIS_RY
            // RZ is really a trigger — the right stick can't live on it; use RX/RY when present.
            rzIsTrigger && hasRxRy -> MotionEvent.AXIS_RX to MotionEvent.AXIS_RY
            // Any pad with no Z/RZ at all but with RX/RY: that IS its right stick.
            !dev.has(MotionEvent.AXIS_Z) && !dev.has(MotionEvent.AXIS_RZ) && hasRxRy ->
                MotionEvent.AXIS_RX to MotionEvent.AXIS_RY
            else -> MotionEvent.AXIS_Z to MotionEvent.AXIS_RZ
        }
    }

    /** The trigger axis for a side: a pick only when the pad has it (else -1), else the detected one. */
    fun triggerAxis(dev: Device, left: Boolean, override: Int): Int {
        if (override != 0) return if (dev.has(override)) override else -1
        // The pad's own trigger: Z/RZ when it is a trigger (min >= 0), else the modern or legacy axis.
        val raw = if (left) MotionEvent.AXIS_Z else MotionEvent.AXIS_RZ
        if (dev.min(raw)?.let { it >= 0f } == true) return raw
        val modern = if (left) MotionEvent.AXIS_LTRIGGER else MotionEvent.AXIS_RTRIGGER
        if (dev.has(modern)) return modern
        val legacy = if (left) MotionEvent.AXIS_BRAKE else MotionEvent.AXIS_GAS
        return if (dev.has(legacy)) legacy else -1
    }

    /** Resolve every control for [dev] under [o]. Right stick is per-axis: either override alone wins. */
    fun resolve(dev: Device, o: Overrides): Resolved {
        val (autoRx, autoRy) = autoRightPair(dev)
        fun pick(override: Int, fallback: Int) = if (override != 0) override else fallback
        return Resolved(
            leftX = pick(o.leftX, MotionEvent.AXIS_X),
            leftY = pick(o.leftY, MotionEvent.AXIS_Y),
            rightX = pick(o.rightX, autoRx),
            rightY = pick(o.rightY, autoRy),
            leftTrigger = triggerAxis(dev, left = true, override = o.leftTrigger),
            rightTrigger = triggerAxis(dev, left = false, override = o.rightTrigger),
        )
    }

    /** Rescale a signed trigger axis (resting at [Range.min], e.g. -1) to 0..1 travel; a 0..1 axis passes through. */
    fun normalizeTrigger(raw: Float, range: Range?): Float {
        if (range != null && range.min < 0f && range.max > range.min) {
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
     * the same hand-over the triggers use. Axis 0 (Auto) clears only [slot].
     */
    fun applyPick(o: Overrides, slot: Slot, axis: Int): Overrides {
        var next = o.with(slot, axis)
        if (axis != 0) {
            for (other in Slot.entries) {
                if (other != slot && next.get(other) == axis) next = next.with(other, 0)
            }
        }
        return next
    }
}
