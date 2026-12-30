// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT

/** Formation in the menu's order. Blue rows fight, green ones are the replacements. */
internal class MSSagaGauges : GameGauges() {
    override val bar = BarColours(DARK, WHITE, RUST)

    override fun Pen.ground() {
        canvas.drawColor(DARK)
        for (i in -18..18) {
            val x = 86f * i
            line(x - top, top, x - bottom, bottom, 0xff102532.toInt(), 1.5f)
        }
    }

    private fun Pen.gauge(x: Float, y: Float, caption: String, value: Int, maximum: Int, colour: Int) {
        val base = y + 13f * tall
        label(caption, x, base, grow(31f, 36f), colour, bold = true)
        label("$value", x + 198f, base, grow(51f, 62f), WHITE, RIGHT, true, width = 138f)
        label("/ $maximum", x + 320f, base, grow(33f, 39f), PALE, RIGHT, width = 114f)
        val edge = y + 26f * tall
        box(x, edge, 320f, 9f * tall, DARK, 0f)
        if (value > 0 && maximum > 0) {
            val w = 320f * value.coerceAtMost(maximum) / maximum
            box(x, edge, w, 9f * tall, colour, 0f)
            line(x, edge, x + w, edge, 0x88ffffff.toInt())
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = MSSagaFrame(v)
        val seats = data.members.coerceIn(1, MSSagaFrame.PARTY)
        box(24f, at(16f), 356f, 54f * tall, 0xffa84323.toInt(), 0f)
        label("FORMATION", 48f, at(57f), grow(39f, 45f), WHITE, bold = true)
        for (i in 0..2) {
            val x = 374f + i * 15
            line(x, at(69f), x + 25f, at(17f), RUST, 7f)
        }
        label("CREDIT", 933f, at(56f), grow(30f, 37f), BRASS, RIGHT, true)
        label("${data.credit}", 1242f, at(59f), grow(45f, 55f), WHITE, RIGHT, true, 286f)
        val step = 704f / seats
        for (i in 0 until seats) {
            val front = i < MSSagaFrame.FRONT
            val y = at(84f + i * step)
            val h = (step - 7f) * tall
            val mid = y + h / 2
            val accent = if (front) SKY else MINT
            val fill = if (front) 0xff223752.toInt() else 0xff194339.toInt()
            box(24f, y, 1232f, h, fill, 0f)
            line(24f, y, 1256f, y, if (front) STEEL else PINE)
            box(24f, y, 68f, h, 0x6205101a, 0f)
            box(24f, y, 5f, h, accent, 0f)
            label("${i + 1}", 58f, mid + 14f * tall, grow(42f, 48f), accent, CENTER, true)
            val pilot = data.pilot(i)
            val suit = data.suit(i)
            val face = "face${data.portrait(i)}"
            if (seats <= 2) {
                val base = y + h * .26f
                val size = minOf(186f, h * .45f)
                val x = if (picture(face, 110f, base - size / 2, size, size)) 125f + size else 126f
                label(pilot, x, base, grow(58f, 70f), WHITE, bold = true, width = 780f - x)
                label(suit, x, base + 52f * tall, grow(40f, 48f), SKY, width = 780f - x)
                label("Lv ${data.level(i)}", 973f, base, grow(44f, 52f), PALE, RIGHT, true, 178f)
                label("EN ${data.energy(i)}", 1214f, base, grow(44f, 52f), BRASS, RIGHT, true, 205f)
                val solo = seats == 1
                val k = if (solo) 2.9f else 1.55f
                enlarged(k, 0f, 0f, if (solo) 196f else 125f, y + h * (if (solo) .48f else .68f)) {
                    gauge(0f, 0f, "HP", data.health(i), data.healthMax(i), GREEN)
                }
                enlarged(k, 0f, 0f, if (solo) 196f else 708f, y + h * (if (solo) .8f else .68f)) {
                    gauge(0f, 0f, "TP", data.technique(i), data.techniqueMax(i), CYAN)
                }
                continue
            }
            val size = minOf(h, 120f)
            val x = if (picture(face, 91f, mid - size / 2, size, size)) 102f + size else 115f
            label(pilot, x, mid - 3f * tall, grow(43f, 51f), WHITE, bold = true, width = 405f - x)
            label(suit, x, mid + 36f * tall, grow(32f, 38f), accent, width = (if (front) 405f else 523f) - x)
            label("Lv ${data.level(i)}", 515f, mid - 5f * tall, grow(32f, 37f), PALE, RIGHT, true, 102f)
            if (front) label("EN ${data.energy(i)}", 515f, mid + 36f * tall, grow(32f, 37f), BRASS, RIGHT, true, 102f)
            line(535f, y + 13f, 535f, y + h - 13f, if (front) STEEL else PINE)
            gauge(555f, mid, "HP", data.health(i), data.healthMax(i), if (data.health(i) == 0) RUST else GREEN)
            gauge(910f, mid, "TP", data.technique(i), data.techniqueMax(i), CYAN)
        }
    }

    private companion object {
        const val DARK = 0xff081721.toInt()
        const val WHITE = 0xfff7f8f4.toInt()
        const val PALE = 0xffc4cfde.toInt()
        const val STEEL = 0xff4d6c8e.toInt()
        const val PINE = 0xff4a7368.toInt()
        const val SKY = 0xffaacdf9.toInt()
        const val MINT = 0xffaae0cc.toInt()
        const val BRASS = 0xffffd982.toInt()
        const val RUST = 0xffff8f55.toInt()
        const val GREEN = 0xff95e493.toInt()
        const val CYAN = 0xff77dcff.toInt()
    }
}
