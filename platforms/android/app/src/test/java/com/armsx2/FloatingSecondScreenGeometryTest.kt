// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class FloatingSecondScreenGeometryTest {
    private val containerW = 1920f
    private val containerH = 1080f
    private val minW = 180f
    private val minH = 120f
    private val chromeH = 24f
    private val chromeV = 28f
    private val minVis = 48f

    @Test
    fun partialOffScreenAllowedOnAllEdgesButNeverCompletelyOffScreen() {
        val w = 400f
        val h = 300f

        // Dragging far past the left edge keeps minVis visible.
        val (leftX, _) = FloatingSecondScreenGeometry.clampPosition(-1000f, 100f, w, h, containerW, containerH, minVis)
        assertEquals(minVis - w, leftX, 0.01f)
        assertTrue(leftX < 0f)
        assertTrue(leftX + w >= minVis - 0.01f)

        // Dragging far past the right edge keeps minVis visible.
        val (rightX, _) = FloatingSecondScreenGeometry.clampPosition(5000f, 100f, w, h, containerW, containerH, minVis)
        assertEquals(containerW - minVis, rightX, 0.01f)
        assertTrue(rightX + w > containerW)
        assertTrue(containerW - rightX >= minVis - 0.01f)

        // Dragging far past the top edge keeps minVis visible.
        val (_, topY) = FloatingSecondScreenGeometry.clampPosition(100f, -1000f, w, h, containerW, containerH, minVis)
        assertEquals(minVis - h, topY, 0.01f)
        assertTrue(topY < 0f)
        assertTrue(topY + h >= minVis - 0.01f)

        // Dragging far past the bottom edge keeps minVis visible.
        val (_, bottomY) = FloatingSecondScreenGeometry.clampPosition(100f, 5000f, w, h, containerW, containerH, minVis)
        assertEquals(containerH - minVis, bottomY, 0.01f)
        assertTrue(bottomY + h > containerH)
        assertTrue(containerH - bottomY >= minVis - 0.01f)
    }

    @Test
    fun keepAspectMaintainsInnerContentRatioAcrossDragsAndBounds() {
        val aspect = FloatingSecondScreenGeometry.DEFAULT_ASPECT_RATIO
        val startW = 400f + chromeH
        val startH = 250f + chromeV

        for ((dx, dy) in listOf(
            200f to 0f,
            0f to 200f,
            180f to 110f,
            -150f to -80f,
            -1000f to -1000f,
            3000f to 3000f,
        )) {
            val (w, h) = FloatingSecondScreenGeometry.resize(
                startWidth = startW,
                startHeight = startH,
                deltaX = dx,
                deltaY = dy,
                minWidth = minW,
                minHeight = minH,
                maxWidth = containerW,
                maxHeight = containerH,
                chromeHorizontal = chromeH,
                chromeVertical = chromeV,
                keepAspect = true,
                aspectRatio = aspect,
            )
            assertTrue("width $w >= $minW", w >= minW - 0.01f)
            assertTrue("height $h >= $minH", h >= minH - 0.01f)
            assertTrue("width $w <= $containerW", w <= containerW + 0.01f)
            assertTrue("height $h <= $containerH", h <= containerH + 0.01f)
            val contentW = w - chromeH
            val contentH = h - chromeV
            assertEquals("aspect ratio preserved for ($dx, $dy)", aspect, contentW / contentH, 0.01f)
        }
    }

    @Test
    fun freeformResizeAllowsStretchingAndSquashingWithinBounds() {
        val startW = 424f
        val startH = 278f

        // Wide stretch
        val (wideW, wideH) = FloatingSecondScreenGeometry.resize(
            startWidth = startW,
            startHeight = startH,
            deltaX = 400f,
            deltaY = -100f,
            minWidth = minW,
            minHeight = minH,
            maxWidth = containerW,
            maxHeight = containerH,
            chromeHorizontal = chromeH,
            chromeVertical = chromeV,
            keepAspect = false,
        )
        assertEquals(824f, wideW, 0.01f)
        assertEquals(178f, wideH, 0.01f)

        // Tall squash
        val (tallW, tallH) = FloatingSecondScreenGeometry.resize(
            startWidth = startW,
            startHeight = startH,
            deltaX = -200f,
            deltaY = 400f,
            minWidth = minW,
            minHeight = minH,
            maxWidth = containerW,
            maxHeight = containerH,
            chromeHorizontal = chromeH,
            chromeVertical = chromeV,
            keepAspect = false,
        )
        assertEquals(224f, tallW, 0.01f)
        assertEquals(678f, tallH, 0.01f)
    }

    @Test
    fun fitToContainerSnapsAspectWhenEnabledAndClampsOnShrink() {
        val stretched = FloatingRect(x = 1800f, y = 950f, width = 700f, height = 220f)
        val fitted = FloatingSecondScreenGeometry.fitToContainer(
            rect = stretched,
            containerWidth = 1080f,
            containerHeight = 800f,
            minWidth = minW,
            minHeight = minH,
            maxWidth = 1080f,
            maxHeight = 800f,
            chromeHorizontal = chromeH,
            chromeVertical = chromeV,
            minVisible = minVis,
            keepAspect = true,
        )
        val contentRatio = (fitted.width - chromeH) / (fitted.height - chromeV)
        assertEquals(FloatingSecondScreenGeometry.DEFAULT_ASPECT_RATIO, contentRatio, 0.01f)
        assertTrue(fitted.x <= 1080f - minVis + 0.01f)
        assertTrue(fitted.y <= 800f - minVis + 0.01f)
    }

    @Test
    fun zoomClampsAndScalesContentSizeInversely() {
        assertEquals(FloatingSecondScreenGeometry.MIN_ZOOM, FloatingSecondScreenGeometry.clampZoom(0.05f), 0.001f)
        assertEquals(FloatingSecondScreenGeometry.MAX_ZOOM, FloatingSecondScreenGeometry.clampZoom(10f), 0.001f)
        assertEquals(1.25f, FloatingSecondScreenGeometry.clampZoom(1.25f), 0.001f)

        assertEquals(400 to 300, FloatingSecondScreenGeometry.scaledContentSize(400, 300, 1.0f))
        // Zooming out (0.5x) gives the child 2x layout space so more content fits inside the viewport.
        assertEquals(800 to 600, FloatingSecondScreenGeometry.scaledContentSize(400, 300, 0.5f))
        // Zooming in (2.0x) gives the child 0.5x layout space so content appears magnified.
        assertEquals(200 to 150, FloatingSecondScreenGeometry.scaledContentSize(400, 300, 2.0f))
    }

    @Test
    fun zoomHandlesNonFiniteAndExtremeValuesSafely() {
        assertEquals(FloatingSecondScreenGeometry.DEFAULT_ZOOM, FloatingSecondScreenGeometry.clampZoom(Float.NaN), 0.001f)
        assertEquals(FloatingSecondScreenGeometry.DEFAULT_ZOOM, FloatingSecondScreenGeometry.clampZoom(Float.POSITIVE_INFINITY), 0.001f)
        assertEquals(FloatingSecondScreenGeometry.DEFAULT_ZOOM, FloatingSecondScreenGeometry.clampZoom(Float.NEGATIVE_INFINITY), 0.001f)
        assertEquals(FloatingSecondScreenGeometry.MIN_ZOOM, FloatingSecondScreenGeometry.clampZoom(0f), 0.001f)
        assertEquals(FloatingSecondScreenGeometry.MIN_ZOOM, FloatingSecondScreenGeometry.clampZoom(-3f), 0.001f)
    }

    @Test
    fun defaultRectFitsContainerAndPreservesInnerAspect() {
        val rect = FloatingSecondScreenGeometry.defaultRect(
            containerWidth = containerW,
            containerHeight = containerH,
            minWidth = minW,
            minHeight = minH,
            maxWidth = containerW,
            maxHeight = containerH,
            chromeHorizontal = chromeH,
            chromeVertical = chromeV,
        )
        assertTrue(rect.x >= 0f && rect.x + rect.width <= containerW + 0.01f)
        assertTrue(rect.y >= 0f && rect.y + rect.height <= containerH + 0.01f)
        assertEquals(
            FloatingSecondScreenGeometry.DEFAULT_ASPECT_RATIO,
            (rect.width - chromeH) / (rect.height - chromeV),
            0.01f,
        )
    }

    @Test
    fun degenerateContainersDoNotThrowOrProduceNegativeSizes() {
        val (clampedX, clampedY) = FloatingSecondScreenGeometry.clampPosition(
            x = -2000f,
            y = 2000f,
            width = 500f,
            height = 400f,
            containerWidth = 200f,
            containerHeight = 150f,
            minVisible = minVis,
        )
        assertTrue(clampedX + 500f >= minVis - 0.01f)
        assertTrue(clampedY <= 150f - minVis + 0.01f)

        val (w, h) = FloatingSecondScreenGeometry.resize(
            startWidth = 300f,
            startHeight = 200f,
            deltaX = -50f,
            deltaY = -50f,
            minWidth = 250f,
            minHeight = 180f,
            maxWidth = 100f,
            maxHeight = 80f,
            chromeHorizontal = chromeH,
            chromeVertical = chromeV,
            keepAspect = true,
        )
        assertTrue(w in 1f..100f)
        assertTrue(h in 1f..80f)
    }
}
