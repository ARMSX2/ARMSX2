// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import kotlin.math.min

/** Batman Begins: the bat with the segments of his health, the card of the enemy, and the bars that the game shows by turns. */
internal class BatmanBeginsGauges : GameGauges() {
    override fun draws(pictures: Pictures): Set<Item> = if (NEEDED.all { it in pictures }) DRAWN else emptySet()

    override val bar = BarColours(0xff14161c.toInt(), GOLD, 0xffd9582b.toInt())

    private val night = Paint().apply {
        shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, 0xff232733.toInt(), 0xff07080b.toInt(), Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(night)

    override fun Pen.draw(v: GamePanelFrame) {
        val high = grow(444f, 548f)
        plate(MARGIN, top + MARGIN, 1280f - 2 * MARGIN, high, SKY)
        emblem(v, top + MARGIN, high)
        val y = top + high + 2 * MARGIN
        val low = bottom - MARGIN - y
        plate(MARGIN, y, CARD, low)
        card(v, y, low)
        val x = CARD + 2 * MARGIN
        plate(x, y, 1280f - MARGIN - x, low)
        bars(v, x, 1280f - MARGIN - x, y, low)
    }

    private fun GamePanelFrame.value(at: Int) = values[Field.Points.ordinal + at]

    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float, color: Int = 0xff101217.toInt()) {
        box(x, y, w, h, 0xff3c434f.toInt(), 10f)
        box(x + 3, y + 3, w - 6, h - 6, color, 8f)
    }

    /** A part of a picture: [u], [v], [w] and [h] in its pixels. */
    private fun Pen.piece(name: String, u: Float, v: Float, w: Float, h: Float, x: Float, y: Float, wide: Float, high: Float) {
        val across = wide / w
        val down = high / h
        val (width, height) = SIZES.getValue(name)
        canvas.save()
        canvas.clipRect(x, y, x + wide, y + high)
        pictures.draw(canvas, name, x - u * across, y - v * down, width * across, height * down)
        canvas.restore()
    }

    // ---- His health ----

    private fun Pen.emblem(v: GamePanelFrame, y: Float, high: Float) {
        val k = min((high - 40) / 48, 1160f / 104)
        val left = 640 - 52 * k
        val above = y + (high - 48 * k) / 2 + 4
        val hurt = v.value(HURT)
        if (hurt > 0) {
            canvas.save()
            canvas.clipRect(MARGIN + 3, y + 3, 1280 - MARGIN - 3, y + high - 3)
            pictures.draw(canvas, "glow", left - 12 * k, above - 10 * k, 128 * k, 64 * k, (hurt * 255 / 1000).coerceIn(0, 255) shl 24 or 0xee1100)
            canvas.restore()
        }
        piece("emblem", 3f, 1f, 104f, 46f, left, above, 104 * k, 46 * k)
        for (i in PLACES.indices) {
            val shade = shadeOf(i, v.value(HEALTH), v.value(PART))
            if (shade == 0) continue
            val (u, down, right, under) = CELLS[i * 3 + 3 - shade]
            piece("segments", u, down, right - u, under - down, left + PLACES[i].first * k, above + PLACES[i].second * k, (right - u) * k, (under - down) * k)
        }
    }

    // ---- The enemy: laid out in the game's own pixels ----

    private fun Pen.card(v: GamePanelFrame, y: Float, high: Float) {
        val k = min((CARD - 40) / 143, (high - 32) / 55)
        val left = MARGIN + (CARD - 143 * k) / 2
        val above = y + (high - 55 * k) / 2
        fun part(u: Float, v: Float, w: Float, h: Float, x: Float, y: Float, wide: Float = w) =
            piece("card", u, v, w, h, left + x * k, above + y * k, wide * k, h * k)
        part(66.5f, 1.5f, 32f, 22f, 0f, 0f)
        part(1.5f, 1.5f, 3f, 22f, 32f, 0f)
        part(4.5f, 1.5f, 56f, 22f, 35f, 0f, 104f)
        part(60.5f, 1.5f, 4f, 22f, 139f, 0f)
        part(1.5f, 68.5f, 102f, 17f, 0f, 22f)
        part(1.5f, 49.5f, 102f, 15f, 0f, 39f)
        if (v.value(FOE) == 0) return
        val weapon = v.value(WEAPON)
        if (weapon in 1..WEAPONS) picture("weapon$weapon", left, above - 8 * k, 32 * k, 32 * k)
        label(v.text(NAME, NAME_SIZE).uppercase(), left + 38 * k, above + 15.5f * k, 11.5f * k, GOLD, bold = true, width = 98 * k)
        if (v.value(HEART) >= 0) label("${v.value(HEART)}", left + 80 * k, above + 34.8f * k, 11.5f * k, v.value(HEART_COLOUR), Paint.Align.CENTER, bold = true)
        val share = v.value(FOE_HEALTH) / 1000f
        if (share > 0) part(1.5f, 32.5f, 103 * share, 15f, 0f, 38f)
    }

