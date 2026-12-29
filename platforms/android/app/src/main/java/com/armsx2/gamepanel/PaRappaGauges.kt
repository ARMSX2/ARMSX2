// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import kotlin.math.floor

/** The rating reel and score, or the orange and green counters of a match. */
internal class PaRappaGauges : GameGauges() {
    override val bar = BarColours(GROUND, WHITE, GOLD)

    override fun draws(pictures: Pictures) = setOf(Item.Rank, Item.Score)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        for (y in floor(top / 60).toInt()..(bottom / 60).toInt()) {
            for (x in floor(left / 60).toInt() - 1..(right / 60).toInt())
                disc(x * 60f + (y and 1) * 30f, y * 60f, 5f, 0x2cae89ff)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val versus = v[Field.Members] == 2
        val upper = at(208f)
        val lower = at(590f)
        rotated(-1.5f, 640f, upper) {
            if (versus) {
                counter(upper, ORANGE, "1P", v.values[Field.Points.ordinal + 1])
                points(upper, v[Field.Score], v[Field.Shown] and 1 != 0)
            } else {
                counter(upper, VIOLET, "RATING")
                rating(upper, v[Field.Rank])
            }
        }
        rotated(1.5f, 640f, lower) {
            if (versus) {
                counter(lower, GREEN, "2P", v.values[Field.Points.ordinal + 2])
                points(lower, v[Field.Points], v[Field.Shown] and 2 != 0)
            } else {
                counter(lower, VIOLET, "SCORE")
                points(lower, v[Field.Score], v[Field.Shown] and 1 != 0)
            }
        }
    }

    private fun Pen.counter(y: Float, colour: Int, caption: String, position: Int = -1) {
        box(46f, y - 151f * tall, 1188f, 330f * tall, 0x83000000.toInt(), 154f)
        box(38f, y - 166f * tall, 1196f, 332f * tall, INK, 158f)
        box(47f, y - 157f * tall, 1178f, 314f * tall, colour, 152f)
        box(47f, y - 157f * tall, 1178f, 314f * tall, 0x650c0020, 152f)
        box(50f, y - 157f * tall, 1172f, 282f * tall, colour, 138f)
        box(112f, y - 145f * tall, 1038f, 44f * tall, 0x48ffffff, 24f)
        box(280f, y - 134f * tall, 857f, 268f * tall, 0x660c0020, 54f)
        box(290f, y - 122f * tall, 837f, 244f * tall, INK, 44f)
        label(caption, 170f, y + 18f * tall, 54f * tall, WHITE, Pen.CENTER, bold = true, width = 184f)
        // In a match each counter rises and falls on the game screen. Keep the numbers still and move the marker.
        if (position >= 0) {
            val level = y + (90f - position * 180f / 833) * tall
            box(1161f, y - 98f * tall, 16f, 196f * tall, INK, 8f)
            disc(1169f, level, 19f, INK)
            disc(1169f, level, 12f, WHITE)
        }
    }

    private fun Pen.rating(y: Float, offset: Int) {
        val height = 218f * tall
        val width = 790f
        val x = 709f
        // The game stores the strip on its side. Each of its five ratings spans 24 columns.
        if (pictures.widthOf("rating") != null) {
            rotated(90f, x, y) {
                pictures.part(canvas, "rating", offset, 0, offset + 24, 88, x - height / 2, y - width / 2, height, width)
            }
        } else {
            val row = (offset + 12) / 24
            label(RATINGS[row], x, y + 77f * tall, 210f * tall, COLOURS[row], Pen.CENTER, bold = true, width = 742f)
        }
    }

    private fun Pen.points(y: Float, amount: Int, change: Boolean) {
        val text = if (change && amount > 0) "+$amount" else amount.toString()
        val colour = when {
            amount < 0 -> LOSS
            change -> GAIN
            else -> GOLD
        }
        val cell = 126f
        val end = 1084f
        val height = 204f * tall
        if (!pictures.text(canvas, DIGITS, text, end - text.length * cell, y - height / 2, cell, height, colour))
            label(text, end, y + 77f * tall, 210f * tall, colour, Pen.RIGHT, bold = true, width = 738f)
    }

    private companion object {
        const val INK = 0xff100921.toInt()
        const val GROUND = 0xff29164c.toInt()
        const val WHITE = 0xfffff9ee.toInt()
        const val GOLD = 0xffffb22e.toInt()
        const val GAIN = 0xffa4baff.toInt()
        const val LOSS = 0xffff526c.toInt()
        const val VIOLET = 0xff843cff.toInt()
        const val ORANGE = 0xfff34b12.toInt()
        const val GREEN = 0xff0aa62a.toInt()
        val RATINGS = listOf("Cool", "Good", "Bad", "Awful", "----")
        val COLOURS = intArrayOf(0xff83f7ff.toInt(), 0xff8df0a3.toInt(), 0xffffef64.toInt(), 0xffff84b6.toInt(), 0xffdca6ff.toInt())
        val DIGITS = Sheet("digits", "0123456789+-", 12, 13, 24, gap = 2)
    }
}
