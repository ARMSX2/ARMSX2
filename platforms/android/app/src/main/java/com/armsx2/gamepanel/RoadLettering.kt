// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint

/**
 * One of a game's own fonts as the reader has made a picture of it: GamePanels::NeedForSpeed::Font. A cell is [width] by [height]
 * pixels there, and its capitals reach from the line [top] to [base].
 */
internal class RoadLettering(
    name: String, characters: String, columns: Int, width: Int, height: Int, val top: Int, val base: Int, gap: Int = 0, space: Int = width / 3,
    loose: Boolean = false,
) {
    val sheet = Sheet(name, characters, columns, width, height, shaped = true, gap = gap, space = space, loose = loose)

    companion object {
        // GamePanels::NeedForSpeed::FONT_CHARACTERS and DIGIT_CHARACTERS
        const val CHARACTERS = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.,:;/+-%&'!?()$#"
        const val DIGITS = "0123456789NR"

        /** How high the capitals of the device's font are, so that a text without the game's letters has the same size. */
        const val CAPITALS = .72f
    }
}

/**
 * Text in a game's own letters on the baseline [y], as large as [Pen.label] writes it with this [size], and smaller where it would be
 * wider than [width]. In the device's font while the letters are missing. Returns how wide it is.
 */
internal fun Pen.write(
    font: RoadLettering, s: String, x: Float, y: Float, size: Float, color: Int = Pen.INK, align: Paint.Align = Paint.Align.LEFT,
    width: Float = Float.MAX_VALUE,
): Float {
    var k = size * RoadLettering.CAPITALS / (font.base - font.top)
    val natural = pictures.width(font.sheet, s) * k
    if (natural > 0) {
        val fit = if (natural > width) width / natural else 1f
        k *= fit
        val wide = natural * fit
        val left = when (align) {
            Paint.Align.LEFT -> x
            Paint.Align.CENTER -> x - wide / 2
            Paint.Align.RIGHT -> x - wide
        }
        if (pictures.text(canvas, font.sheet, s, left, y - font.base * k, font.sheet.width * k, font.sheet.height * k, color)) return wide
    }
    label(s, x, y, size, color, align, bold = true, width = width)
    return paint.measureText(s)
}