    // ---- The bars ----

    private fun Pen.bars(v: GamePanelFrame, x: Float, w: Float, y: Float, high: Float) {
        val shown = listOf(REPUTATION, FEAR, WEAKNESS).filter { v.value(it) >= 0 }
        val row = (high - 24) / shown.size.coerceAtLeast(1)
        val k = (w - 56) / 95
        fun bar(value: Int, name: String, strip: Int) {
            val place = shown.indexOf(value)
            if (place < 0) return
            val share = v.value(value)
            val left = x + 28
            val above = y + 12 + place * row + (row - 13 * k - 36) / 2
            piece("bars", 0.5f, 0.5f, 94f, 13f, left, above, 94 * k, 13 * k)
            if (share > 0) {
                val from = 15.5f + strip * 16
                val wide = 89 * share / 1000f
                piece("bars", 0.5f, from, 3f, 16f, left, above - k, 3 * k, 16 * k)
                piece("bars", 3.5f, from, 89f, 16f, left + 3 * k, above - k, wide * k, 16 * k)
                piece("bars", 92.5f, from, 6f, 16f, left + (3 + wide) * k, above - k, 6 * k, 16 * k)
            }
            label(name, x + w / 2, above + 13 * k + 32, 32f, GOLD, Paint.Align.CENTER, bold = true)
        }
        bar(REPUTATION, "REPUTATION", 1)
        bar(FEAR, "AREA FEAR", v.value(FEAR_COLOUR).coerceIn(0, 2))
        bar(WEAKNESS, "VULNERABILITY", 1)
    }

    internal companion object {
        const val HEALTH = 0
        const val PART = 1
        const val HURT = 2
        const val FOE = 3
        const val WEAPON = 4
        const val HEART = 5
        const val HEART_COLOUR = 6
        const val FOE_HEALTH = 7
        const val REPUTATION = 8
        const val FEAR = 9
        const val FEAR_COLOUR = 10
        const val WEAKNESS = 11
        const val NAME = 12
        const val NAME_SIZE = 8

        /** Of segment [i]: 0 is dark, 1 red, 2 orange and 3 yellow. */
        fun shadeOf(i: Int, full: Int, part: Int) = if (i < full) 3 else if (i == full) part.coerceIn(0, 3) else 0

        private const val WEAPONS = 6
        private val SIZES = mapOf("emblem" to (128 to 64), "segments" to (128 to 128), "card" to (128 to 128), "bars" to (128 to 64))
        val NEEDED = SIZES.keys + "glow" + (1..WEAPONS).map { "weapon$it" }
        private val DRAWN = setOf(Item.Health, Item.Foe, Item.HeroPoints, Item.Camouflage, Item.Rage)

        /** Where the segments are on the bat, in its pixels. */
        private val PLACES = listOf(16f to 1f, 23f to 7f, 40f to 11f, 50f to 6f, 58f to 12f, 66f to 8f, 72f to 0f)

        /** Their cells: left, top, right and bottom of the yellow, the orange and the red one of each. */
        private val CELLS = listOf(
            floatArrayOf(0f, 1.1f, 20.2f, 18.3f), floatArrayOf(24.2f, 0f, 44.4f, 17.8f), floatArrayOf(48.1f, 0f, 68.9f, 17.8f),
            floatArrayOf(72.1f, 0f, 91.7f, 15.7f), floatArrayOf(93f, 1.2f, 112.5f, 16.2f), floatArrayOf(0f, 21.2f, 19.9f, 36.7f),
            floatArrayOf(25.1f, 20.1f, 36.7f, 37.8f), floatArrayOf(42.2f, 19.1f, 53.7f, 38f), floatArrayOf(58.1f, 19.2f, 69.4f, 37.6f),
            floatArrayOf(74.2f, 17.1f, 83.8f, 43.6f), floatArrayOf(87f, 17.4f, 96.5f, 43.4f), floatArrayOf(100.2f, 17.6f, 109.5f, 43.4f),
            floatArrayOf(2.1f, 41.2f, 12.8f, 56.3f), floatArrayOf(17.2f, 40.7f, 28.5f, 55.5f), floatArrayOf(32.1f, 42.1f, 43.2f, 57.1f),
            floatArrayOf(48.1f, 47.3f, 67.5f, 61.5f), floatArrayOf(71.2f, 48.2f, 90.6f, 63.4f), floatArrayOf(94.1f, 49.9f, 113.6f, 64.2f),
            floatArrayOf(2.4f, 65.1f, 22.8f, 80.1f), floatArrayOf(24.4f, 65.1f, 44.7f, 80.3f), floatArrayOf(48.4f, 65.1f, 69f, 80.3f),
        )

        private const val MARGIN = 14f
        private const val CARD = 776f
        private const val SKY = 0xff46536b.toInt()
        private const val GOLD = 0xfff8d777.toInt()
    }
}
