// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.input

import android.os.Build
import android.view.MotionEvent
import android.view.View
import kotlin.math.abs

// Compose places pointer 0 from its raw coordinates, and every later pointer i at
// x0 + (rawX(i) - rawX(0)). When Android downscales the app, getX/getY are scaled and the raw
// coordinates are not, so those pointers land too far from the first one. MotionEvent.transform()
// likewise changes getX/getY only. Both activities that show the touch controls pass their events
// through here before dispatching them.

/** True when the distance from pointer 0 to some other pointer differs by more than a pixel
 *  between window coordinates ([x], [y]) and raw coordinates ([rawX], [rawY]). */
internal inline fun pointerSpacesDisagree(
    count: Int,
    x: (Int) -> Float,
    y: (Int) -> Float,
    rawX: (Int) -> Float,
    rawY: (Int) -> Float,
): Boolean {
    for (i in 1 until count) {
        if (abs((rawX(i) - rawX(0)) - (x(i) - x(0))) > 1f) return true
        if (abs((rawY(i) - rawY(0)) - (y(i) - y(0))) > 1f) return true
    }
    return false
}

/**
 * [ev] itself when the distances between its pointers are the same in raw and window coordinates.
 * Otherwise a copy with the same window coordinates whose raw coordinates are the window ones moved
 * by one common offset, chosen so that pointer 0 keeps its raw position. The caller recycles a copy.
 *
 * Below Android 10 there is no getRawX(int), and Compose uses getX for the later pointers.
 */
fun withMatchingPointerSpaces(ev: MotionEvent, view: View): MotionEvent {
    if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q || ev.pointerCount < 2) return ev
    val disagree = pointerSpacesDisagree(
        ev.pointerCount, { ev.getX(it) }, { ev.getY(it) }, { ev.getRawX(it) }, { ev.getRawY(it) },
    )
    if (!disagree) return ev

    val count = ev.pointerCount
    val dx = ev.rawX - ev.x
    val dy = ev.rawY - ev.y
    val properties = Array(count) { i ->
        MotionEvent.PointerProperties().also { ev.getPointerProperties(i, it) }
    }
    val coords = Array(count) { MotionEvent.PointerCoords() }
    // Fills coords with one sample, historical or (at historySize) current, moved to raw position.
    fun read(sample: Int) {
        for (i in 0 until count) {
            val c = coords[i]
            if (sample < ev.historySize) ev.getHistoricalPointerCoords(i, sample, c)
            else ev.getPointerCoords(i, c)
            c.x += dx
            c.y += dy
        }
    }
    fun time(sample: Int) =
        if (sample < ev.historySize) ev.getHistoricalEventTime(sample) else ev.eventTime

    read(0)
    val copy = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
        MotionEvent.obtain(
            ev.downTime, time(0), ev.action, count, properties, coords, ev.metaState,
            ev.buttonState, ev.xPrecision, ev.yPrecision, ev.deviceId, ev.edgeFlags, ev.source,
            view.display?.displayId ?: 0, ev.flags, ev.classification,
        ) ?: return ev
    } else {
        MotionEvent.obtain(
            ev.downTime, time(0), ev.action, count, properties, coords, ev.metaState,
            ev.buttonState, ev.xPrecision, ev.yPrecision, ev.deviceId, ev.edgeFlags, ev.source,
            ev.flags,
        )
    }
    for (sample in 1..ev.historySize) {
        read(sample)
        copy.addBatch(time(sample), coords, ev.metaState)
    }
    // Moves getX/getY back to window coordinates and leaves the raw ones alone.
    copy.offsetLocation(-dx, -dy)
    return copy
}
