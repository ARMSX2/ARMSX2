// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import android.graphics.Path

/** Everybody's Golf 4: the hole and the wind, how the players stand, and the club with what is left to the hole. */
internal class EverybodysGolf4Gauges(private val us: Boolean = false) : GameGauges() {
    private val letters = if (us) US_LETTERS else LETTERS
    private val font = Sheet("font", letters, 16, 32, 32, shaped = true, gap = -2, space = 12)
    private val inkSheet = Sheet("ink", letters, 16, 32, 32, shaped = true, gap = -2, space = 12)
    private val puttingUnit = if (us) "ft" else "m"

    /** The game's letters are white in a black outline. A second picture has only the white, to be drawn over it in a colour. */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = textures["font"]?.let { textures + ("ink" to ink(it)) } ?: textures

    private fun ink(font: Bitmap): Bitmap {
        val pixels = IntArray(font.width * font.height)
        font.getPixels(pixels, 0, font.width, 0, 0, font.width, font.height)
        for (i in pixels.indices) pixels[i] = inkOf(pixels[i])
        return Bitmap.createBitmap(pixels, font.width, font.height, Bitmap.Config.ARGB_8888)
    }

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if ("font" !in pictures) return@buildSet
        add(Item.Goal)
        add(Item.Altitude)
        add(Item.Compass)
        add(Item.Speed)
        if (CLUBS.all { it in pictures }) add(Item.Weapon)
        if (FACES.all { it in pictures }) add(Item.Score) // the second player is only there in a match
    }

    /**
     * The faces and the clubs are those of who plays. Each stays until the next one is there: the game drops them now and then, and
     * without them it would have to show its own gauges for a moment, at every turn.
     */
    override val ofScene: Int get() = FACES_AND_CLUBS
    override fun beside(scene: Int, other: Int) = true
    override fun stays(name: String) = true

    override val bar = BarColours(GROUND, 0xfff4ffe8.toInt(), YELLOW)

    private val arrow = Path().apply {
        moveTo(0f, -100f)
        lineTo(84f, -4f)
        lineTo(38f, -4f)
        lineTo(38f, 84f)
        lineTo(-38f, 84f)
        lineTo(-38f, -4f)
        lineTo(-84f, -4f)
        close()
    }
    private val cloth = Path().apply {
        moveTo(0f, 6f)
        cubicTo(60f, -14f, 110f, 26f, 200f, 0f)
        cubicTo(190f, 50f, 208f, 90f, 200f, 138f)
        cubicTo(110f, 164f, 60f, 124f, 0f, 144f)
        close()
    }

    /** A fairway as it is mown, to and fro. */
    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        canvas.save()
        canvas.rotate(-14f, 640f, 400f)
        for (i in -3 until 14 step 2) box(i * 122f - 60, -700f, 122f, 2200f, STRIPE, 0f)
        canvas.restore()
    }

    private fun GamePanelFrame.value(at: Int) = values[Field.Points.ordinal + at]

    override fun Pen.draw(v: GamePanelFrame) {
        val parts = v.value(PARTS)
        box(0f, top + 16, 1280f, 4f, LINE, 0f)
        box(0f, bottom - 20, 1280f, 4f, LINE, 0f)
        if (parts and HAS_HOLE != 0) hole(v)
        if (parts and HAS_HEIGHT != 0) height(v)
        if (parts and HAS_WIND != 0) wind(v, parts)
        for (i in 0 until PLAYERS) {
            val at = PLAYERS_FIRST + i * PLAYER_VALUES
            val alone = v.value(PLAYERS_FIRST + (1 - i) * PLAYER_VALUES) == 0
            if (v.value(at) != 0) player(v, at, i, if (alone) 230f else 34f + i * 616, if (alone) 820f else 596f)
        }
        if (parts and HAS_CLUB != 0) club(v, parts)
        if (parts and HAS_FLIGHT != 0) flight(v)
    }

    /** Writes in the game's own letters, whose cell is [size] high with its middle at [y]. */
    private fun Pen.write(
        text: String, x: Float, y: Float, size: Float, color: Int = WHITE,
        align: Paint.Align = Paint.Align.LEFT, maxWidth: Float = Float.POSITIVE_INFINITY,
    ) {
        // The US feet abbreviation occupies one cell.
        val cells = if (us) text.replace("ft", "~") else text
        val natural = pictures.width(font, cells) * size / font.height
        val wide = if (us) minOf(natural, maxWidth) else natural
        val cell = if (wide < natural) size * wide / natural else size
        val from = when (align) {
            Paint.Align.LEFT -> x
            Paint.Align.CENTER -> x - wide / 2
            Paint.Align.RIGHT -> x - wide
        }
        if (pictures.text(canvas, font, cells, from, y - size / 2, cell, size, 0)) {
            if (color != WHITE) pictures.text(canvas, inkSheet, cells, from, y - size / 2, cell, size, color)
        } else label(text, x, y + size * .24f, size * .7f, color, align, bold = true)
    }

    // ---- The hole ----

    private fun Pen.hole(v: GamePanelFrame) {
        val y = top + 52
        line(48f, y - 4, 48f, y + 232, 0xffe8e8e0.toInt(), 9f)
        disc(48f, y - 6, 9f, YELLOW)
        canvas.save()
        canvas.translate(53f, y)
        fill(RED)
        canvas.drawPath(cloth, paint)
        canvas.restore()
        write("${v.value(HOLE)}", 152f, y + 73, 158f, align = Paint.Align.CENTER)
        write("PAR${v.value(PAR)}", 282f, y + 36, 88f)
        write("${v.value(LENGTH)}y", 282f, y + 112, 88f)
        if (v.value(HANDICAP) > 0) write("HC${v.value(HANDICAP)}", 282f, y + 184, 72f, PALE)
    }

    /** How far the hole is above or below the ball. */
    private fun Pen.height(v: GamePanelFrame) {
        val raw = heightOf(v.value(HEIGHT), v.value(HEIGHT + 1))
        val text = if (us) usHeight(raw) else raw
        val y = top + 52
        label("HEIGHT", 670f, y + 32, 34f, PALE, Paint.Align.CENTER, bold = true)
        write(text, 670f, y + 96, 104f, if (text.startsWith(if (us) '↑' else UP)) ROSE else SKY, Paint.Align.CENTER)
    }

    private fun Pen.wind(v: GamePanelFrame, parts: Int) {
        val x = 1114f
        val y = top + 180
        disc(x, y, 134f, LINE)
        disc(x, y, 128f, SHADE)
        for (i in 0 until 8) {
            val (across, down) = ON_CIRCLE[i]
            disc(x + across * 112, y + down * 112, if (i % 2 == 0) 6f else 3.5f, LINE)
        }
        val speed = v.value(WIND)
        val secret = parts and WIND_IS_SECRET != 0
        if (speed != 0) {
            canvas.save()
            canvas.translate(x, y + 9)
            canvas.rotate(v.value(WIND_ANGLE) / 10f)
            fill(0xff0b6fa8.toInt())
            canvas.drawPath(arrow, paint)
            canvas.restore()
            canvas.save()
            canvas.translate(x, y)
            canvas.rotate(v.value(WIND_ANGLE) / 10f)
            fill(0xff22c8f4.toInt())
            canvas.drawPath(arrow, paint)
            canvas.restore()
        }
        write(if (secret) "?m" else "${speed}m", 966f, y - 76, 104f, align = Paint.Align.RIGHT)
        label("WIND", 966f, y - 96 + 100, 34f, PALE, Paint.Align.RIGHT, bold = true)
    }

    // ---- The players ----

    private fun Pen.player(v: GamePanelFrame, at: Int, i: Int, left: Float, wide: Float) {
        val look = v.value(at)
        val now = look and IS_NOW != 0
        val y = at(430f)
        val high = grow(222f, 260f)
        val from = y - high / 2
        box(left, from, wide, high, if (now) SHADE else FAINT, 24f)
        if (now) box(left, from + 26, 10f, high - 52, YELLOW, 5f)
        val size = 178f
        val x = left + 26
        val face = y - size / 2
        if ("ring" in pictures) pictures.cell(canvas, "ring", 0, 2, 64, 64, x, face, size, size) else disc(x + size / 2, y, size / 2, LINE)
        picture("face $i", x, face, size, size)
        if (!now) disc(x + size / 2, y, size / 2, 0x80204a1c.toInt())
        if (look and IS_IN != 0 && "ring" in pictures) part("ring", 64, 0, 64, 32, x - 6, y + size / 2 - 78, size + 12, 95f)
        val text = left + 226
        val stroke = v.value(at + STROKES)
        val points = look and HAS_POINTS != 0
        val rank = v.value(at + RANK)
        val lines = 1 + (if (stroke > 0) 1 else 0) + (if (points) 1 else 0)
        var line = y - (lines - 1) * 33
        write(scoreOf(v.value(at + SCORE), look and IS_MATCH != 0, us), text, line, 92f, dimmed(YELLOW, now))
        if (rank > 0) write("${ordinal(rank)} Rank", left + wide - 34, line, 80f, dimmed(SKY, now), Paint.Align.RIGHT)
        line += 70
        if (stroke > 0) {
            write(if (stroke < 100) "${ordinal(stroke)} Stroke" else "-- Stroke", text, line, 64f, dimmed(WHITE, now))
            line += 62
        }
        if (points) write("${v.value(at + POINTS)} pts", text, line, 60f, dimmed(PINK, now))
    }

    private fun dimmed(color: Int, now: Boolean) = if (now) color else (color shr 2 and 0x3f3f3f) * 2 + ((GROUND shr 1) and 0x7f7f7f) or BLACK

    private fun Pen.part(name: String, fromX: Int, fromY: Int, wide: Int, high: Int, x: Float, y: Float, w: Float, h: Float) {
        val kx = w / wide
        val ky = h / high
        canvas.save()
        canvas.clipRect(x, y, x + w, y + h)
        pictures.draw(canvas, name, x - fromX * kx, y - fromY * ky, 128 * kx, 64 * ky)
        canvas.restore()
    }

    // ---- The club ----

    private fun Pen.club(v: GamePanelFrame, parts: Int) {
        val club = v.value(CLUB).coerceIn(0, PUTTER)
        val size = 212f
        val y = bottom - 44 - size
        val putts = club == PUTTER
        if ((if (putts) "putter" else "clubs") in pictures) box(38f, y + 30, size - 8, size - 36, SHADE, 24f)
        if (putts) picture("putter", 34f, y, size, size)
        else pictures.cell(canvas, "clubs", if (club < IRONS) 0 else 1, 2, 64, 64, 34f, y, size, size)
        write(NAMES[club], 270f, y + 58, 118f, if (putts) PINK else YELLOW)
        write("${v.value(RANGE)}${if (putts) puttingUnit else "y"}", 270f, y + 154, 104f, if (putts) PINK else YELLOW, maxWidth = 216f)
        if (parts and HAS_LEFT != 0) {
            // Leave room for a four-digit distance in feet alongside the range and the shot.
            val center = if (us) 700f else 670f
            write("Remaining", center, y + 58, 80f, align = Paint.Align.CENTER)
            write(leftOf(v.value(LEFT), v.value(LEFT_UNIT)), center, y + 150, 130f, align = Paint.Align.CENTER, maxWidth = 380f)
        }
    }

    /** How far the ball has flown, or rolled. */
    private fun Pen.flight(v: GamePanelFrame) {
        val y = bottom - 44 - 212
        val flight = v.value(FLIGHT)
        val unit = if (v.value(CLUB) == PUTTER) puttingUnit else "y"
        label("SHOT", 1246f, y + 72, 40f, PALE, Paint.Align.RIGHT, bold = true)
        write("${flight / 100}.${"%02d".format(java.util.Locale.ROOT, flight % 100)}$unit", 1246f, y + 150, 104f, YELLOW, Paint.Align.RIGHT, maxWidth = 332f)
    }

    internal companion object {
        const val PARTS = 0
        const val HOLE = 1
        const val PAR = 2
        const val HANDICAP = 3
        const val LENGTH = 4
        const val WIND = 5
        const val WIND_ANGLE = 6
        const val HEIGHT = 7
        const val CLUB = 9
        const val RANGE = 10
        const val LEFT = 11
        const val LEFT_UNIT = 12
        const val FLIGHT = 13
        const val PLAYERS_FIRST = 14
        const val PLAYER_VALUES = 5
        const val PLAYERS = 2

        /** Of a player. */
        const val SCORE = 1
        const val STROKES = 2
        const val POINTS = 3
        const val RANK = 4

        const val HAS_HOLE = 1
        const val HAS_HEIGHT = 2
        const val HAS_WIND = 4
        const val WIND_IS_SECRET = 8
        const val HAS_CLUB = 0x10
        const val HAS_LEFT = 0x20
        const val HAS_FLIGHT = 0x40

        const val IS_NOW = 2
        const val IS_IN = 4
        const val IS_MATCH = 8
        const val HAS_POINTS = 0x10

        private const val PUTTER = 13
        private const val IRONS = 4
        private val NAMES = listOf("1W", "3W", "4W", "5W", "3I", "4I", "5I", "6I", "7I", "8I", "9I", "PW", "SW", "PT")

        /** The letters by the game's own numbers, from 0x20 on. Among them are the arrows, and a sign for plus or minus. */
        private val LETTERS = String(CharArray(0x70) { (0x20 + it).toChar() })
        // The US game's 16-column sheet is not in character code order.
        internal val US_LETTERS = CharArray(0x90).also { cells ->
            " !?*+-/.".toCharArray().copyInto(cells)
            "0123456789%±:;".toCharArray().copyInto(cells, 0x10)
            cells[0x1f] = '~'
            "ABCDEFGHIJKLMNOPQRSTUVWXYZymc".toCharArray().copyInto(cells, 0x20)
            cells[0x5f] = '↓'
            cells[0x6f] = '↑'
            "abcdefghijklmnopqrstuvwxyz".toCharArray().copyInto(cells, 0x70)
        }.concatToString()

        fun usHeight(raw: String) = raw.replace('@', '↑').replace('>', '↓').replace("~", "ft")

        private const val UP = '\u0089'
        private const val EVEN = '\u008b'

        /** The bits of the last four of the game's textures, after those of the disc, the letters and the ring. */
        private const val FACES_AND_CLUBS = 0x78

        private val CLUBS = listOf("clubs", "putter")
        private val FACES = listOf("ring", "face 0")

        /** The white of a letter, as thick as it is bright. */
        fun inkOf(pixel: Int): Int = ((pixel ushr 24) * (pixel and 0xff) / 255 shl 24) or 0xffffff

        /** The game's text from two values. */
        fun heightOf(first: Int, second: Int): String =
            (0 until 8).map { (if (it < 4) first else second) ushr it % 4 * 8 and 0xff }.takeWhile { it != 0 }.map { it.toChar() }.joinToString("")

        fun scoreOf(score: Int, match: Boolean, us: Boolean = false): String = when {
            match -> if (score == 0) "EVEN" else if (score > 0) "${score}UP" else "${-score}DW"
            score >= 1000 -> "---"
            score == 0 -> if (us) "±0" else "${EVEN}0"
            else -> if (score > 0) "+$score" else "$score"
        }

        fun ordinal(number: Int): String = "$number" + when {
            number / 10 % 10 == 1 -> "th"
            number % 10 == 1 -> "st"
            number % 10 == 2 -> "nd"
            number % 10 == 3 -> "rd"
            else -> "th"
        }

        /** In whole yards, tenths of one, whole metres, tenths of one, centimetres, or whole feet or tenths of a foot. */
        fun leftOf(left: Int, unit: Int): String = when (unit) {
            0 -> "${left}y"
            1 -> "${left / 10}.${left % 10}y"
            2 -> "${left}m"
            3 -> "${left / 10}.${left % 10}m"
            5 -> "${left}ft"
            6 -> "${left / 10}.${left % 10}ft"
            else -> "${left}cm"
        }

        private val ON_CIRCLE = List(8) { kotlin.math.cos(it * Math.PI / 4).toFloat() to kotlin.math.sin(it * Math.PI / 4).toFloat() }

        private const val GROUND = 0xff1c5a22.toInt()
        private const val STRIPE = 0xff226828.toInt()
        private const val LINE = 0xffb8dc9c.toInt()
        private const val SHADE = 0xc00c2c14.toInt()
        private const val FAINT = 0x600c2c14
        private const val WHITE = 0xffffffff.toInt()
        private const val PALE = 0xffd4ecc0.toInt()
        private const val YELLOW = 0xffffee30.toInt()
        private const val PINK = 0xffffa0f0.toInt()
        private const val ROSE = 0xffff9a90.toInt()
        private const val SKY = 0xffa8c4ff.toInt()
        private const val RED = 0xffd81420.toInt()
        private const val BLACK = 0xff000000.toInt()
    }
}
