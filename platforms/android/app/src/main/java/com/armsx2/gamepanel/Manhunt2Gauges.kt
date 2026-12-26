// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.Shader

/** Manhunt 2: the radar with everyone the game has on it, the weapon in hand with its rounds, and health. */
internal class Manhunt2Gauges : GameGauges() {
    /** The weapon is white with a black shadow. Only the white is kept, for it gets the colour of its place. */
    override fun recolour(name: String, pixels: IntArray) {
        if (name == "weapon") for (i in pixels.indices) pixels[i] = inkOf(pixels[i])
    }

    /** The digits stand anywhere in the game's lettering. Here they get cells of one size. */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        putAll(textures)
        textures["font2"]?.let { letters ->
            val cells = Bitmap.createBitmap(DIGITS.width * 10, DIGITS.height, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(cells)
            for ((i, place) in PLACES.withIndex()) {
                val (from, wide) = place
                val row = ABOVE + if (i < 6) 0 else ROW
                val x = i * DIGITS.width + (DIGITS.width - wide) / 2
                canvas.drawBitmap(letters, Rect(from, row, from + wide, row + DIGITS.height), Rect(x, 0, x + wide, DIGITS.height), null)
            }
            put(DIGITS.name, cells)
        }
    }

    /** Only the weapon changes. */
    override fun stays(name: String): Boolean = name != "weapon"

