// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT

/** The field party, divided into attackers and reserves as in the status menu. */
internal class Xenosaga3Gauges : GameGauges() {
    override val bar = BarColours(NIGHT, LILAC, CYAN)

    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
        for (i in -2..5) {
            val x = i * 420f
            line(x - top * .72f, top, x - bottom * .72f, bottom, 0xff12172c.toInt(), 38f)
            line(x + 33 - top * .72f, top, x + 33 - bottom * .72f, bottom, 0xff273049.toInt(), 3f)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val data = Xenosaga3Frame(v)
        val members = data.members.coerceIn(1, Xenosaga3Frame.PARTY)
        val groups = if (members > Xenosaga3Frame.ATTACKERS) 2 else 1
        val heading = 56f * tall
        val step = (at(788f) - at(12f) - heading * groups) / members
        var y = at(12f)
        for (i in 0 until members) {
            val front = i < Xenosaga3Frame.ATTACKERS
            val accent = if (front) RED else BLUE
            if (i == 0 || i == Xenosaga3Frame.ATTACKERS) {
                section(if (front) "ATTACKER" else "RESERVE", y, heading, accent)
                y += heading
            }
            val h = step - 7f
            box(26f, y, 1228f, h, WINDOW, 0f)
            box(26f, y, 8f, h, accent, 0f)
            box(34f, y, 1220f, 2f, RIM, 0f)
            val name = buildString {
                for (j in 0 until Xenosaga3Frame.LETTERS) {
                    val c = data.letter(i, j)
                    if (c == 0) break
                    append(c.toChar())
                }
            }
            if (members == 1) {
                solo(data, name, y, h)
            } else {
                val center = y + h / 2
                val size = (h * .49f).coerceIn(36f, 62f)
                val left = if (portrait(data.portrait(i), 36f, center, minOf(102f, h * .9f), i == data.leader)) 151f else {
                    badge(77f, center, 42f, i == data.leader)
                    116f
                }
                label(name, left, center + size * .32f, size, LILAC, bold = true, width = 332f - left)
                rank(data, i, 356f, center, 122f, size * .77f)
                meter("HP", data.health(i), data.maxHealth(i), 524f, center, 364f, size)
                meter("EP", data.ether(i), data.maxEther(i), 930f, center, 298f, size)
            }
            y += step
        }
    }

    private fun Pen.section(title: String, y: Float, h: Float, color: Int) {
        box(26f, y + h * .18f, 238f, h * .66f, color, 0f)
        box(26f, y + h * .18f, 238f, 3f, WHITE, 0f)
        label(title, 145f, y + h * .72f, 33f * tall, WHITE, CENTER, bold = true, width = 214f)
        for (i in 0..3) box(271f + i * 12, y + h * .18f, 6f, h * .66f, color, 0f)
        box(324f, y + h / 2, 930f, 3f, color, 0f)
    }

    private fun Pen.solo(data: Xenosaga3Frame, name: String, y: Float, h: Float) {
        val center = y + h * .16f
        val left = if (portrait(data.portrait(0), 70f, center, minOf(180f, h * .225f), true)) 277f else {
            badge(121f, center, 78f, true)
            198f
        }
        label(name, left, center + 32f, 96f, LILAC, bold = true, width = 838f - left)
        rank(data, 0, 893f, center, 287f, 76f)
        box(84f, y + h * .31f, 1096f, 3f, RIM, 0f)
        meter("HP", data.health(0), data.maxHealth(0), 84f, y + h * .48f, 1096f, grow(128f, 154f))
        meter("EP", data.ether(0), data.maxEther(0), 84f, y + h * .81f, 1096f, grow(128f, 154f))
    }

    private fun Pen.portrait(number: Int, x: Float, center: Float, width: Float, leader: Boolean): Boolean {
        if (number !in 1..Xenosaga3Frame.PARTY) return false
        val slot = number - 1
        val left = slot % 4 * 32
        val h = width / .9f
        if (!pictures.part(canvas, "faces${slot / 2}", left, 8, left + 32, 56, x, center - h / 2, width, h)) return false
        if (leader) {
            val size = (width * .4f).coerceIn(32f, 58f)
            badge(x + size / 2, center + (h - size) / 2, size, true)
        }
        return true
    }

    private fun Pen.badge(x: Float, y: Float, size: Float, leader: Boolean) {
        if (leader) {
            box(x - size / 2, y - size / 2, size, size, LILAC, 4f)
            box(x - size / 2 + 3, y - size / 2 + 3, size - 6, size - 6, 0xff40629b.toInt(), 2f)
            label("L", x, y + size * .29f, size * .82f, WHITE, CENTER, bold = true)
        } else {
            val dot = size * .22f
            for (sign in listOf(-1, 1)) {
                box(x + sign * dot * 1.5f - dot / 2, y - dot / 2, dot, dot, LILAC, 0f)
                box(x - dot / 2, y + sign * dot * 1.5f - dot / 2, dot, dot, BLUE, 0f)
            }
        }
    }

    private fun Pen.rank(data: Xenosaga3Frame, i: Int, x: Float, y: Float, w: Float, size: Float) {
        val text = size.coerceAtLeast(32f)
        label("LV", x, y + text * .18f, (text * .72f).coerceAtLeast(26f), CYAN, bold = true, width = w * .4f)
        label("${data.level(i)}", x + w, y + text * .18f, text, LILAC, RIGHT, bold = true, width = w * .55f)
        gauge(x, y + text * .4f, w, text * .22f, data.progress(i) / 1000f, CYAN)
    }

    internal fun healthColor(value: Int, maximum: Int) = when {
        value == 0 -> RED
        value * 4 <= maximum -> 0xffffdd54.toInt()
        else -> WHITE
    }

    private fun Pen.meter(kind: String, value: Int, maximum: Int, x: Float, y: Float, w: Float, size: Float) {
        if (maximum <= 0) return
        val fraction = value.toFloat() / maximum
        val color = if (kind == "HP") healthColor(value, maximum) else WHITE
        val baseline = y + size * .16f
        label(kind, x, baseline, (size * .68f).coerceAtLeast(26f), CYAN, bold = true, width = w * .19f)
        label("$value", x + w * .63f, baseline, size, color, RIGHT, bold = true, width = w * .42f)
        label("/ $maximum", x + w, baseline, (size * .63f).coerceAtLeast(32f), LILAC, RIGHT, width = w * .35f)
        gauge(x, y + size * .34f, w, size * .2f, fraction, if (color == WHITE) CYAN else color)
    }

    private fun Pen.gauge(x: Float, y: Float, w: Float, h: Float, fraction: Float, color: Int) {
        box(x - 2f, y - 2f, w + 4f, h + 4f, RIM, h)
        box(x, y, w, h, NIGHT, h)
        if (fraction > 0) {
            val filled = w * fraction.coerceAtMost(1f)
            box(x, y, filled, h, color, h)
            box(x, y, filled, h * .35f, 0x68ffffff, h)
        }
    }

    private companion object {
        const val NIGHT = 0xff050610.toInt()
        const val WINDOW = 0xf21a1c2a.toInt()
        const val RIM = 0xff3e4763.toInt()
        const val WHITE = 0xfff4f6ff.toInt()
        const val LILAC = 0xffbec6ff.toInt()
        const val CYAN = 0xff5dd4dc.toInt()
        const val RED = 0xffc0384d.toInt()
        const val BLUE = 0xff5863bf.toInt()
    }
}
