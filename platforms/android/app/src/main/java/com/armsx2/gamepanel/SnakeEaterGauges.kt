// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Rect
import com.armsx2.gamepanel.Pen.Companion.BLACK
import com.armsx2.gamepanel.Pen.Companion.INK
import java.util.Locale
import kotlin.math.floor
import kotlin.math.min

/** Metal Gear Solid 3: life, stamina, the camouflage index and its last half minute, and what is worn. */
internal class SnakeEaterGauges : GameGauges() {
    private val history = History()

    // ---- The game's lettering ----------------------------------------------------------------

    /** The font's shapes are in its colours, on a dark ground. */
    override fun recolour(name: String, pixels: IntArray) {
        if (name != "type") return
        for (i in pixels.indices) {
            val red = (pixels[i] ushr 16) and 255
            pixels[i] = (((red - 64) * 255 / 191).coerceAtLeast(0) shl 24) or 0xffffff
        }
    }

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        val type = textures["type"] ?: return emptyMap()
        val font = Bitmap.createBitmap(type, 0, 0, FONT.columns * FONT.width, 2 * FONT.rowHeight)

        // The camouflage index is drawn four times as large, so its digits get an edge of their own.
        val large = blank(PERCENT.characters.length * PERCENT.width, PERCENT.height)
        val canvas = Canvas(large)
        val filter = Paint(Paint.FILTER_BITMAP_FLAG)
        PERCENT.characters.forEachIndexed { i, ch ->
            val x = FONT.characters.indexOf(ch) * FONT.width
            canvas.drawBitmap(type, Rect(x, 0, x + FONT.width, 17),
                Rect(i * PERCENT.width, 0, (i + 1) * PERCENT.width, PERCENT.height), filter)
        }
        val pixels = IntArray(large.width * large.height)
        large.getPixels(pixels, 0, large.width, 0, 0, large.width, large.height)
        for (i in pixels.indices) pixels[i] = ((4 * (pixels[i] ushr 24) - 300).coerceIn(0, 255) shl 24) or 0xffffff
        large.setPixels(pixels, 0, large.width, 0, 0, large.width, large.height)
        return mapOf("font" to font, "percent" to large)
    }

    // ---- Drawing ---------------------------------------------------------------------------------

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        if (v[Field.Camo] >= -100) return history.add(v[Field.Camo], now)
        val shown = history.size > 0
        history.clear()
        return shown
    }

    override fun reset() = history.clear()

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Stamina, Item.Camouflage)

    override val bar = BarColours(SCREEN, LCD, ACCENT)

    override fun Pen.draw(v: GamePanelFrame) {
        val camouflage = v[Field.Camo]
        val known = camouflage >= -100
        val tint = if (known && camouflage < 0) Pen.ORANGE else 0xffc4e57a.toInt()
        gauge("SNAKE", v[Field.Health], v[Field.Capacity], 49f, LCD, 1)
        gauge("STAMINA", v[Field.Stamina], v[Field.StaminaCap], 171f, 0xffd5b563.toInt(), 4)
        radio("CAMO INDEX", 790f, 48f, 45f, LCD, 432f)
        val percent = if (known) "$camouflage%" else "--"
        if (!pictures.text(canvas, PERCENT, percent, 790f, 113f, min(114f, 443f * PERCENT.width / pictures.width(PERCENT, percent)),
                146f, tint)) radio(percent, 790f, 117f, 166f, tint, 443f)
        line(55f, 308f, 1225f, 308f, LCD, 3f)
        radio("CAMOUFLAGE", 56f, 353f, 35f, LCD, 311f)
        radio("UNIFORM", 56f, 449f, 31f, ACCENT, 261f)
        radio(UNIFORMS.getOrNull(v[Field.Uniform])?.uppercase(Locale.US) ?: "--", 55f, 501f, 53f, INK, 455f)
        radio("FACE PAINT", 56f, 602f, 31f, ACCENT, 320f)
        radio(FACES.getOrNull(v[Field.Face])?.uppercase(Locale.US) ?: "--", 55f, 655f, 53f, INK, 455f)
        radio("INDEX HISTORY", 655f, 353f, 35f, LCD, 409f)
        radio("30 S", 1225f, 353f, 35f, LCD, 110f, Pen.RIGHT)

        box(655f, 422f, 570f, 292f, 0xff11170e.toInt(), 0f)
        for (i in 0..6) line(655f, 424f + i * 48, 1225f, 424f + i * 48, 0xff465033.toInt())
        for (i in 0..10) line(655f + i * 57, 424f, 655f + i * 57, 712f, 0xff465033.toInt())
        line(655f, 568f, 1225f, 568f, 0xff909a65.toInt())
        radio("100", 636f, 411f, 31f, LCD, 77f, Pen.RIGHT)
        radio("0", 636f, 556f, 31f, LCD, 29f, Pen.RIGHT)
        radio("-100", 636f, 700f, 31f, LCD, 96f, Pen.RIGHT)
        if (known) curve(history, 655f, 424f, 570f, 288f, -100, 100, tint)
    }

    /** The ruled screen of a field instrument. */
    override fun Pen.ground() {
        canvas.drawColor(SCREEN)
        var y = floor(top / 40) * 40
        while (y < bottom) {
            line(left, y, right, y, 0x1ac4e57a, 1.5f)
            y += 40
        }
        var x = floor(left / 40) * 40
        while (x < right) {
            line(x, top, x, bottom, 0x1ac4e57a, 1.5f)
            x += 40
        }
    }

    /** Text in the game's lettering, narrower where it would be wider than [width]. */
    private fun Pen.radio(
        s: String, x: Float, y: Float, size: Float, color: Int, width: Float, align: Paint.Align = Paint.Align.LEFT,
    ) {
        val natural = pictures.width(FONT, s).toFloat() / FONT.width
        val cell = min(size * 0.73f, width / natural)
        val left = if (align == Pen.RIGHT) x - natural * cell else x
        if (!pictures.text(canvas, FONT, s, left, y, cell, size, color))
            label(s, x, y + size * 0.76f, size, color, align, bold = true, width = width)
    }

    private fun Pen.gauge(name: String, value: Int, cap: Int, y: Float, color: Int, segments: Int) {
        radio(name, 56f, y, 41f, INK, 275f)
        radio("$value/$cap", 688f, y, 35f, color, 227f, Pen.RIGHT)
        box(55f, y + 43, 633f, 44f, BLACK, 0f)
        box(60f, y + 48, 623f, 34f, 0xff414331.toInt(), 0f)
        if (value > 0 && cap > 0) box(60f, y + 48, 623f * value / cap, 34f, color, 0f)
        for (i in 1 until segments) box(57f + i * 623f / segments, y + 46, 6f, 38f, BLACK, 0f)
    }

    private companion object {
        const val SCREEN = 0xff20251a.toInt()
        const val LCD = 0xffd9deb4.toInt()
        const val ACCENT = 0xffbbda81.toInt()

        /** The font has the characters from the space to the underscore, in the first two rows of its texture. */
        val FONT = Sheet("font", String(CharArray(64) { ' ' + it }), 32, 15, 20, shaped = true, gap = 1, space = 7)
        val PERCENT = Sheet("percent", "0123456789-%", 12, 48, 64, shaped = true, gap = 9)

        val UNIFORMS = arrayOf("Olive drab", "Tiger stripe", "Leaf", "Tree bark", "Choco chip", "Splitter", "Raindrop",
            "Squares", "Water", "Black", "Snow", "Naked", "Sneaking", "Scientist", "Officer", "Maintenance", "Tuxedo",
            "Hornet stripe", "Spider", "Moss", "Fire", "Spirit", "Cold War", "Snake", "GA-KO", "Desert tiger", "DPM",
            "Flecktarn", "AUSCAM", "Animals", "Fly", "Banana", "Download", "Download", "Download")
        val FACES = arrayOf("No paint", "Woodland", "Black", "Water", "Desert", "Splitter", "Snow", "Kabuki", "Zombie",
            "Oyama", "Mask", "Green", "Brown", "Infinity", "Soviet Union", "UK", "France", "Germany", "Italy", "Spain",
            "Sweden", "Japan", "USA")
    }
}