    override fun needed(v: GamePanelFrame): List<String> = if (v.value(SLOT) > 0) listOf("weapon") else emptyList()

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        add(Item.Health)
        if (MARKS.all { it in pictures }) add(Item.Map)
        if ("font2" in pictures) add(Item.Weapon)
    }

    override val bar = BarColours(0xff120a09.toInt(), 0xffe6e0d6.toInt(), 0xffe8664f.toInt())

    private val night = Paint().apply {
        shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, 0xff1d100e.toInt(), 0xff070505.toInt(), Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(night)

    private val round = Path()

    override fun Pen.draw(v: GamePanelFrame) {
        val middle = GamePanelFit.HEIGHT / 2
        if (v.value(SHOWS_RADAR) != 0) radar(v, pick(396f, 410f), middle, pick(352f, 386f))
        if (v.value(SLOT) > 0) weapon(v, middle)
        if (v.value(SHOWS_BAR) != 0) health(v, middle)
    }

    private fun GamePanelFrame.value(at: Int) = values[Field.Points.ordinal + at]

    // ---- The radar ----

    private fun Pen.radar(v: GamePanelFrame, x: Float, y: Float, radius: Float) {
        disc(x, y, radius, RIM)
        disc(x, y, radius - 5, FIELD)
        val marks = (0 until v[Field.Nearby].coerceIn(0, GamePanelFrame.CROWD_COUNT / Mark.SIZE)).map { Mark(v, it) }
        // The game's places reach a little less far than its circle.
        val reach = radius * .955f
        canvas.save()
        round.rewind()
        round.addCircle(x, y, radius - 5, Path.Direction.CW)
        canvas.clipPath(round)
        for (mark in marks) if (mark.shape == NOISE) {
            // The game adds its light to what is behind it, at half this strength.
            val size = reach * mark.turn / 10 / REACH
            disc(x + mark.right * reach, y + mark.down * reach, size.coerceAtMost(radius * 2), mark.light / 2 shl 24 or NOISE_COLOUR)
        }
        canvas.restore()
        mark("mappos", x, y, reach * SMALL / REACH, WHITE)
        for (mark in marks) {
            val look = LOOKS.getOrNull(mark.shape) ?: continue
            val colour = mark.light shl 24 or (COLOURS.getOrElse(mark.colour) { WHITE } and 0xffffff)
            val turn = if (mark.shape == BELOW) 180 else mark.turn
            val across = x + mark.right * reach
            val down = y + mark.down * reach
            if (turn != 0) {
                canvas.save()
                canvas.rotate(turn.toFloat(), across, down)
            }
            mark(look.picture, across, down, reach * look.metres / 2 / REACH, colour)
            if (turn != 0) canvas.restore()
        }
    }

    private fun Pen.mark(name: String, x: Float, y: Float, half: Float, colour: Int) {
        if (!picture(name, x - half, y - half, half * 2, half * 2, colour)) disc(x, y, half * .6f, colour)
    }

    private class Look(val picture: String, val metres: Float)

    /** One mark of GamePanels::Crowd. */
    internal class Mark(v: GamePanelFrame, at: Int) {
        private val place = v.values[CROWD + at * SIZE]
        private val bits = v.values[CROWD + at * SIZE + 1]
        val right = (place shr 16) / 10000f
        val down = place.toShort() / 10000f
        val shape = bits and 15
        val colour = bits ushr 4 and 31
        val light = bits ushr 9 and 255

        /** In degrees, or the tenths of a metre that a noise reaches. */
        val turn = bits ushr 17

        companion object {
            const val SIZE = 2
        }
    }

    // ---- The weapon and health ----

    private fun Pen.weapon(v: GamePanelFrame, middle: Float) {
        val colour = SLOTS.getOrElse(v.value(SLOT)) { WHITE }
        val rounds = v.value(HAS_ROUNDS) != 0
        val w = 330f
        val h = if (rounds) 400f else 500f
        val y = middle - h / 2 - if (rounds) 90 else 0
        // Some are twice as high as they are wide.
        val across = pictures.widthOf("weapon") ?: 1
        val down = pictures.heightOf("weapon") ?: 1
        val k = minOf(w / across, h / down)
        picture("weapon", MIDDLE - across * k / 2, y + (h - down * k) / 2, across * k, down * k, colour)
        if (!rounds) return
        val loaded = "${v.value(LOADED)}"
        val spare = "${v.value(SPARE)}"
        val size = if (loaded.length + spare.length > 5) 96f else 120f
        val cell = size * DIGITS.width / DIGITS.height
        val gap = cell * .7f
        val left = MIDDLE - (cell * (loaded.length + spare.length) + gap) / 2
        val top = middle + 150
        number(loaded, left, top, cell, size, lighter(colour))
        number(spare, left + cell * loaded.length + gap, top, cell, size, colour)
    }

    private fun Pen.number(digits: String, x: Float, y: Float, cell: Float, size: Float, colour: Int) {
        if (!pictures.text(canvas, DIGITS, digits, x, y, cell, size, colour)) label(digits, x, y + size * .8f, size * .8f, colour, width = cell * digits.length)
    }

    private fun Pen.health(v: GamePanelFrame, middle: Float) {
        val (behind, full) = BARS.getOrElse(v.value(LOOK)) { BARS[0] }
        val h = pick(692f, 920f)
        val y = middle - h / 2
        // The game's bar, too, is always a little fuller.
        val share = (v.value(HEALTH) + 30).coerceIn(0, 1000) / 1000f
        box(1160f, y - 6, 72f, h + 12, Pen.BLACK, 0f)
        box(1166f, y, 60f, h, behind, 0f)
        box(1166f, y + h * (1 - share), 60f, h * share, full, 0f)
    }

    internal companion object {
        const val SHOWS_BAR = 0
        const val SHOWS_RADAR = 1
        const val HEALTH = 2
        const val LOOK = 3
        const val SLOT = 4
        const val HAS_ROUNDS = 5
        const val LOADED = 6
        const val SPARE = 7

        const val ARROW = 0
        const val BELOW = 2
        const val NOISE = 9

        val CROWD = Field.Points.ordinal + GamePanelFrame.POINT_COUNT

        /** The metres from the middle of the radar to its edge, and across the player's own dot by half. */
        private const val REACH = 20f
        private const val SMALL = 1.6f

        /** By GamePanels::ManhuntShape, with the size the game gives each. */
        private val LOOKS = listOf(
            Look("mapdir", 8.7f), Look("maptri", 13f), Look("maptri", 13f), Look("mappos", 5.8f), Look("mappos", 3.2f), Look("mapsquare", 5.8f),
            Look("mapsquare", 3.2f), Look("mapenv", 7f), Look("mapcopter", 17.4f),
        )
        val MARKS = LOOKS.map { it.picture }.distinct()

        /** The game's own list, in which 128 is full strength. */
        internal val COLOURS = listOf(
            0x4b4b4b, 0xc3c3c3, 0x6b1d10, 0x703b14, 0x7b6d32, 0x2a541a, 0x32415e, 0x009696, 0x7b6d32, 0x703b14, 0x6b1d10, 0x00ffff, 0x00c0ff, 0x3f3f3f, 0x00ffff,
            0x4b4b4b, 0xd7d7d7, 0x00ffff, 0x00ffff, 0x009696, 0x32415e, 0x2a541a, 0x32415e, 0xa4a4a4, 0xb650a2, 0x00ffff,
        ).map(::lit)

        /** The colour of each place for a weapon. */
        internal val SLOTS = listOf(0x7d3000, 0x7d3000, 0x7588a7, 0x3a7a1f, 0xf0a055).map(::lit)

        /** What is behind the bar, and the bar: usually, while he is hunted, and while he is hidden. */
        internal val BARS = listOf(0x4b4b4b to 0xc3c3c3, 0x41140a to 0x551306, 0x1d222e to 0x1e2d46).map { lit(it.first) to lit(it.second) }

        private fun lit(colour: Int): Int {
            fun part(shift: Int) = ((colour ushr shift and 255) * 2).coerceAtMost(255) shl shift
            return (255 shl 24) or part(16) or part(8) or part(0)
        }

        internal fun lighter(colour: Int): Int {
            fun part(shift: Int) = (colour ushr shift and 255).let { it + (255 - it) * 2 / 5 } shl shift
            return (255 shl 24) or part(16) or part(8) or part(0)
        }

        /** White as strong as the pixel is bright. */
        internal fun inkOf(pixel: Int): Int = ((pixel ushr 24) * (pixel and 255) / 255) shl 24 or 0xffffff

        private const val WHITE = -1
        private const val FIELD = 0xff171a1b.toInt()
        private const val RIM = 0xff7c8386.toInt()
        private const val NOISE_COLOUR = 0xff6c6c

        /** The middle of the weapon and its rounds. */
        private const val MIDDLE = 950f

        internal val DIGITS = Sheet("digits", "0123456789", 10, 11, 18)

        /** From where, and how wide, for each digit. The first six stand in one row and the others in the next. */
        private val PLACES = listOf(145 to 10, 157 to 7, 166 to 9, 177 to 9, 188 to 10, 200 to 9, 1 to 10, 13 to 9, 24 to 9, 35 to 9)
        private const val ROW = 32
        private const val ABOVE = 7
    }
}
