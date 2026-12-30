// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader

/** LEGO Batman: the two heroes in their rings with their hearts and studs, below the signal in the sky. */
internal class LegoBatmanGauges : GameGauges() {
    override fun draws(pictures: Pictures): Set<Item> = if (NEEDED.all { it in pictures }) setOf(Item.Health) else emptySet()

    override val bar = BarColours(0xff0a1226.toInt(), Pen.INK, YELLOW)

    private val night = Paint().apply {
        shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, 0xff0a1226.toInt(), 0xff24344e.toInt(), Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(night)

    /** One of the two heroes. */
    private class Hero(v: GamePanelFrame, number: Int) {
        private val values = List(VALUES) { v.values[Field.Points.ordinal + number * VALUES + it] }
        val there = values[0] != 0
        val picture = values[1]
        val played = values[2] != 0
        val vehicle = values[3] != 0
        val hearts = values[4]
        val full = values[5]
        val studs = values[6]
        val stud = values[7]
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val factor = v.values[Field.Points.ordinal + FACTOR]
        val sky = at(430f)
        disc(640f, sky, 290f, 0x18fff0a0)
        disc(640f, sky, 262f, 0x20fff0a0)
        picture("bat", 640f - 230, sky - 230, 460f, 460f, 0x90060a14.toInt())

        for (number in 0..1) {
            val hero = Hero(v, number)
            if (hero.there) hero(hero, number, factor, if (number == 0) at(250f) - grow(0f, 122f) else at(634f) + grow(0f, 12f))
        }
    }

    /** The first hero is on the left and the second one on the right, as in the game. */
    private fun Pen.hero(hero: Hero, number: Int, factor: Int, y: Float) {
        val right = number == 1
        fun x(fromEdge: Float, wide: Float) = if (right) 1280f - fromEdge - wide else fromEdge
        val ring = grow(300f, 350f)
        val left = x(40f, ring)
        disc(left + ring / 2, y, ring * 0.44f, 0xb0060a14.toInt())
        if (hero.picture >= 0) picture("hero${hero.picture}", left + ring * 0.11f, y - ring * 0.39f, ring * 0.78f, ring * 0.78f)
        if (!picture("ring$number", left, y - ring / 2, ring, ring)) disc(left + ring / 2, y, ring * 0.4f, if (right) GREEN else BLUE)
        if (!hero.played) disc(left + ring / 2, y, ring * 0.5f, SHADE)

        val row = if (hero.hearts > 0) y - 62 else y
        val beside = ring + 70
        if (hero.studs >= 0) {
            picture("stud${hero.stud}", x(beside, 104f), row - 52, 104f, 104f)
            if (!hero.played) disc(x(beside, 104f) + 52, row, 52f, SHADE)
            number(hero.studs, x(beside + 118, 0f), row, 92f, if (hero.played) YELLOW else PALE, right)
        }
        // What multiplies the studs is beside the hearts, in the game's colour.
        if (hero.played && factor > 1) label("x$factor", x(1240f, 0f), y + 90, 72f, PINK, if (right) Paint.Align.LEFT else Paint.Align.RIGHT, bold = true, width = 176f)
        // Six hearts to a row, and smaller ones when there are two rows.
        val size = if (hero.hearts <= 5) 112f else if (hero.hearts == 6) 88f else 72f
        for (i in 0 until hero.hearts) {
            val side = x(beside + 2 + i % 6 * (size + 12), size)
            heart(hero, i < hero.full, side, y + (if (hero.hearts > 6) -4 else 8) + i / 6 * (size + 4), size)
        }
    }

    private fun Pen.heart(hero: Hero, full: Boolean, x: Float, y: Float, size: Float) {
        val name = (if (hero.vehicle) "silver" else "") + "heart"
        if (!picture(name, x, y, size, size)) disc(x + size / 2, y + size / 2, size * 0.4f, if (full) RED else 0x60e02020)
        // An empty one is the same heart, only darker.
        else if (!full) picture(name, x, y, size, size, 0xa0060a14.toInt())
    }

    /** A number in the game's digits, [size] high with its middle at [y]. [x] is its left end or its [right] one. */
    private fun Pen.number(value: Int, x: Float, y: Float, size: Float, color: Int, right: Boolean) {
        val text = "%,d".format(java.util.Locale.ROOT, value)
        val cell = size * DIGITS.width / DIGITS.height
        val wide = pictures.width(DIGITS, text) * cell / DIGITS.width
        if (wide > 0) {
            val from = if (right) x - wide else x
            pictures.text(canvas, DIGITS, text, from, y - size / 2, cell, size, 0)
            if (color == PALE) pictures.text(canvas, DIGITS, text, from, y - size / 2, cell, size, SHADE)
        } else {
            label(text, x, y + size * 0.32f, size, color, if (right) Paint.Align.RIGHT else Paint.Align.LEFT, bold = true)
        }
    }

    internal companion object {
        const val YELLOW = 0xffffbf00.toInt()
        const val PALE = 0xff96741a.toInt()
        const val BLUE = 0xff1070ff.toInt()
        const val GREEN = 0xff20c810.toInt()
        const val RED = 0xffe02020.toInt()
        const val SHADE = 0x80101a30.toInt()
        const val PINK = 0xffff00ff.toInt()

        const val VALUES = 8

        /** After the values of the two. */
        const val FACTOR = 2 * VALUES

        val DIGITS = Sheet("digits", "0123456789,", 11, 28, 48, shaped = true, gap = 4)

        private val NEEDED = listOf("digits", "bat", "ring0", "ring1", "heart", "silverheart") + (0..3).map { "stud$it" } + (0..115).map { "hero$it" }
    }
}
