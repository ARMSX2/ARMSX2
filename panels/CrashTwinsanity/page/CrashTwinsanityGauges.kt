// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

/** Crash Twinsanity: the rings of its pause menu with the title of the place, its gems along their edge, and the counters. */
internal class CrashTwinsanityGauges : GameGauges() {
    override fun draws(pictures: Pictures): Set<Item> = if (NEEDED.all { it in pictures }) setOf(Item.Score) else emptySet()

    override val bar = BarColours(0xff1c1238.toInt(), Pen.INK, 0xffff9d2a.toInt())

    private val dusk = Paint().apply {
        shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, 0xff1c1238.toInt(), 0xff10386e.toInt(), Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(dusk)

    override fun Pen.draw(v: GamePanelFrame) {
        fun value(at: Int) = v.values[Field.Points.ordinal + at]

        rings()
        val title = grow(400f, 470f)
        picture("title${value(TITLE)}", 570f - title / 2, at(380f) - title / 2, title, title)
        gems(value(GEMS))

        val percent = at(560f)
        ball(870f, percent, 108f)
        number("${value(PERCENT)}%", 870f, percent, 66f, Paint.Align.CENTER)

        val wumpa = at(130f)
        val lives = at(400f)
        val crystals = at(670f)
        for ((x, y) in listOf(210f to wumpa, 190f to lives, 210f to crystals)) ball(x, y, 105f)
        picture("wumpa", 210f, wumpa - 86, 86f, 172f)
        if (value(WUMPA) >= 0) number("${value(WUMPA)}", 204f, wumpa, 80f, Paint.Align.RIGHT)
        if (value(HEAD) < HEADS) picture("head${value(HEAD)}", 176f, lives - 74, 148f, 148f)
        if (value(LIVES) >= 0) number("${value(LIVES)}", 184f, lives, 80f, Paint.Align.RIGHT)
        picture("crystal", 184f, crystals - 96, 160f, 192f)
        number("${value(CRYSTALS)}", 194f, crystals, 80f, Paint.Align.RIGHT)
    }

    private fun Pen.oval(across: Float, down: Float, color: Int) {
        fill(color)
        canvas.drawRoundRect(640f - across, MIDDLE - down, 640f + across, MIDDLE + down, across, down, paint)
    }

    private fun Pen.rings() {
        val shade = GamePanelFit.HEIGHT / 2 * tall
        oval(478f, shade - 32, WHITE)
        oval(468f, shade - 42, BLUE)
        oval(392f, shade - 106, WHITE)
        oval(286f, shade - 190, BLUE)
    }

    /** From the top down in the order of the game's menu. */
    private fun Pen.gems(found: Int) {
        path.rewind()
        for (step in -52..52 step 4) along(step.toFloat()) { x, y -> if (step == -52) path.moveTo(x, y) else path.lineTo(x, y) }
        for ((color, width) in listOf(WHITE to 124f, TEAL to 108f)) {
            stroke(color, width)
            canvas.drawPath(path, paint)
        }
        for ((i, gem) in GEM_ORDER.withIndex()) along((i - 2.5f) * 20) { x, y ->
            picture(if (found shr gem and 1 != 0) "gem$gem" else "nogem", x - 50, y - 50, 100f, 100f)
        }
    }

    /** The place on the band of gems at an angle from its middle. */
    private inline fun Pen.along(degrees: Float, act: (Float, Float) -> Unit) {
        val angle = degrees * PI.toFloat() / 180
        act(640 + 560 * cos(angle), MIDDLE + 340 * tall * sin(angle))
    }

    private fun Pen.ball(x: Float, y: Float, radius: Float) {
        disc(x, y, radius, WHITE)
        disc(x, y, radius - 9, BLUE)
    }

    /** A number in the game's digits, [size] high with its middle at [y]. */
    private fun Pen.number(text: String, x: Float, y: Float, size: Float, align: Paint.Align) {
        val cell = size * DIGITS.width / DIGITS.height
        val wide = pictures.width(DIGITS, text) * cell / DIGITS.width
        val left = if (align == Paint.Align.RIGHT) x - wide else x - wide / 2
        if (!pictures.text(canvas, DIGITS, text, left, y - size / 2, cell, size, 0)) {
            label(text, x, y + size * 0.36f, size, ORANGE, align, bold = true)
        }
    }

    internal companion object {
        const val WUMPA = 0
        const val LIVES = 1
        const val HEAD = 2
        const val TITLE = 3
        const val CRYSTALS = 4
        const val GEMS = 5
        const val PERCENT = 6
        const val HEADS = 6

        /** Yellow, red, purple, green, clear, and blue. */
        val GEM_ORDER = listOf(5, 4, 3, 2, 1, 0)

        private const val MIDDLE = GamePanelFit.HEIGHT / 2
        private const val BLUE = 0xff1070c8.toInt()
        private const val WHITE = 0xffd8dce4.toInt()
        private const val TEAL = 0xff30b8a4.toInt()
        private const val ORANGE = 0xffff7a1a.toInt()

        private val DIGITS = Sheet("digits", "0123456789%", 11, 36, 46, shaped = true, gap = -3)

        val NEEDED = listOf("digits", "wumpa", "crystal", "nogem") + (0..5).map { "gem$it" } + (0..5).map { "head$it" } + (0..16).map { "title$it" }
    }
}
