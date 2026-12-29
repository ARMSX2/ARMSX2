// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import kotlin.math.exp
import kotlin.math.max
import kotlin.math.min

/**
 * The letters of a game, for [Pen.label]: the picture that they are in, and which of them is where in it. All of its numbers are in
 * pixels of the game's own picture.
 */
internal class GameFont(
    /** The picture, by its name in [Pictures]. */
    val name: String,
    val places: Places,
    /** How high a capital is. */
    val capital: Float,
    /** From the top of a letter's place, or of the line in a [Table], down to the line that the letters stand on. */
    val base: Float,
    /** The room between two letters, which is part of what a [Table] says a letter takes. */
    val gap: Int = 0,
    /** The room that a space takes. A [Table] has that itself. */
    val space: Int = 0,
    /** How many times as wide as high the game shows a pixel of the picture. */
    val stretch: Float = 1f,
    /** All digits take the room of the widest one, so that a number stays in place while it changes. */
    val steady: Boolean = false,
    /** It has no small letters, and what is written with it becomes capitals. */
    val capitals: Boolean = false,
    /** The letters have colours of their own. Then the colour of a text is only for Android's letters. */
    val coloured: Boolean = false,
    /** What the game draws below each letter. */
    val under: Under? = null,
    /** How many times as large [LargerLetters] have made the picture, for a page that shows small letters large. Not for a [Grid]. */
    val scale: Int = 1,
    /** How far they blur a letter before they make it sharp again: this much for one of whole pixels, and less for one with smooth edges. */
    val blur: Float = .8f,
    /** What the game has as one sign, such as "ft", with the character that its cell has in [places]. Android's font writes it out. */
    val signs: List<Pair<String, String>> = emptyList(),
    /** A text that has no room is made this narrow before it is made smaller. 1 is for letters that have to keep their shape. */
    val narrowest: Float = .8f,
    /** The smallest size of Android's letters in the place of these, which can be easier to read than Android's are. */
    val least: Float = 0f,
) {
    init {
        require(scale == 1 || places !is Grid)
    }

    /**
     * An edge or a shadow: a picture like that of the letters, or the same one, moved by [x] and [y]. It is in one [color], or in its own with 0.
     * In a [Grid] it also says how wide each letter is.
     */
    class Under(val name: String, val color: Int, val x: Float = 0f, val y: Float = 0f)

    sealed interface Places

    /** Cells of one size, [columns] in a row. How wide a letter is comes from what is in its cell. */
    class Grid(val characters: String, val columns: Int, val width: Int, val height: Int) : Places

    /** Rows of letters, each [height] high. */
    class Rows(val height: Int, vararg val rows: Row) : Places

    /** A row that starts at the line [top]. [edges] are the first column of each letter and the first one after it. */
    class Row(val top: Int, val characters: String, vararg val edges: Int)

    /** The game's own table, which the emulator's side publishes with the letters as numbers of this name: GamePanels::Letter. */
    class Table(val name: String) : Places

    /** The same font with digits that all take the same room. */
    fun steady() = GameFont(name, places, capital, base, gap, space, stretch, true, capitals, coloured, under, scale, blur, signs, narrowest, least)

    /** A text with the game's own [signs] in it. */
    fun signed(text: String): String = signs.fold(text) { made, (long, sign) -> made.replace(long, sign) }

    companion object {
        /** How high a capital of Android's font is at size 1. */
        const val ANDROID = .711f

        /** The size for [Pen.label] that makes a capital this [high]. */
        fun size(high: Float): Float = high / ANDROID

        /** The numbers of a letter in a [Table]: GamePanels::Letter. */
        const val LETTER_SIZE = 8
    }
}

/**
 * Where each letter of a font is in its picture, and where it goes in a line: [right] of the place that the letters before it have come to,
 * and [down] from the top of the line. The next one follows after [room].
 */
internal class Letters(count: Int) {
    val left = IntArray(count)
    val top = IntArray(count)
    val width = IntArray(count)
    val height = IntArray(count)
    val right = FloatArray(count)
    val down = FloatArray(count)
    val room = FloatArray(count)
    private val numbers = ShortArray(LAST) { -1 }
    private var gap = 0

    /** Which letter this character is, or -1. */
    fun find(ch: Char): Int = if (ch.code < LAST) numbers[ch.code].toInt() else -1

    fun has(text: String): Boolean = text.all { find(it) >= 0 }

    /** How wide a text is that it [has]. */
    fun width(text: String): Float {
        var sum = 0f
        for (ch in text) sum += room[find(ch)]
        return max(0f, sum - gap)
    }

    private fun name(ch: Char, index: Int) {
        if (ch.code < LAST) numbers[ch.code] = index.toShort()
    }

    private fun put(index: Int, ch: Char, left: Int, top: Int, width: Int, height: Int, room: Float) {
        name(ch, index)
        this.left[index] = left
        this.top[index] = top
        this.width[index] = width
        this.height[index] = height
        this.room[index] = room
    }

    private fun finish(font: GameFont): Letters {
        gap = font.gap
        if (find(' ') < 0) put(left.size - 1, ' ', 0, 0, 0, 0, font.space.toFloat())
        if (font.steady) {
            val digits = ('0'..'9').map(::find).filter { it >= 0 }
            val widest = digits.maxOfOrNull { room[it] } ?: 0f
            for (i in digits) {
                right[i] += (widest - room[i]) / 2
                room[i] = widest
            }
        }
        return this
    }

