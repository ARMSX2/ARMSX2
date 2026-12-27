// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Path
import java.util.Locale

/** Sonic Riders: Zero Gravity: the course with everyone on it, the clock, the rings with what they buy, the speed and the gravity. */
internal class SonicRidersGauges : GameGauges() {
    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if (DISPLAY !in pictures) return@buildSet
        add(Item.Clock)
        add(Item.Speed)
        add(Item.Energy)
        if ("gear" in pictures && "names" in pictures && "names 2" in pictures) {
            add(Item.Money)
            add(Item.Weapon)
        }
        if ("places" in pictures) {
            add(Item.Rank)
            add(Item.Lap)
        }
        if ("course" in pictures && "heads" in pictures) add(Item.Map)
    }

    override val bar = BarColours(GROUND, 0xfff0fcff.toInt(), CYAN)

    private val shape = Path()

    /** The dark blue of the game's plates, with slanted bands of light. */
    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        for (i in BANDS) {
            shape.rewind()
            shape.moveTo(band(i, top), top)
            shape.lineTo(band(i, top) + BAND, top)
            shape.lineTo(band(i, bottom) + BAND, bottom)
            shape.lineTo(band(i, bottom), bottom)
            shape.close()
            fill(0x1430a8ff)
            canvas.drawPath(shape, paint)
        }
    }

    private fun GamePanelFrame.value(at: Int) = values[Field.Points.ordinal + at]

    override fun Pen.draw(v: GamePanelFrame) {
        val parts = v.value(PARTS)
        clock(v, top + 34)
        rings(v, at(158f))
        gear(v, at(266f))
        if (parts and HAS_SPEED != 0) speed(v)
        if (parts and HAS_MAP != 0) map(v)
        if (v.value(PLACE) != 0) place(v.value(PLACE))
        if (v.value(LAPS) != 0) lap(v)
    }

    /** A part of a picture of [size] pixels each way: from [u], [w] and so large, [k] units to a pixel. */
    private fun Pen.part(name: String, size: Int, u: Float, w: Float, wide: Float, high: Float, x: Float, y: Float, k: Float) {
        canvas.save()
        canvas.clipRect(x, y, x + wide * k, y + high * k)
        pictures.draw(canvas, name, x - u * k, y - w * k, size * k, size * k)
        canvas.restore()
    }

    private fun Pen.shown(u: Float, w: Float, wide: Float, high: Float, x: Float, y: Float, k: Float) = part(DISPLAY, 256, u, w, wide, high, x, y, k)

    /** The plates between two lines of light. */
    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float) {
        box(x, y, w, h, PLATE, 0f)
        box(x, y, w, 3f, LINE, 0f)
        box(x, y + h - 3, w, 3f, LINE, 0f)
    }

    /** The middle one of the game's three sizes. */
    private fun Pen.digits(text: String, x: Float, y: Float, k: Float) {
        var at = x
        for (ch in text) {
            when (ch) {
                '\'' -> shown(44f, 83f, 13f, 21f, at, y, k)
                '"' -> shown(57f, 83f, 16f, 21f, at, y, k)
                '/' -> shown(95f, 104f, 15f, 18f, at, y + 2 * k, k)
                else -> (ch - '0').let { shown(it % 8 * 22f, if (it < 8) 62f else 83f, 22f, 21f, at, y, k) }
            }
            at += widthOf(ch) * k
        }
    }

    private fun widthOf(ch: Char) = when (ch) {
        '\'' -> 11f
        '"' -> 15f
        '/' -> 14f
        else -> 20f
    }

    private fun Pen.clock(v: GamePanelFrame, y: Float) {
        plate(LEFT, y, WIDE, 92f)
        shown(9f, 158f, 40f, 15f, LEFT + 14, y + 26, 2.7f)
        digits(timeOf(v.value(TIME)), LEFT + 146, y + 11, 3.4f)
    }

    private fun Pen.rings(v: GamePanelFrame, y: Float) {
        plate(LEFT + 60, y + 8, WIDE - 60, 84f)
        shown(176f, 55f, 45f, 44f, LEFT, y - 4, 2.5f)
        shown(232f, 55f, 19f, 19f, LEFT + 24, y + 22, 2.8f)
        digits("%03d/%03d".format(Locale.ROOT, v.value(RINGS), v.value(MOST_RINGS)), LEFT + 150, y + 15, 3.3f)
    }

    /** What the rings buy. One that he can have now is bright with its name below, one that he had is empty. */
    private fun Pen.gear(v: GamePanelFrame, y: Float) {
        val k = 4f
        var ready = 0
        for (i in 0 until GEAR_PARTS) {
            val it = v.value(GEAR + i)
            if (it == 0) continue
            val x = LEFT + 60 + i * 215f
            if (i > 0 && v.value(GEAR + i - 1) != 0) box(x - 62, y + 69, 70f, 16f, LINE, 0f)
            val is_ready = it and READY != 0
            val used = it and USED != 0
            val number = if (used) EMPTY_PART else (it and 0xff) - 1
            if (is_ready) {
                ready = it and 0xff
                disc(x + 75, y + 76, 86f, WHITE)
            }
            part("gear", 256, number % 6 * 40f, number / 6 * 40f, 40f, 40f, x, y, k)
            if (!is_ready && !used) disc(x + 75, y + 76, 76f, 0x90061c30.toInt())
        }
        if (ready !in 1..NAMES) return
        val name = ready - 1
        val low = y + 170
        val large = 3.4f
        if (name < 14) part("names", 256, name / 7 * 128f, name % 7 * 24f, 128f, 24f, LEFT + 60, low, large)
        else (name - 14).let { part("names 2", 256, it / 10 * 128f, it % 10 * 24f, 128f, 24f, LEFT + 60, low, large) }
        // The button for it.
        shown(152f, 112f, 25f, 25f, LEFT + 520, low, 3.1f)
    }

    private fun Pen.speed(v: GamePanelFrame) {
        val low = bottom - 34
        val y = low - 86
        // The digits, with the lamp beside them.
        shown(9f, 173f, 52f, 15f, LEFT + 170, y - 74, 2.7f)
        for ((i, ch) in "%03d".format(Locale.ROOT, v.value(SPEED)).withIndex()) (ch - '0').let { shown(it % 5 * 34f, it / 5 * 31f, 34f, 31f, LEFT + 312 + i * 122, y - 140, 4.1f) }
        val gravity = v.value(GRAVITY) > 0
        disc(LEFT + 78, y - 4, 58f, if (gravity) CYAN else 0xff7c868c.toInt())
        if (gravity) disc(LEFT + 78, y - 4, 30f, 0xff128ea8.toInt())
        shown(176f, 0f, 55f, 54f, LEFT, y - 80, 3f)
        box(LEFT + 160, y, WIDE - 160, 86f, PLATE, 0f)
        box(LEFT + 160, low - 3, WIDE - 160, 3f, LINE, 0f)
        label("GRAVITY", LEFT + 172, y + 30, 29f, PALE, bold = true)
        val from = LEFT + 172
        val wide = WIDE - 184
        box(from, y + 40, wide, 36f, 0xff020a14.toInt(), 0f)
        val now = v.value(GRAVITY) / 1000f
        val before = v.value(GRAVITY_BEFORE) / 1000f
        if (before > now) box(from, y + 40, wide * before, 36f, 0xffd8f4ff.toInt(), 0f)
        if (now > 0) box(from, y + 40, wide * now, 36f, CYAN, 0f)
    }

    // ---- The course ----

    private fun Pen.map(v: GamePanelFrame) {
        val y = top + 34 + RADIUS
        disc(MAP_X, y, RADIUS, LINE)
        disc(MAP_X, y, RADIUS - 4, 0xff07202e.toInt())
        for (i in -3..3) {
            val reach = kotlin.math.sqrt(1f - (i / 4f) * (i / 4f)) * (RADIUS - 4)
            line(MAP_X + i * RADIUS / 4, y - reach, MAP_X + i * RADIUS / 4, y + reach, 0x402fb8b0, 2f)
            line(MAP_X - reach, y + i * RADIUS / 4, MAP_X + reach, y + i * RADIUS / 4, 0x402fb8b0, 2f)
        }
        pictures.draw(canvas, "course", MAP_X - 64 * K, y - 64 * K * TALL, 128 * K, 128 * K * TALL)
        // He is on top of the others.
        for (i in RACERS - 1 downTo 0) {
            val head = v.value(HEADS + i)
            if (head == 0) continue
            val who = (head ushr 24) - 1
            val x = MAP_X + (((head shr 12 and 0xfff) - HEAD_FROM) / 10f - 64) * K
            val down = y + (((head and 0xfff) - HEAD_FROM) / 10f - 64) * K * TALL
            val k = if (i == 0) 3.2f else 2.6f
            part("heads", 128, who % 4 * 31f, who / 4 * 25f, 31f, 25f, x - 15.5f * k, down - 12.5f * k, k)
        }
    }

    private fun Pen.place(place: Int) {
        val k = 2.6f
        val y = bottom - 34 - 62 * k
        // The first three have their colours.
        val (u, w, wide) = PLACES[place.coerceIn(1, 8) - 1]
        part("places", 256, u, w, wide, 62f, 800f + (68 - wide) * k, y, k)
        val ending = minOf(place, 4) - 1
        part("places", 256, 136f + ending / 2 * 60, 186f + ending % 2 * 34, 60f, 34f, 965f, y + 28 * k, 1.9f)
    }

    private fun Pen.lap(v: GamePanelFrame) {
        val y = bottom - 34 - 128
        plate(1068f, y, 178f, 128f)
        shown(9f, 188f, 33f, 15f, 1108f, y + 8, 2.7f)
        val text = "${v.value(LAP)}/${v.value(LAPS)}"
        val k = minOf(3.2f, 170 / text.sumOf { widthOf(it).toDouble() }.toFloat())
        digits(text, 1157 - text.sumOf { widthOf(it).toDouble() }.toFloat() * k / 2, y + 52, k)
    }

    internal companion object {
        const val PARTS = 0
        const val TIME = 1
        const val SPEED = 2
        const val GRAVITY = 3
        const val GRAVITY_BEFORE = 4
        const val RINGS = 5
        const val MOST_RINGS = 6
        const val PLACE = 7
        const val LAP = 8
        const val LAPS = 9
        const val GEAR = 10
        const val HEADS = 13

        const val HAS_SPEED = 1
        const val HAS_MAP = 2
        const val READY = 0x100
        const val USED = 0x200
        const val HEAD_FROM = 1000

        /** Of hundredths of a second, as the game writes it. */
        fun timeOf(time: Int) = "%02d'%02d\"%02d".format(Locale.ROOT, time / 6000, time / 100 % 60, time % 100)

        /** Where the left edge of a band of light is at [y]. It goes by the drawing alone, so that a band goes on from the panel's bar to the page. */
        fun band(i: Int, y: Float) = i * 400f + (848 - y) * .3f - 200

        /** As many as a wide screen has room for. */
        private val BANDS = -2..5
        private const val BAND = 160f

        private const val DISPLAY = "display"
        private const val GEAR_PARTS = 3
        private const val RACERS = 8
        private const val EMPTY_PART = 28
        private const val NAMES = 28

        /** Where the picture has the numbers from 1 to 8, and how wide. */
        private val PLACES = listOf(
            Triple(204f, 0f, 52f), Triple(136f, 62f, 68f), Triple(136f, 124f, 68f), Triple(0f, 186f, 68f),
            Triple(68f, 0f, 68f), Triple(68f, 62f, 68f), Triple(68f, 124f, 68f), Triple(68f, 186f, 68f),
        )

        private const val LEFT = 34f
        private const val WIDE = 690f
        private const val MAP_X = 986f
        private const val RADIUS = 260f

        /** Of the course's picture. The game's screen is a little taller than its pixels say. */
        private const val K = 3.3f
        private const val TALL = 1.07f

        private const val GROUND = 0xff061a30.toInt()
        private const val PLATE = 0xff0b3357.toInt()
        private const val LINE = 0xff2fb8d0.toInt()
        private const val CYAN = 0xff18e8f4.toInt()
        private const val PALE = 0xffa8dcff.toInt()
        private const val WHITE = 0xfff0ffff.toInt()
    }
}
