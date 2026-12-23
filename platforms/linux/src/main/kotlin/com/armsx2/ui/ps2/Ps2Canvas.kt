// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.ui.ps2

import org.jetbrains.skia.BlendMode
import org.jetbrains.skia.Canvas
import org.jetbrains.skia.Paint
import org.jetbrains.skia.Point

// PS2 Mode is not offered on Linux, but it is compiled with the rest and draws on Android's canvas. Here the canvas is Skia's.

internal fun Canvas.drawText(s: String, x: Float, y: Float, p: android.graphics.Paint) {}
internal fun Canvas.drawText(c: CharArray, i: Int, n: Int, x: Float, y: Float, p: android.graphics.Paint) {}
internal fun Canvas.drawGouraud(pos: FloatArray, col: IntArray) {
    drawTriangles(Array(pos.size / 2) { Point(pos[2 * it], pos[2 * it + 1]) }, col, null, null, BlendMode.MODULATE, Paint())
}
