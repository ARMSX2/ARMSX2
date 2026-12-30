// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.min

/** The battle's Press Turn icons and the party, in the same order as on the upper screen. */
internal class NocturneGauges : GameGauges() {
    override val bar = BarColours(BLACK, LILAC, VIOLET)

    override fun draws(pictures: Pictures) = setOf(Item.Party, Item.Turns)

    override fun Pen.ground() {
        canvas.drawColor(BLACK)
        for (i in -16..16) {
            val x = 640f + i * 112f
            line(x - top, top, x - bottom, bottom, 0x283c315f, 54f)
            line(x + 36f - top, top, x + 36f - bottom, bottom, 0x332e284b, 3f)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = NocturneFrame(v)
        val count = data.members.coerceIn(1, NocturneFrame.PARTY)
        turns(data)
        val h = (at(768f) - at(156f)) / count
        for (i in 0 until count) {
            val y = at(156f) + i * h
            val focused = i == data.selected
            val name = if (i == 0) "Demi-fiend" else buildString {
                for (j in 0 until NocturneFrame.LETTERS) {
                    val code = data.letter(i, j)
                    if (code == 0) break
                    append(code.toChar())
                }
            }.ifEmpty { "Demon" }

            val nameHeight = if (count == 1) h * .23f else h
            val x = if (focused) 22f else 50f
            strip(x, y + 5f, 1256f, nameHeight - 10f, if (focused) ACTIVE else WINDOW)
            if (focused) strip(x, y + 5f, x + 106f, nameHeight - 10f, BLUE)
            val nameSize = min(nameHeight * .46f, if (count == 1) 92f else 64f)
            label(name, x + 86f, y + nameHeight / 2 + nameSize * .34f, nameSize, LILAC, bold = true,
                width = if (count == 1) 1010f else 316f)
            if (count == 1) {
                meter(106f, y + h * .23f, 1110f, h * .38f, data.health(i), data.maxHealth(i), true)
                meter(106f, y + h * .61f, 1110f, h * .38f, data.magic(i), data.maxMagic(i), false)
            } else {
                meter(478f, y, 350f, h, data.health(i), data.maxHealth(i), true)
                meter(870f, y, 350f, h, data.magic(i), data.maxMagic(i), false)
            }
            if (i == count - 1) box(46f, y + h - 2.5f, 1210f, 5f, RIM, 0f)
            else line(46f, y + h, 1256f, y + h, RULE, 2f)
        }
    }

    private fun Pen.strip(x: Float, y: Float, end: Float, h: Float, color: Int) {
        val cut = min(h * .36f, 68f)
        path.rewind()
        path.moveTo(x + cut, y)
        path.lineTo(end, y)
        path.lineTo(end - cut, y + h)
        path.lineTo(x, y + h)
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    private fun Pen.turns(data: NocturneFrame) {
        val enemy = data.side == NocturneFrame.ENEMY
        val color = if (enemy) RED else VIOLET
        val y = at(83f)
        strip(24f, at(34f), 600f, 94f * tall, if (enemy) CRIMSON else INDIGO)
        box(58f, at(34f), 542f, 3f, color, 0f)
        for (i in 0..2) strip(607f + i * 31, at(102f), 632f + i * 31, 26f * tall, color)
        if (data.side == 0) {
            label("PARTY", 96f, y + 22f * tall, 66f * tall, LILAC, bold = true)
        } else if (pictures.widthOf("turn") != null && pictures.widthOf("icons") != null) {
            val from = if (enemy) 44 else 65
            pictures.part(canvas, "turn", 1, from, 107, from + 20, 86f, y - 28f * tall, 278f, 56f * tall)
            if (enemy) pictures.part(canvas, "turn", 118, 74, 179, 94, 380f, y - 28f * tall, 160f, 56f * tall)
            else pictures.part(canvas, "icons", 153, 84, 214, 104, 380f, y - 28f * tall, 160f, 56f * tall)
        } else {
            label(if (enemy) "ENEMY TURN" else "PLAYER TURN", 78f, y + 20f * tall, 60f * tall, color,
                bold = true, width = 472f)
        }
        val total = (data.full + data.flashing).coerceAtMost(NocturneFrame.ICONS)
        val step = min(113f, 620f / total.coerceAtLeast(1))
        val k = min(2.12f * tall, step / 54f)
        for (i in 0 until total) {
            val x = 1244f - (i + .5f) * step
            val half = i >= data.full
            val wing = if (enemy) 1 else 36
            val head = if (enemy) 176 else 135
            if (pictures.part(canvas, "icons", wing, 36, wing + 34, 92, x - 12f * k, y - 28f * k, 34f * k, 56f * k)) {
                pictures.part(canvas, "icons", head, 2, head + 40, 35, x - 27f * k, y - 25f * k, 40f * k, 33f * k)
                if (half) disc(x, y, 6f * k, LILAC)
            } else {
                label(if (half) "½" else "◆", x, y + 11f * k, 38f * k, color, Pen.CENTER, bold = true, width = step - 6f)
            }
        }
        box(34f, at(151f), 1222f, 5f, RIM, 0f)
    }

    private fun Pen.meter(x: Float, y: Float, w: Float, h: Float, amount: Int, most: Int, health: Boolean) {
        val large = w > 500f
        val size = min(h * .61f, if (large) 176f else 99f)
        val base = y + h * .46f + size * .32f
        val labelSize = if (large) 86f else 40f
        val ink = if (health && amount * 4 <= most) RED else LILAC
        val accent = if (health) AMBER else VIOLET
        val right = x + w
        val gap = if (large) 308f else 106f
        label(if (health) "HP" else "MP", x, base, labelSize, accent, bold = true)
        label(amount.toString(), right - gap, base, size, ink, RIGHT, bold = true, width = if (large) 460f else 172f)
        label("/ $most", right, base, size * .45f, DIM, RIGHT, bold = true, width = gap - 10f)

        val top = base + h * .07f
        val height = if (large) 32f * tall else 17f * tall
        box(x, top, w, height, TRACK, 1f)
        if (amount <= 0 || most <= 0) return
        val length = w * amount / most
        val from = if (health) 13 else 27
        if (!pictures.part(canvas, "meters", 1, from, 51, from + 6, x, top, length, height)) {
            box(x, top, length, height, accent, 1f)
            box(x, top, length, height * .2f, LILAC, 1f)
        }
    }

    private companion object {
        const val BLACK = 0xff0c0b14.toInt()
        const val WINDOW = 0xe7161523.toInt()
        const val ACTIVE = 0xff153351.toInt()
        const val BLUE = 0xff247bb0.toInt()
        const val CRIMSON = 0xff4b182d.toInt()
        const val INDIGO = 0xff29244f.toInt()
        const val RULE = 0xff524e72.toInt()
        const val RIM = 0xff9690db.toInt()
        const val TRACK = 0xff322d44.toInt()
        const val LILAC = 0xffe1dfff.toInt()
        const val DIM = 0xffafaed3.toInt()
        const val RED = 0xffff90aa.toInt()
        const val AMBER = 0xffffbd80.toInt()
        const val VIOLET = 0xffada5ff.toInt()
    }
}
