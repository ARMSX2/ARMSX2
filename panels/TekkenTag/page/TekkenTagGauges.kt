// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader

/** Tekken Tag Tournament. Both teams face the clock, with the partners waiting below. */
internal class TekkenTagGauges : GameGauges() {
    override val bar = BarColours(NIGHT, Pen.INK, CYAN)

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if ("clock" in pictures) add(Item.Clock)
        if ("won" in pictures && "open" in pictures) add(Item.Score)
        if ("names" in pictures && "life" in pictures && "recover" in pictures && "empty" in pictures && "trim" in pictures) {
            add(Item.Health)
        }
    }

    private val steel = Paint().apply {
        shader = LinearGradient(0f, 40f, 1280f, 760f, 0xff122744.toInt(), 0xff280f20.toInt(), Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() {
        canvas.drawPaint(steel)
        for (x in -800..2400 step 88) {
            line(x + 296f, top, x - 296f, bottom, 0x05d2e4ff, 33f)
            line(x + 314f, top, x - 278f, bottom, 0x08d2e4ff, 2f)
        }
    }

    private fun GamePanelFrame.value(index: Int) = values[Field.Points.ordinal + index]

    override fun Pen.draw(v: GamePanelFrame) {
        box(0f, at(0f), 1280f, 201f * tall, 0x65000000, 0f)
        line(0f, at(201f), 1280f, at(201f), 0x706d8398, 3f)
        line(640f, at(212f), 640f, at(768f), 0x506d8398, 2f)
        timer(v[Field.TimeLeft])
        for (side in 0..1) {
            val centre = 320f + 640f * side
            rounds(side, v.value(12), v.value(13 + side))
            val solo = v.value(side * 6 + 3) < 0
            fighter(v, side * 2, centre, solo)
            if (!solo) {
                line(centre - 250f, at(538f), centre + 250f, at(538f), 0x706d8398, 2f)
                fighter(v, side * 2 + 1, centre, false)
            }
        }
    }

    private fun Pen.timer(seconds: Int) {
        val w = grow(380f, 464f)
        val y = at(203f)
        fill(NIGHT)
        path.rewind()
        path.moveTo(640f - w / 2 - 34, top)
        path.lineTo(640f + w / 2 + 34, top)
        path.lineTo(640f + w / 2, y)
        path.lineTo(640f - w / 2, y)
        path.close()
        canvas.drawPath(path, paint)
        line(640f - w / 2, y, 640f + w / 2, y, CYAN, 4f)
        val h = 166f * tall
        val centre = at(104f)
        if ("clock" !in pictures) {
            val text = if (seconds < 0) "∞" else seconds.toString().padStart(2, '0')
            label(text, 640f, centre + h * .35f, h, Pen.INK, Pen.CENTER, true, w)
        } else if (seconds < 0) {
            pictures.part(canvas, "clock", 560, 200, 632, 245, 640f - h * .8f, centre - h / 2, h * 1.6f, h)
        } else {
            val digit = h * 40 / 47
            pictures.cell(canvas, "clock", seconds / 10, 10, 40, 47, 640f - digit, centre - h / 2, digit, h)
            pictures.cell(canvas, "clock", seconds % 10, 10, 40, 47, 640f, centre - h / 2, digit, h)
        }
    }

    /** The first win is the one next to the clock. A single-round match has no markers. */
    private fun Pen.rounds(side: Int, count: Int, won: Int) {
        val x = if (side == 0) 208f else 1072f
        val nameY = at(if (count > 1) 56f else 100f)
        val k = if (count > 1) 4f * tall else 6f * tall
        val row = if (side == 0) 140 else 152
        val width = if (side == 0) 24 else 28
        if (!pictures.part(canvas, "names", 400, row, 400 + width, row + 11, x - width * k / 2, nameY - 5.5f * k, width * k, 11f * k)) {
            label(if (side == 0) "1P" else "2P", x, nameY + 5f * k, 15f * k, Pen.INK, Pen.CENTER, true)
        }
        if (count < 2) return
        val step = grow(64f, 73f)
        val y = at(136f)
        for (i in 0 until count) {
            val cx = x + (i - (count - 1) * .5f) * if (side == 0) -step else step
            val full = i < won
            val from = if (full) 400 else 428
            val art = if (full) "won" else "open"
            if (!pictures.part(canvas, art, from, 30, from + 28, 50, cx - step * .7f, y - step / 2, step * 1.4f, step)) {
                disc(cx, y, step * .45f, CHROME)
                disc(cx, y, step * .38f, if (full) GOLD else WELL)
                if (full) disc(cx - step * .09f, y - step * .12f, step * .12f, Pen.INK)
            }
        }
    }

    private fun Pen.fighter(v: GamePanelFrame, member: Int, x: Float, solo: Boolean) {
        val partner = member % 2 == 1
        val name = v.value(3 * member)
        val life = v.value(3 * member + 1)
        val limit = v.value(3 * member + 2)
        val y = at(if (solo) 294f else if (partner) 585f else 255f)
        val w = if (partner) grow(392f, 452f) else grow(510f, 568f)
        val h = w * 14 / 128
        val left = name / 13 * 128
        val top = 50 + name % 13 * 15
        if (!pictures.part(canvas, "names", left, top, left + 128, top + 14, x - w / 2, y - h / 2, w, h)) {
            val text = v.text(15 + 3 * member, 3).ifEmpty { if (partner) "TAG" else if (member == 0) "1P" else "2P" }
            label(text, x, y + h * .46f, h * 1.3f, Pen.INK, Pen.CENTER, true, w)
        }
        val barTop = if (solo) 378f else if (partner) 626f else 302f
        val barHeight = if (solo) 134f else if (partner) 68f else 92f
        gauge(x, at(barTop), if (partner) 494f else 572f, barHeight * tall, member < 2, life, limit)
        val base = if (solo) 752f else if (partner) 765f else 502f
        val size = if (solo) 204f else if (partner) 74f else 108f
        val percent = when (life) {
            0 -> 0
            1000 -> 100
            else -> ((life + 5) / 10).coerceIn(1, 99)
        }
        label("$percent%", x, at(base), size * tall, if (life == 0) RED else if (partner) CHROME else Pen.INK, Pen.CENTER, true, 520f)
    }

    /** Life fills outwards from the centre. The red section is how much further the fighter can recover. */
    private fun Pen.gauge(x: Float, y: Float, w: Float, h: Float, leftTeam: Boolean, life: Int, limit: Int) {
        val cap = h * .27f
        val width = w - 2 * cap
        val start = x - width / 2
        val end = x + width / 2
        fun strip(name: String, u: Int, from: Int, to: Int, colour: Int) {
            if (to <= from) return
            val at = if (leftTeam) end - width * to / 1000 else start + width * from / 1000
            val size = width * (to - from) / 1000
            if (!pictures.part(canvas, name, u, 0, u + 16, 28, at, y, size, h)) {
                box(at, y, size, h, colour, 0f)
                box(at, y + h * .45f, size, h * .18f, 0x60ffffff, 0f)
            }
        }
        box(x - w / 2, y, w, h, NIGHT, 0f)
        strip("empty", 440, limit, 1000, WELL)
        strip("recover", 460, life, limit, RED)
        strip("life", 400, 0, life, CYAN)
        if ("trim" in pictures) {
            pictures.part(canvas, "trim", 480, 0, 488, 28, start - cap, y, cap, h)
            pictures.part(canvas, "trim", 488, 0, 496, 28, end, y, cap, h)
        } else {
            box(start - cap, y, cap, h, CHROME, 0f)
            box(end, y, cap, h, CHROME, 0f)
            box(start, y, width, h * .08f, CHROME, 0f)
            box(start, y + h * .92f, width, h * .08f, CHROME, 0f)
        }
    }

    private companion object {
        const val NIGHT = 0xff0b0e18.toInt()
        const val CHROME = 0xffc7d0da.toInt()
        const val GOLD = 0xffffc62f.toInt()
        const val CYAN = 0xff19eaf1.toInt()
        const val RED = 0xffff3846.toInt()
        const val WELL = 0xff351921.toInt()
    }
}
