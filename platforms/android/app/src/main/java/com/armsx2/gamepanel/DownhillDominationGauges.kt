// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import java.util.Locale

/** Downhill Domination: the course with everyone on it, his place, and the computer on his handlebar. */
internal class DownhillDominationGauges : GameGauges() {
    override fun draws(pictures: Pictures): Set<Item> = if (NEEDED.all { it in pictures }) DRAWN else emptySet()

    override val bar = BarColours(0xff14121f.toInt(), Pen.INK, 0xffffa21f.toInt())

    private val dusk = Paint().apply {
        shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, 0xff4a3c5c.toInt(), 0xff17131f.toInt(), Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(dusk)

    override fun Pen.draw(v: GamePanelFrame) {
        fun value(at: Int) = v.values[Field.Points.ordinal + at]

        val riders = value(RIDERS)
        course((0 until riders).map { value(DESCENTS + it) })
        number("${value(PLACE)}", 196f, at(496f), 124f, LIT, CENTER)
        box(116f, at(496f) + 138, 160f, 8f, LIT, 4f)
        number("$riders", 196f, at(496f) + 160, 74f, LIT, CENTER)
        weapon(value(WEAPON), value(BOTTLES), v.text(DESCENTS + 10, 3))
        computer(value(HEALTH), value(BOOST))

        val top = at(436f) - 212
        number("${value(SPEED)}", 896f, top, 168f, DARK, RIGHT)
        sign("mph", 916f, top + 122, 46f, DARK)
        val seconds = value(SECONDS)
        number("%02d:%02d".format(Locale.ROOT, seconds / 60, seconds % 60), 871f, top + 200, 96f, DARK, CENTER)
        box(706f, top + 318, 330f, 7f, DARK, 3f)
        number("${value(SCORE)}", 946f, top + 346, 68f, DARK, RIGHT)
        sign("pts", 960f, top + 379, 35f, DARK)
    }

    /** The bend of the game's own bar, from the start at the top to the finish. */
    private fun Pen.course(descents: List<Int>) {
        for ((color, width) in listOf(EDGE to 40f, TRACK to 26f)) {
            path.rewind()
            for ((i, point) in BEND.withIndex()) if (i == 0) path.moveTo(point.first, at(point.second)) else path.lineTo(point.first, at(point.second))
            stroke(color, width)
            canvas.drawPath(path, paint)
            for (end in listOf(BEND.first(), BEND.last())) disc(end.first, at(end.second), width / 2, color)
        }
        for ((i, down) in descents.withIndex().reversed()) {
            if (down < 0) continue
            val (x, y) = along(down / 1000f)
            if (i > 0) {
                disc(x, at(y), 13f, BLACK_RIM)
                disc(x, at(y), 10f, OTHER)
            } else {
                disc(x, at(y), 23f, Pen.INK)
                disc(x, at(y), 18f, HIMSELF)
            }
        }
    }

    /** What his fist, foot or hip does next, or what he holds, on the tab over the computer. */
    private fun Pen.weapon(weapon: Int, bottles: Int, translated: String) {
        val y = at(112f)
        box(700f, y - 50, 470f, 92f, TAB, 40f)
        val name = translated.ifEmpty { NAMES.getOrElse(weapon) { "" } } + if (weapon == BOTTLE && bottles > 0) " $bottles" else ""
        label(name, 935f, y + 17, 62f, NAME, Paint.Align.CENTER, bold = true)
    }

    private fun Pen.computer(health: Int, boost: Int) {
        val middle = at(436f)
        case(middle, 0f, RIM)
        case(middle, 10f, SHELL)
        stroke(SHINE, 12f)
        canvas.drawLine(700f, middle - 252, 1042f, middle - 252, paint)
        box(646f, middle - 240, 450f, 500f, FRAME, 60f)
        box(658f, middle - 228, 426f, 476f, GLASS, 50f)
        for (i in 0 until LAMPS) {
            val lit = (health * LAMPS / 1000f - i).coerceIn(0f, 1f)
            val x = 546f + i * 8
            val y = middle + 158 - i * 84
            box(x, y, 66f, 66f, LAMP_RIM, 12f)
            box(x + 6, y + 6, 54f, 54f, SOCKET, 8f)
            if (lit > 0) box(x + 6, y + 6, 54f, 54f, (lit * 255).toInt() shl 24 or LAMP, 8f)
        }
        for ((i, color) in BOOSTS.withIndex()) {
            val lit = (boost * BOOSTS.size / 1000f - i).coerceIn(0f, 1f)
            val y = middle - 196 + i * 45
            val wide = 58f + i * 4
            box(1112f, y, wide, 38f, SOCKET, 8f)
            if (lit > 0) box(1112f, y, wide, 38f, (lit * 255).toInt() shl 24 or color, 8f)
        }
    }

    /** The case is narrower at the top. */
    private fun Pen.case(middle: Float, inset: Float, color: Int) {
        val top = middle - 268 + inset
        val bottom = middle + 304 - inset
        path.rewind()
        path.moveTo(700f, top)
        path.lineTo(1044f, top)
        path.cubicTo(1140f - inset, top, 1178f - inset, middle - 220, 1190f - inset, middle - 140)
        path.lineTo(1232f - inset, middle + 170)
        path.cubicTo(1240f - inset, middle + 270, 1190f - inset, bottom, 1090f, bottom)
        path.lineTo(654f, bottom)
        path.cubicTo(554f + inset, bottom, 500f + inset, middle + 270, 508f + inset, middle + 170)
        path.lineTo(554f + inset, middle - 140)
        path.cubicTo(566f + inset, middle - 220, 604f + inset, top, 700f, top)
        fill(color)
        canvas.drawPath(path, paint)
    }

    /** A number in the game's digits, each in a cell as wide as the widest. */
    private fun Pen.number(text: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align) {
        val unit = size / DIGIT_HEIGHT
        fun wide(c: Char) = if (c == ':') COLON_CELL * unit else CELL * unit
        val whole = text.sumOf { wide(it).toDouble() }.toFloat() - GAP * unit
        var left = if (align == RIGHT) x - whole else x - whole / 2
        for (c in text) {
            if (c == ':') {
                picture("colon", left + 4 * unit, y + 12 * unit, 5 * unit, 18 * unit, color)
            } else {
                val w = (if (c == '1') 7 else 24) * unit
                picture("d$c", left + 24 * unit - w, y, w, size, color)
            }
            left += wide(c)
        }
    }

    private fun Pen.sign(name: String, x: Float, y: Float, size: Float, color: Int) {
        picture(name, x, y, size * SIGN_WIDTHS.getValue(name) / SIGN_HEIGHT, size, color)
    }

    internal companion object {
        const val SPEED = 0
        const val SECONDS = 1
        const val SCORE = 2
        const val HEALTH = 3
        const val BOOST = 4
        const val WEAPON = 5
        const val BOTTLES = 6
        const val PLACE = 7
        const val RIDERS = 8
        const val DESCENTS = 9

        private const val BOTTLE = 4
        private val NAMES = listOf("Punch", "Kick", "Check", "Stick", "Bottle")

        private val DRAWN = setOf(Item.Map, Item.Rank, Item.Speed, Item.Clock, Item.Score, Item.Health, Item.Energy, Item.Weapon)
        val NEEDED = (0..9).map { "d$it" } + listOf("colon", "mph", "pts")

        private val BEND = listOf(96f to 68f, 178f to 300f, 232f to 318f, 328f to 530f, 382f to 548f, 464f to 740f)

        /** Where on the bend somebody is who has come down this much of the height. */
        fun along(down: Float): Pair<Float, Float> {
            val y = BEND.first().second + (BEND.last().second - BEND.first().second) * down.coerceIn(0f, 1f)
            val (from, to) = BEND.zipWithNext().first { y <= it.second.second }
            return from.first + (to.first - from.first) * (y - from.second) / (to.second - from.second) to y
        }

        private val CENTER = Paint.Align.CENTER
        private val RIGHT = Paint.Align.RIGHT

        // In pixels of the game's pictures.
        private const val DIGIT_HEIGHT = 42f
        private const val CELL = 28f
        private const val COLON_CELL = 13f
        private const val GAP = 4f
        private const val SIGN_HEIGHT = 19f
        private val SIGN_WIDTHS = mapOf("mph" to 61f, "pts" to 50f)

        private const val LAMPS = 5
        private const val LAMP = 0x18d820

        /** From the first on, as the game colours them. */
        private val BOOSTS = listOf(0x909000, 0xa0a000, 0xb4b000, 0xc8c000, 0xeab400, 0xffa800, 0xff9e00, 0xff6a00, 0xff3600, 0xff1000)

        private const val LIT = 0xffa8ce9b.toInt()
        private const val DARK = 0xff1f1f1f.toInt()
        private const val GLASS = 0xff87987d.toInt()
        private const val FRAME = 0xff0c0c12.toInt()
        private const val SHELL = 0xff1c1a2a.toInt()
        private const val SHINE = 0xff5a5668.toInt()
        private const val RIM = 0xff2e2b52.toInt()
        private const val LAMP_RIM = 0xff3a5048.toInt()
        private const val SOCKET = 0xff08080a.toInt()
        private const val TAB = 0xff231f2b.toInt()
        private const val NAME = 0xffb4b4e4.toInt()
        private const val EDGE = 0xff4c8a54.toInt()
        private const val TRACK = 0xff221d24.toInt()
        private const val BLACK_RIM = 0xff101010.toInt()
        private const val OTHER = 0xff20e030.toInt()
        private const val HIMSELF = 0xffff2020.toInt()
    }
}
