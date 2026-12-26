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
import kotlin.math.cos
import kotlin.math.sin

/** The Sopranos: health, respect, stars and the gun on the game's own glass, with the one he fights and his money below. */
internal class SopranosGauges : GameGauges() {
    /** The game has its pictures upside down, and all parts of the display on one sheet. */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        textures["sheet"]?.let { sheet ->
            val pixels = IntArray(SHEET * SHEET)
            sheet.getPixels(pixels, 0, SHEET, 0, 0, SHEET, SHEET)
            fun at(x: Int, y: Int) = pixels[(SHEET - 1 - y) * SHEET + x]
            fun part(x: Int, y: Int, w: Int, h: Int, pixel: (Int, Int) -> Int = ::at) =
                Bitmap.createBitmap(IntArray(w * h) { pixel(x + it % w, y + it / w) }, w, h, Bitmap.Config.ARGB_8888)
            put("glass", part(0, 51, 128, 51))
            // The star reaches into the corner below the barrel.
            put("gun", part(4, 23, 38, 18) { x, y -> if (x < 20 && y > 31) 0 else at(x, y) })
            put("star", part(0, 32, 20, 18))
            // The bars' light runs from side to side there.
            for ((name, x) in listOf("red" to 99, "white" to 109)) {
                put(name, Bitmap.createBitmap(IntArray(STRIP) { pixels[(SHEET - 1 - 116) * SHEET + x + it] }, 1, STRIP, Bitmap.Config.ARGB_8888))
            }
        }
        textures["letters"]?.let { letters ->
            val side = letters.height
            val cells = Bitmap.createBitmap(LETTERS.width * PLACES.size, LETTERS.height, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(cells)
            for ((i, place) in PLACES.withIndex()) {
                val x = i * LETTERS.width + (LETTERS.width - place.width) / 2
                canvas.save()
                canvas.scale(1f, -1f, 0f, LETTERS.height / 2f)
                canvas.drawBitmap(
                    letters, Rect(place.x, side - place.y - LETTERS.height, place.x + place.width, side - place.y),
                    Rect(x, 0, x + place.width, LETTERS.height), null,
                )
                canvas.restore()
            }
            put(LETTERS.name, cells)
        }
    }

    override fun draws(pictures: Pictures): Set<Item> =
        if (NEEDED.all { it in pictures }) setOf(Item.Health, Item.Foe) else emptySet()

    override val bar = BarColours(0xff1c0406.toInt(), 0xffe9e4e4.toInt(), 0xffee6a68.toInt())

