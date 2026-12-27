// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.Shader
import kotlin.math.cos
import kotlin.math.sin

/** The Return of the King: the hero in his ring with his weapon, health, experience, arrows and momentum, from the game's own pieces. */
internal class ReturnOfTheKingGauges : GameGauges() {
    /** The game's lettering has each character in a place of its own. Those of the numbers get cells of one size here. */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        for ((name, picture) in textures) if (name != "letters") put(name, picture)
        textures["letters"]?.let { letters ->
            val cells = Bitmap.createBitmap(DIGITS.columns * DIGITS.width, DIGITS.height, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(cells)
            for ((i, from) in PLACES.withIndex()) {
                val x = i * DIGITS.width + (DIGITS.width - from.width) / 2
                canvas.drawBitmap(
                    letters, Rect(from.x, from.y, from.x + from.width, from.y + from.height),
                    Rect(x, from.down, x + from.width, from.down + from.height), null,
                )
            }
            put(DIGITS.name, cells)
        }
    }

    override fun draws(pictures: Pictures): Set<Item> = if (NEEDED.all { it in pictures }) setOf(Item.Health) else emptySet()

    override val bar = BarColours(NIGHT, Pen.INK, GOLD)

    private val night = Paint().apply {
        shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, NIGHT, 0xff241a10.toInt(), Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(night)

    override fun Pen.draw(v: GamePanelFrame) {
        fun value(at: Int) = v.values[Field.Points.ordinal + at]
        val k = grow(5.4f, 5.7f)
        val middle = at(400f)

        // The game has the experience above, filling up from the right, and health below.
        val top = at(60f) - grow(0f, 30f)
        if (value(NEEDED_POINTS) >= 0) number("${value(POINTS)}/${value(NEEDED_POINTS)}", 1220f, top + 34f, 96f, CREAM, Paint.Align.RIGHT)
        bar(60f, if (value(NEEDED_POINTS) >= 0) top + 92f else top, 1160f, grow(56f, 70f), value(EXPERIENCE) / 1000f, true, SKY, BLUE)
        val health = value(HEALTH) / 1000f
        val high = grow(84f, 100f)
        bar(60f, at(748f) + grow(0f, 30f) - high, 1160f, high, health, false, colorOf(health), GREEN)

        hero(value(HERO), value(WEAPON), k, middle)
        if (value(ARROWS) >= 0) number("${value(ARROWS)}", 160f, middle + 36 * k, 100f, CREAM, Paint.Align.CENTER)
        momentum(1120f, middle, k, value(MOMENTUM) / 1000f)
    }

    /** What the game has around the hero's head, [k] times as large and with the middle of his ring at [y]. */
    private fun Pen.hero(hero: Int, weapon: Int, k: Float, y: Float) {
        fun piece(name: String, x: Float, down: Float, w: Int = 64, h: Int = 64) =
            picture(name, 480 + (x - RING_X) * k, y + (down - RING_Y) * k, w * k, h * k)
        piece("orname01", 57.2f, 380f, 128)
        WEAPONS.getOrNull(weapon)?.let { piece(it.name, it.x, it.y, it.width, it.height) }
        piece("colorund", 67f, 384f)
        HEROES.getOrNull(hero)?.let { piece(it, if (hero == 0) 72f else 70f, if (hero < 2) 384f else 385f) }
        piece("headring", 65f, 382f)
        piece("star", 93f, 372f, 32, 32)
    }

    /** The ring that fills up clockwise from its left with every hit, from red to green. */
    private fun Pen.momentum(x: Float, y: Float, k: Float, part: Float) {
        for (i in 0 until STEPS) {
            val from = i / STEPS.toFloat()
            if (from >= part) break
            // A little of the next one, so that no gap shows between them.
            val until = minOf(from + 1.2f / STEPS, part)
            path.rewind()
            for ((step, at) in listOf(from, until).withIndex()) {
                val turn = at * 2 * Math.PI.toFloat() + Math.PI.toFloat()
                val inner = 13f * k
                val outer = 21.5f * k
                val a = if (step == 0) inner else outer
                val b = if (step == 0) outer else inner
                if (step == 0) path.moveTo(x + cos(turn) * a, y + sin(turn) * a) else path.lineTo(x + cos(turn) * a, y + sin(turn) * a)
                path.lineTo(x + cos(turn) * b, y + sin(turn) * b)
            }
            path.close()
            fill(between(from))
            canvas.drawPath(path, paint)
        }
        picture("image", x - 23.5f * k, y - 23 * k, 64 * k, 64 * k)
    }

    /** Red at the start of the ring, orange after a quarter, green from a little over the half on. */
    private fun between(at: Float): Int {
        val part = (at / .6f).coerceAtMost(1f)
        val red = (255 - 200 * part).toInt()
        val green = (20 + 190 * part).toInt()
        return 0xff000000.toInt() or (red shl 16) or (green shl 8)
    }

    /** The game's own limits. */
    private fun colorOf(health: Float): Int = if (health < .45f) RED else if (health < .6f) YELLOW else LEAF

    /** A bar with a point at the right end, or at the left one when it fills up from the right. */
    private fun Pen.bar(x: Float, y: Float, w: Float, h: Float, part: Float, fromRight: Boolean, color: Int, frame: Int) {
        shape(x, y, w, h, fromRight)
        fill(EMPTY)
        canvas.drawPath(path, paint)
        box(if (fromRight) x + h / 2 else x, y, w - h / 2, h, EMPTY, 0f)
        if (part > 0) {
            val long = (w * part).coerceAtLeast(h / 2)
            shape(if (fromRight) x + w - long else x, y, long, h, fromRight)
            fill(color)
            canvas.drawPath(path, paint)
        }
        shape(x, y, w, h, fromRight)
        stroke(frame, 7f)
        canvas.drawPath(path, paint)
    }

    private fun Pen.shape(x: Float, y: Float, w: Float, h: Float, pointLeft: Boolean) {
        val flat = if (pointLeft) x + w else x
        val point = if (pointLeft) x else x + w
        val shoulder = if (pointLeft) x + h / 2 else x + w - h / 2
        path.rewind()
        path.moveTo(flat, y)
        path.lineTo(shoulder, y)
        path.lineTo(point, y + h / 2)
        path.lineTo(shoulder, y + h)
        path.lineTo(flat, y + h)
        path.close()
    }

    /** A number in the game's lettering, [size] from the top of the highest to the bottom of the lowest, around [y]. */
    private fun Pen.number(text: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align) {
        val natural = pictures.width(DIGITS, text)
        val wide = if (natural > 0) natural * size / DIGITS.height else text.length * size * .6f
        val left = if (align == Paint.Align.RIGHT) x - wide else x - wide / 2
        if (!pictures.text(canvas, DIGITS, text, left, y - size / 2, size * DIGITS.width / DIGITS.height, size, color)) {
            label(text, x, y + size * .3f, size * .85f, color, align, bold = true)
        }
    }

    /** Where a character is on the game's sheet, and how far below the top of the line it starts. */
    private class Place(val x: Int, val y: Int, val width: Int, val height: Int, val down: Int)

    /** Where the game has a weapon, on its screen of 512 by 448. */
    private class Weapon(val name: String, val x: Float, val y: Float, val width: Int = 64, val height: Int = 64)

    internal companion object {
        const val HERO = 0
        const val WEAPON = 1
        const val HEALTH = 2
        const val MOMENTUM = 3
        const val EXPERIENCE = 4
        const val ARROWS = 5
        const val POINTS = 6
        const val NEEDED_POINTS = 7

        /** The middle of the hero's ring on the game's screen. */
        private const val RING_X = 86f
        private const val RING_Y = 402.5f
        private const val STEPS = 48

        private const val NIGHT = 0xff0b0d10.toInt()
        private const val GOLD = 0xffe6c878.toInt()
        private const val CREAM = 0xfff6eea6.toInt()
        private const val EMPTY = 0xff1b2028.toInt()
        private const val SKY = 0xff4a82ba.toInt()
        private const val BLUE = 0xff1a3aa8.toInt()
        private const val GREEN = 0xff0f8a14.toInt()
        private const val LEAF = 0xff4a9c3d.toInt()
        private const val YELLOW = 0xffcccc00.toInt()
        private const val RED = 0xffe61a00.toInt()

        private val HEROES = listOf("gandalf", "aragorn", "gimli", "sam", "legolas", "frodo", "pippin", "merry", "faramir")
        private val WEAPONS = listOf(
            Weapon("staff", 23f, 391f, 64, 32), Weapon("sword1", 18f, 378f), Weapon("axe", 21f, 375f, 128), Weapon("bow", 18f, 378f),
            Weapon("sword2", 18f, 384f), Weapon("swordsam", 18f, 393f, 64, 32), Weapon("swordfar", 18f, 393f), Weapon("swordmer", 18f, 393f),
            Weapon("swordpip", 18f, 393f),
        )

        private val PLACES = listOf(
            Place(430, 1, 21, 19, 7), Place(452, 1, 14, 19, 7), Place(172, 1, 17, 19, 7), Place(332, 21, 16, 21, 7), Place(178, 44, 19, 24, 7),
            Place(294, 21, 18, 21, 7), Place(158, 44, 18, 24, 2), Place(364, 1, 16, 19, 7), Place(26, 44, 16, 22, 4), Place(394, 44, 18, 26, 6),
            Place(138, 158, 16, 34, 0),
        )
        private val DIGITS = Sheet("digits", "0123456789/", 11, 24, 34, shaped = true, gap = 1)

        val NEEDED = HEROES + WEAPONS.map { it.name } + listOf("digits", "headring", "colorund", "orname01", "star", "image")
    }
}