    companion object {
        /** Beyond all letters of the languages that the games are in. */
        private const val LAST = 0x180

        /** For cells, with the [pixels] of the picture. An empty cell is no letter. */
        fun of(font: GameFont, grid: GameFont.Grid, pixels: IntArray, imageWidth: Int): Letters {
            val made = Letters(grid.characters.length + 1)
            for ((i, ch) in grid.characters.withIndex()) {
                val left = i % grid.columns * grid.width
                val top = i / grid.columns * grid.height
                val inked = (0 until grid.width).filter { x ->
                    (top until top + grid.height).any { y -> pixels.getOrElse(y * imageWidth + left + x) { 0 } ushr 24 != 0 }
                }
                if (inked.isEmpty()) continue
                val wide = inked.last() + 1 - inked.first()
                made.put(i, ch, left + inked.first(), top, wide, grid.height, (wide + font.gap).toFloat())
            }
            return made.finish(font)
        }

        fun of(font: GameFont, rows: GameFont.Rows): Letters {
            val made = Letters(rows.rows.sumOf { it.characters.length } + 1)
            var i = 0
            for (row in rows.rows) for ((n, ch) in row.characters.withIndex()) {
                val wide = row.edges[2 * n + 1] - row.edges[2 * n]
                made.put(i++, ch, row.edges[2 * n], row.top, wide, rows.height, (wide + font.gap).toFloat())
            }
            return made.finish(font)
        }

        /** For the game's own table. */
        fun of(font: GameFont, table: FloatArray): Letters {
            val made = Letters(table.size / GameFont.LETTER_SIZE + 1)
            for (i in 0 until table.size / GameFont.LETTER_SIZE) {
                fun number(n: Int) = table[i * GameFont.LETTER_SIZE + n]
                made.put(i, number(0).toInt().toChar(), number(1).toInt(), number(2).toInt(), number(3).toInt(), number(4).toInt(), number(7))
                made.right[i] = number(5)
                made.down[i] = number(6)
            }
            return made.finish(font)
        }
    }
}

/**
 * Makes the letters of these [fonts] [GameFont.scale] times as large, for [GameGauges.pictures]. Each letter is blurred a little on its own and
 * then made sharp again, which leaves smooth edges in the same places where larger pixels would show. Only its shape counts, so it is white.
 *
 * A page gets its pictures again whenever one of them changes, such as the map. So the larger ones stay as long as the game's are the same.
 */
internal class LargerLetters(private vararg val fonts: GameFont) {
    private class Made(val from: Bitmap, val image: Bitmap)

    private val made = HashMap<GameFont, Made>()

    /** The same pictures with the larger ones in the place of the game's. */
    @Synchronized
    fun of(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        val pictures = Pictures(textures)
        return textures + fonts.mapNotNull { font ->
            val image = textures[font.name] ?: return@mapNotNull null
            val last = made[font]
            if (last?.from === image) return@mapNotNull font.name to last.image
            val letters = pictures.letters(font) ?: return@mapNotNull null
            val pixels = IntArray(image.width * image.height)
            image.getPixels(pixels, 0, image.width, 0, 0, image.width, image.height)
            val large = enlarged(pixels, image.width, image.height, letters, font.scale, font.blur)
            val new = Bitmap.createBitmap(large, image.width * font.scale, image.height * font.scale, Bitmap.Config.ARGB_8888)
            made[font] = Made(image, new)
            font.name to new
        }
    }
}

/** The pixels of a picture whose [letters] are [k] times as large. */
internal fun enlarged(pixels: IntArray, w: Int, h: Int, letters: Letters, k: Int, blur: Float): IntArray {
    // How much each of the pixels around it counts, for each of the places within a pixel.
    val weights = Array(k) { i ->
        val at = (i + .5f) / k - .5f
        val row = FloatArray(2 * REACH + 1) { exp(-(it - REACH - at) * (it - REACH - at) / (2 * blur * blur)) }
        val sum = row.sum()
        FloatArray(row.size) { row[it] / sum }
    }
    val made = IntArray(w * k * h * k)
    for (letter in letters.left.indices) {
        val left = letters.left[letter]
        val top = letters.top[letter]
        val within = min(letters.width[letter], w - left)
        val high = min(letters.height[letter], h - top)
        if (within <= 0 || high <= 0) continue
        val wide = within * k
        // First across and then down. Around the letter there is nothing.
        val across = FloatArray(wide * high)
        for (y in 0 until high) for (x in 0 until wide) {
            val row = weights[x % k]
            for (i in row.indices) {
                val from = x / k + i - REACH
                if (from in 0 until within) across[y * wide + x] += row[i] * (pixels[(top + y) * w + left + from] ushr 24)
            }
        }
        for (y in 0 until high * k) for (x in 0 until wide) {
            val row = weights[y % k]
            var sum = 0f
            for (i in row.indices) {
                val from = y / k + i - REACH
                if (from in 0 until high) sum += row[i] * across[from * wide + x]
            }
            val alpha = ((sum - 118) * k * blur + 128).toInt().coerceIn(0, 255)
            made[(top * k + y) * w * k + left * k + x] = alpha shl 24 or 0xffffff
        }
    }
    return made
}

/** How many pixels to each side count for a blurred one. */
private const val REACH = 3

/**
 * A [text] in as many lines as it needs, with [measure] for how wide one is. A word is never cut, and what is beyond [most] lines stays in the
 * last one.
 */
internal inline fun wrapped(text: String, room: Float, most: Int = Int.MAX_VALUE, measure: (String) -> Float): List<String> {
    val lines = ArrayList<String>()
    for (word in text.split(' ', '\n').filter { it.isNotEmpty() }) {
        val longer = if (lines.isEmpty()) word else "${lines.last()} $word"
        if (lines.isNotEmpty() && (lines.size == most || measure(longer) <= room)) lines[lines.size - 1] = longer
        else lines += word
    }
    return lines
}
