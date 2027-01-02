// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+
package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RectF

/** Paint a single filtered field layer. Only rebuild it if the height grid
 * changes. Player movement and opening a portal do not change this grid. */
internal class FieldTerrain {
    private val last = IntArray(256)
    private var image: Bitmap? = null
    private val filter by lazy { Paint(Paint.FILTER_BITMAP_FLAG) }

    fun reset() { image = null }

    private fun changed(d: DotHackInfectionFrame): Boolean {
        if (image == null) return true
        for (i in last.indices) if (d.roomRect(i) != last[i]) return true
        return false
    }

    // DrawHeightOnMiniMap uses the light half of the field palette. Smooth
    // each quantized slope with a 1:2:1 kernel, keeping the edges clamped.
    internal fun pixels(d: DotHackInfectionFrame): IntArray {
        fun height(x: Int, y: Int) = when (d.cell(y.coerceIn(0, 63) * 64 + x.coerceIn(0, 63))) {
            2 -> 13
            3 -> 40
            else -> 0
        }
        fun row(x: Int, y: Int) = height(x - 1, y) + 2 * height(x, y) + height(x + 1, y)
        return IntArray(64 * 64) { i ->
            val x = i % 64
            val y = i / 64
            val h = (row(x, y - 1) + 2 * row(x, y) + row(x, y + 1) + 8) / 16
            0x9b786537.toInt() + (h shl 16) + (h * 45 / 40 shl 8) + h * 48 / 40
        }
    }

    fun draw(pen: Pen, d: DotHackInfectionFrame, y: Float, x0: Int, y0: Int, side: Int) {
        if (changed(d)) {
            val small = Bitmap.createBitmap(pixels(d), 64, 64, Bitmap.Config.ARGB_8888)
            image = Bitmap.createScaledBitmap(small, 320, 320, true)
            for (i in last.indices) last[i] = d.roomRect(i)
        }
        val source = Rect(x0, y0, x0 + side, y0 + side)
        pen.canvas.drawBitmap(image ?: return, source, RectF(38f, y + 6, 582f, y + 550), filter)
    }
}