    private val night = Paint().apply {
        shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, 0xff330709.toInt(), 0xff0b0203.toInt(), Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(night)

    private val cells = Path()

    override fun Pen.draw(v: GamePanelFrame) {
        val height = pick(500f, 640f)
        val low = pick(190f, 250f)
        val gap = pick(30f, 40f)
        val top = GamePanelFit.HEIGHT / 2 - (height + gap + low) / 2
        glass(LEFT, top, WIDTH, height)
        val thick = height * .16f
        cells(LEFT + 62, top + height * .15f, WIDTH - 124, thick, v.value(HEALTH), "red", v.value(HEALTH_FLASHES))
        cells(LEFT + 62, top + height * .39f, WIDTH - 124, thick, v.value(RESPECT), "white", v.value(RESPECT_FLASHES))

        val row = top + height * .75f
        val size = 122f
        for (i in 0 until v.value(STARS).coerceIn(0, MOST_STARS)) {
            val x = LEFT + 62 + i * size * 1.15f
            star(x + size * .55f, row, size * .55f)
        }
        if (v.value(HAS_GUN) != 0) {
            val wide = size * 38 / 18 * .95f
            if (!picture("gun", 560f, row - size * .45f, wide, size * .9f)) box(560f, row - size * .4f, wide, size * .3f, RED, 4f)
        }
        if (v.value(ROUNDS) >= 0) text("x ${v.value(ROUNDS)}", 860f, 1148f, row, size * .82f)

        val below = top + height + gap
        if (v.value(FOE) >= 0) {
            glass(LEFT, below, 740f, low)
            // It empties towards the edge of the screen, as his does.
            cells(LEFT + 48, below + low * .34f, 740f - 96, low * .32f, v.value(FOE), "red", v.value(FOE_FLASHES), mirrored = true)
        }
        glass(LEFT + 770, below, WIDTH - 770, low)
        val money = "$ ${v.value(MONEY)}"
        text(money, LEFT + 800, LEFT + WIDTH - 30, below + low / 2, low * .42f)
    }

    private val outline = Path()

    /** The game cuts it out of its sheet by this shape. */
    private fun Pen.star(x: Float, y: Float, radius: Float) {
        outline.rewind()
        for (i in 0 until 10) {
            val angle = Math.PI * i / 5
            val far = if (i % 2 == 0) radius else radius * .42f
            val across = x + (sin(angle) * far).toFloat()
            val down = y - (cos(angle) * far).toFloat()
            if (i == 0) outline.moveTo(across, down) else outline.lineTo(across, down)
        }
        outline.close()
        canvas.save()
        canvas.clipPath(outline)
        if (!picture("star", x - radius, y - radius, radius * 2, radius * 2)) disc(x, y, radius, RED)
        canvas.restore()
    }

    private fun GamePanelFrame.value(at: Int) = values[Field.Points.ordinal + at]

    private fun Pen.glass(x: Float, y: Float, w: Float, h: Float) {
        if (!picture("glass", x, y, w, h)) box(x, y, w, h, 0xff141213.toInt(), 24f)
    }

    /** A bar in slanted pieces. How full it is counts from end to end. */
    private fun Pen.cells(x: Float, y: Float, w: Float, h: Float, share: Int, picture: String, flashes: Int, mirrored: Boolean = false) {
        val slant = h * .22f
        val step = (w + GAP) / PIECES
        cells.rewind()
        for (i in 0 until PIECES) {
            val from = x + i * step
            val until = from + step - GAP
            // The ends of the bar are straight.
            val a = if (i == 0) 0f else slant
            val b = if (i == PIECES - 1) 0f else slant
            cells.moveTo(from + a, y)
            cells.lineTo(until + b, y)
            cells.lineTo(until, y + h)
            cells.lineTo(from, y + h)
            cells.close()
        }
        canvas.save()
        canvas.clipPath(cells)
        box(x, y, w, h, EMPTY, 0f)
        val full = w * share.coerceIn(0, 1000) / 1000
        if (full > 0) {
            val from = if (mirrored) x + w - full else x
            if (!picture(picture, from, y, full, h)) box(from, y, full, h, if (picture == "red") RED else 0xffd8d4d4.toInt(), 0f)
            if (flashes != 0) box(from, y, full, h, 0x80ffffff.toInt(), 0f)
        }
        canvas.restore()
    }

    /** In the game's letters, in the middle between two edges and around [y]. */
    private fun Pen.text(s: String, from: Float, until: Float, y: Float, most: Float) {
        val wide = pictures.width(LETTERS, s)
        val size = if (wide > 0) minOf(most, (until - from) / wide * LETTERS.height) else most
        val left = (from + until - wide * size / LETTERS.height) / 2
        if (!pictures.text(canvas, LETTERS, s, left, y - size / 2, size * LETTERS.width / LETTERS.height, size, 0)) {
            label(s, (from + until) / 2, y + size * .3f, size * .8f, align = Paint.Align.CENTER, width = until - from)
        }
    }

    internal companion object {
        const val HEALTH = 0
        const val HEALTH_FLASHES = 1
        const val RESPECT = 2
        const val RESPECT_FLASHES = 3
        const val STARS = 4
        const val HAS_GUN = 5
        const val ROUNDS = 6
        const val FOE = 7
        const val FOE_FLASHES = 8
        const val MONEY = 9

        private const val MOST_STARS = 3
        private const val PIECES = 11
        private const val GAP = 9f
        private const val LEFT = 30f
        private const val WIDTH = 1180f

        private const val EMPTY = 0xff1c0506.toInt()
        private const val RED = 0xffb81e22.toInt()

        private const val SHEET = 128
        private const val STRIP = 8
        val NEEDED = listOf("glass", "gun", "star", "red", "white", "letter cells")

        private class Place(val x: Int, val y: Int, val width: Int)

        internal val LETTERS = Sheet("letter cells", "0123456789$" + "x", 12, 22, 26, shaped = true, gap = 2, space = 9)
        private val PLACES = listOf(
            2 to 20, 25 to 10, 37 to 19, 57 to 18, 77 to 22, 101 to 19, 122 to 20, 143 to 19, 163 to 21, 186 to 19,
        ).map { Place(it.first, 28, it.second) } + listOf(Place(72, 0, 15), Place(97, 163, 16))
    }
}
