// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/** Position and size of the floating second-screen overlay in pixels (or dp when persisted). */
internal data class FloatingRect(
    val x: Float,
    val y: Float,
    val width: Float,
    val height: Float,
)

/**
 * Pure-Kotlin geometry calculations for the floating second-screen overlay:
 * - Allows partial off-screen placement while keeping at least [minVisible] inside the container.
 * - Supports both aspect-locked resizing (preserving the inner content ratio) and freeform stretch/squash.
 */
internal object FloatingSecondScreenGeometry {
    /** Matches [com.armsx2.gamepanel.GamePanelFit] 1280x800 (16:10). */
    const val DEFAULT_ASPECT_RATIO = 1280f / 800f
    const val MIN_ZOOM = 0.4f
    const val MAX_ZOOM = 2.5f
    const val DEFAULT_ZOOM = 1.0f

    fun clampZoom(zoom: Float): Float =
        if (zoom.isFinite()) zoom.coerceIn(MIN_ZOOM, MAX_ZOOM) else DEFAULT_ZOOM

    fun scaledContentSize(viewportWidth: Int, viewportHeight: Int, zoom: Float): Pair<Int, Int> {
        val z = clampZoom(zoom)
        val w = (viewportWidth / z).roundToInt().coerceAtLeast(1)
        val h = (viewportHeight / z).roundToInt().coerceAtLeast(1)
        return w to h
    }

    fun clampPosition(
        x: Float,
        y: Float,
        width: Float,
        height: Float,
        containerWidth: Float,
        containerHeight: Float,
        minVisible: Float,
    ): Pair<Float, Float> {
        if (containerWidth <= 0f || containerHeight <= 0f) return x to y
        val visX = min(minVisible, min(width, containerWidth)).coerceAtLeast(1f)
        val visY = min(minVisible, min(height, containerHeight)).coerceAtLeast(1f)
        val minX = visX - width
        val maxX = containerWidth - visX
        val minY = visY - height
        val maxY = containerHeight - visY
        val clampedX = x.coerceIn(min(minX, maxX), max(minX, maxX))
        val clampedY = y.coerceIn(min(minY, maxY), max(minY, maxY))
        return clampedX to clampedY
    }

    fun resize(
        startWidth: Float,
        startHeight: Float,
        deltaX: Float,
        deltaY: Float,
        minWidth: Float,
        minHeight: Float,
        maxWidth: Float,
        maxHeight: Float,
        chromeHorizontal: Float,
        chromeVertical: Float,
        keepAspect: Boolean,
        aspectRatio: Float = DEFAULT_ASPECT_RATIO,
    ): Pair<Float, Float> {
        val effMaxW = maxWidth.coerceAtLeast(1f)
        val effMaxH = maxHeight.coerceAtLeast(1f)
        val effMinW = minWidth.coerceIn(1f, effMaxW)
        val effMinH = minHeight.coerceIn(1f, effMaxH)

        if (!keepAspect) {
            val w = (startWidth + deltaX).coerceIn(effMinW, effMaxW)
            val h = (startHeight + deltaY).coerceIn(effMinH, effMaxH)
            return w to h
        }

        val safeAspect = aspectRatio.coerceAtLeast(0.1f)
        val rawContentW = (startWidth + deltaX - chromeHorizontal).coerceAtLeast(0f)
        val rawContentH = (startHeight + deltaY - chromeVertical).coerceAtLeast(0f)
        val minContentW = (effMinW - chromeHorizontal).coerceAtLeast(1f)
        val minContentH = (effMinH - chromeVertical).coerceAtLeast(1f)
        val maxContentW = (effMaxW - chromeHorizontal).coerceAtLeast(minContentW)
        val maxContentH = (effMaxH - chromeVertical).coerceAtLeast(minContentH)

        val tMin = max(minContentW / safeAspect, minContentH)
        val tMax = min(maxContentW / safeAspect, maxContentH)
        val t = ((rawContentW * safeAspect + rawContentH) / (safeAspect * safeAspect + 1f))
            .coerceIn(min(tMin, tMax), tMax)

        return (t * safeAspect + chromeHorizontal) to (t + chromeVertical)
    }

    fun defaultRect(
        containerWidth: Float,
        containerHeight: Float,
        minWidth: Float,
        minHeight: Float,
        maxWidth: Float,
        maxHeight: Float,
        chromeHorizontal: Float,
        chromeVertical: Float,
        aspectRatio: Float = DEFAULT_ASPECT_RATIO,
        margin: Float = 16f,
    ): FloatingRect {
        val targetW = containerWidth * 0.42f
        val targetH = ((targetW - chromeHorizontal).coerceAtLeast(1f) / aspectRatio) + chromeVertical
        val (w, h) = resize(
            startWidth = targetW,
            startHeight = targetH,
            deltaX = 0f,
            deltaY = 0f,
            minWidth = minWidth,
            minHeight = minHeight,
            maxWidth = maxWidth,
            maxHeight = maxHeight,
            chromeHorizontal = chromeHorizontal,
            chromeVertical = chromeVertical,
            keepAspect = true,
            aspectRatio = aspectRatio,
        )
        val rawX = (containerWidth - w - margin).coerceAtLeast(0f)
        val rawY = margin.coerceAtMost((containerHeight - h).coerceAtLeast(0f))
        val (x, y) = clampPosition(rawX, rawY, w, h, containerWidth, containerHeight, minVisible = 1f)
        return FloatingRect(x, y, w, h)
    }

    fun fitToContainer(
        rect: FloatingRect,
        containerWidth: Float,
        containerHeight: Float,
        minWidth: Float,
        minHeight: Float,
        maxWidth: Float,
        maxHeight: Float,
        chromeHorizontal: Float,
        chromeVertical: Float,
        minVisible: Float,
        keepAspect: Boolean,
        aspectRatio: Float = DEFAULT_ASPECT_RATIO,
    ): FloatingRect {
        val (w, h) = resize(
            startWidth = rect.width,
            startHeight = rect.height,
            deltaX = 0f,
            deltaY = 0f,
            minWidth = minWidth,
            minHeight = minHeight,
            maxWidth = maxWidth,
            maxHeight = maxHeight,
            chromeHorizontal = chromeHorizontal,
            chromeVertical = chromeVertical,
            keepAspect = keepAspect,
            aspectRatio = aspectRatio,
        )
        val (x, y) = clampPosition(
            x = rect.x,
            y = rect.y,
            width = w,
            height = h,
            containerWidth = containerWidth,
            containerHeight = containerHeight,
            minVisible = minVisible,
        )
        return FloatingRect(x, y, w, h)
    }
}
