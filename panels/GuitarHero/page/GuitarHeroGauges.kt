// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import kotlin.math.floor

/** The score, multiplier tube and the five lamps of the solo guitar. */
internal class GuitarHeroGauges : GameGauges() {
    override val bar = BarColours(CABINET, LIME, BRASS)

    override fun draws(pictures: Pictures) = setOf(Item.Score)

    override fun Pen.ground() {
        canvas.drawColor(CABINET)
        val first = floor((left + top) / 28f).toInt()
        val last = ((right + bottom) / 28f).toInt()
        for (i in first..last) {
            val x = i * 28f
            line(x - top, top, x - bottom, bottom, 0x443f5050, 6f)
            line(1280f - x + top, top, 1280f - x + bottom, bottom, 0x50000000, 8f)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = GuitarHeroFrame(v)
        val factor = panel.factor
        val powered = panel.shown != 0
        val tube = if (powered) "star$factor" else "x$factor"
        val lamps = when {
            powered -> "blue"
            factor == 4 -> "violet"
            factor == 3 -> "green"
            else -> "amber"
        }
        val halves = panel.progress
        val width = grow(1024f, 1140f)
        val x = 640f - width / 2
        val k = width / 128f
        fun sprite(name: String, left: Int, y: Int, side: Int) {
            val h = side * 6.25f * tall
            val top = at(y * 6.25f)
            canvas.save()
            canvas.scale(1f, -1f, 0f, top + h / 2)
            picture(name, x + left * k, top, side * k, h)
            canvas.restore()
        }

        if ("board" in pictures && tube in pictures && (0..2).all { "$lamps$it" in pictures }) {
            // The tube lies behind the opening in the cabinet. The sprites run from the bottom up.
            sprite(tube, 35, 45, 64)
            sprite("board", 0, 0, 128)
            for (i in 0..4) {
                val level = (halves - 2 * i).coerceIn(0, 2)
                for (j in 0..level) sprite("$lamps$j", 0, 100 - i * 15, 16)
            }
        } else {
            cabinet(factor, lamps, halves)
        }

        val score = panel.score.toString()
        val cell = minOf(16f, 86f / score.length) * k
        val end = x + 112f * k
        if (!pictures.text(canvas, DIGITS, score, end - score.length * cell, at(128f), cell, 122f * tall, 0))
            label(score, end, at(239f), 148f * tall, LIME, Pen.RIGHT, bold = true, width = 86f * k)
    }

    private fun Pen.cabinet(factor: Int, lamps: String, halves: Int) {
        val glow = when (lamps) {
            "blue" -> 0xff69e8ff.toInt()
            "violet" -> 0xffff93dc.toInt()
            "green" -> LIME
            else -> 0xffffc65e.toInt()
        }
        box(168f, at(22f), 984f, 756f * tall, BRASS, 45f)
        box(178f, at(32f), 964f, 736f * tall, BLACK, 37f)
        box(192f, at(46f), 936f, 708f * tall, 0xff253137.toInt(), 25f)
        box(214f, at(94f), 892f, 180f * tall, BLACK, 18f)
        for (x in listOf(212f, 1108f)) for (y in listOf(at(67f), at(733f))) {
            disc(x, y, 11f, BRASS)
            line(x - 6f, y + 6f, x + 6f, y - 6f, BLACK, 4f)
        }
        val middle = at(510f)
        disc(660f, middle, 194f * tall, BRASS)
        disc(660f, middle, 184f * tall, BLACK)
        disc(660f, middle, 150f * tall, 0xff291911.toInt())
        label("×$factor", 660f, at(580f), 200f * tall, glow, Pen.CENTER, bold = true)
        for (i in 0..4) {
            val y = at(658f - i * 82f)
            box(76f, y - 34f, 120f, 68f, BLACK, 26f)
            box(85f, y - 25f, 102f, 50f, 0xff572e1a.toInt(), 22f)
            val level = (halves - 2 * i).coerceIn(0, 2)
            if (level > 0) box(85f, y - 25f, 102f, 25f * level, glow, 22f)
        }
    }

    private companion object {
        const val CABINET = 0xff10181d.toInt()
        const val BLACK = 0xff07090b.toInt()
        const val BRASS = 0xffcca75e.toInt()
        const val LIME = 0xffc4f57b.toInt()
        val DIGITS = Sheet("digits", "0123456789", 10, 25, 32)
    }
}
