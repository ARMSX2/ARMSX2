// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Path

/** Ape Escape 2: the cookies, the gadgets by their buttons, and what the game only shows now and then: lives, coins and monkeys left. */
internal class ApeEscape2Gauges : GameGauges() {
    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if (COOKIES.all { it in pictures }) add(Item.Health)
        if (GADGETS.all { it in pictures }) add(Item.Weapon)
        if ("number_m" !in pictures) return@buildSet
        if ("life" in pictures) add(Item.Party)
        if ("medal2" in pictures) add(Item.Money)
        if (MONKEYS.all { it in pictures }) add(Item.Goal)
    }

    override val bar = BarColours(GROUND, 0xfff4fbff.toInt(), YELLOW)

    private val rays = Path().apply {
        for (i in 0 until RAYS) {
            val (x, y) = around(i * 2, 1500f)
            val (x2, y2) = around(i * 2 + 1, 1500f)
            moveTo(0f, 0f)
            lineTo(x, y)
            lineTo(x2, y2)
            close()
        }
    }

    private fun around(step: Int, far: Float): Pair<Float, Float> {
        val angle = step * Math.PI / RAYS
        return (kotlin.math.cos(angle) * far).toFloat() to (kotlin.math.sin(angle) * far).toFloat()
    }

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        canvas.save()
        canvas.translate(640f, 330f)
        fill(RAY)
        canvas.drawPath(rays, paint)
        canvas.restore()
    }

    private fun GamePanelFrame.value(at: Int) = values[Field.Points.ordinal + at]

    override fun Pen.draw(v: GamePanelFrame) {
        box(0f, top + 16, 1280f, 4f, LINE, 0f)
        box(0f, bottom - 20, 1280f, 4f, LINE, 0f)
        if (v.value(HAS_COOKIES) != 0) cookies(v)
        gadgets(v, if (v.value(HAS_COOKIES) != 0) 910f else 640f)
        val y = bottom - 134
        lives(v, y)
        coins(v, y)
        if (v.value(LEFT) > 0) monkeys(v, y)
    }

    /** Writes in the game's own digits with their middle at [y], and returns where they end. */
    private fun Pen.write(text: String, x: Float, y: Float, dark: Boolean = false): Float {
        val wide = SIZE * DIGITS.width / DIGITS.height
        if (pictures.text(canvas, DIGITS, text, x, y - SIZE / 2, wide, SIZE, 0)) {
            if (dark) pictures.text(canvas, DIGITS, text, x, y - SIZE / 2, wide, SIZE, VEIL)
            return x + (pictures.width(DIGITS, text) + DIGITS.gap) * SIZE / DIGITS.height
        }
        label(text, x, y + SIZE * .3f, SIZE * .8f, if (dark) DARK else YELLOW, bold = true)
        return x + text.length * SIZE * .5f
    }

    // ---- The cookies ----

    /** They lie in the flame from its tail up, each on the one before it. */
    private fun Pen.cookies(v: GamePanelFrame) {
        val x = 432f
        val y = at(160f)
        val size = 128 * FLAME
        picture("bisc_paint", x - 76 * FLAME, y - 28 * FLAME, size, size)
        val whole = v.value(COOKIES_WHOLE)
        val all = (whole + if (v.value(COOKIE_BROKEN) != 0) 1 else 0).coerceIn(0, PLACES.size)
        for (i in 0 until all) {
            val (across, down) = PLACES[i]
            val broken = i >= whole
            if (!pictures.cell(canvas, "biscuit", if (broken) 15 else 0, 4, 64, 64, x + across - 90, y + down - 90, 180f, 180f))
                disc(x + across, y + down, 84f, if (broken) RED else BISCUIT)
        }
    }

    // ---- The gadgets ----

    /** Each lies on its button, and the one in hand is the largest. */
    private fun Pen.gadgets(v: GamePanelFrame, x: Float) {
        val y = at(300f)
        val hand = v.value(HAND)
        for (i in (0 until BUTTONS).sortedBy { it == hand }) {
            val (across, down) = BY_BUTTON[i]
            val gadget = v.value(GADGET + i)
            val held = i == hand && gadget != 0
            if (held) disc(x + across, y + down, 124f, GLOW)
            if (held) disc(x + across, y + down, 112f, SHINE)
            if (!pictures.cell(canvas, "button", i, 4, 32, 32, x + across - 88, y + down - 88, 176f, 176f)) disc(x + across, y + down, 66f, SHADE)
            if (gadget == 0) continue
            val size = if (held) 220f else 156f
            val name = if (gadget <= IN_FIRST) "mecha1" else "mecha7"
            val cell = if (gadget <= IN_FIRST) gadget - 1 else gadget - IN_FIRST - 1
            pictures.cell(canvas, name, cell, if (gadget <= IN_FIRST) 5 else 2, 96, 96, x + across - size / 2, y + down - size / 2, size, size)
        }
    }

    // ---- The counters ----

    private fun Pen.lives(v: GamePanelFrame, y: Float) {
        box(36f, y - 82, 310f, 164f, SHADE, 30f)
        pictures.cell(canvas, "life", v.value(JACKET), 2, 48, 48, 40f, y - 62, 124f, 124f)
        write("x${v.value(LIVES)}", 158f, y)
    }

    /** The game has always three digits, and those in front of the number are dark. */
    private fun Pen.coins(v: GamePanelFrame, y: Float) {
        box(362f, y - 82, 382f, 164f, SHADE, 30f)
        pictures.cell(canvas, "medal2", 0, 1, 48, 48, 370f, y - 62, 124f, 124f)
        val number = v.value(COINS).toString()
        val x = write("x", 486f, y)
        write(number, if (number.length < 3) write("0".repeat(3 - number.length), x, y, dark = true) else x, y)
    }

    /** Up to four of them have a face each. */
    private fun Pen.monkeys(v: GamePanelFrame, y: Float) {
        box(760f, y - 82, 484f, 164f, SHADE, 30f)
        val left = v.value(LEFT)
        val heads = if (left <= MOST_HEADS) left else 1
        val face = FACES.getOrElse(v.value(FACE)) { FACES[0] }
        val name = if (face < FIRST_SPECIAL) "face_saru" else "face_col"
        val cell = if (face < FIRST_SPECIAL) face else face - FIRST_SPECIAL
        val words = 176f
        canvas.save()
        canvas.clipRect(776f, y - 34, 776 + words, y + 34)
        pictures.draw(canvas, "pause_remain", 776f, y - 34, 128 * words / 78, 128 * words / 78)
        canvas.restore()
        val size = if (heads > 3) 88f else 96f
        val step = if (heads > 2) (1234f - 956 - size) / (heads - 1) else 100f
        for (i in 0 until heads) {
            if (!pictures.cell(canvas, name, cell, 5, 48, 48, 956 + i * step, y - size / 2, size, size)) disc(956 + size / 2 + i * step, y, size * .4f, BISCUIT)
        }
        if (left > MOST_HEADS) write("x$left", 1052f, y)
    }

    internal companion object {
        const val HAS_COOKIES = 0
        const val COOKIES_WHOLE = 1
        const val COOKIE_BROKEN = 2
        const val GADGET = 3
        const val BUTTONS = 4
        const val HAND = 7
        const val JACKET = 8
        const val LIVES = 9
        const val COINS = 10
        const val LEFT = 11
        const val FACE = 12

        private val COOKIES = listOf("biscuit", "bisc_paint")
        private val GADGETS = listOf("mecha1", "mecha7", "button")
        private val MONKEYS = listOf("face_saru", "face_col", "pause_remain")
        private val DIGITS = Sheet("number_m", "0123456789-x", 9, 28, 32, shaped = true, gap = 1)

        private const val SIZE = 72f
        private const val FLAME = 4.1f
        private val PLACES = listOf(-245f to 282f, -210f to 200f, -156f to 122f, -92f to 52f, 0f to 0f)
        private val BY_BUTTON = listOf(0f to -152f, 214f to 0f, 0f to 152f, -214f to 0f)

        /** The first picture has ten gadgets, and the second the other two. */
        private const val IN_FIRST = 10

        /** The faces by the game's numbers. From 10 on they are those of the second picture. */
        private const val FIRST_SPECIAL = 10
        private const val MOST_HEADS = 4
        internal val FACES = listOf(6, 10, 11, 14, 16, 12, 15, 13, 17, 0, 2, 1, 3, 4, 5)

        private const val RAYS = 14
        private const val GROUND = 0xff125ca8.toInt()
        private const val RAY = 0xff1a6cc0.toInt()
        private const val LINE = 0xffbfe4ff.toInt()
        private const val SHADE = 0xb0082c5c.toInt()
        private const val GLOW = 0x4060fff0
        private const val SHINE = 0x5080fff4
        private const val YELLOW = 0xffffe03c.toInt()
        private const val DARK = 0xff9a8458.toInt()
        private const val VEIL = 0xb0243850.toInt()
        private const val BISCUIT = 0xffd8bc88.toInt()
        private const val RED = 0xffff8060.toInt()
    }
}
