// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import java.util.Locale
import kotlin.math.cos
import kotlin.math.sin

/** The school clock, cash, health including bonuses, and trouble. The radar stays with the game. */
internal class BullyGauges : GameGauges() {
    override val bar = BarColours(BLUE, PAPER, GOLD)
    override fun draws(pictures: Pictures) = setOf(Item.Clock)

    override fun Pen.ground() {
        canvas.drawColor(BLUE)
        for (k in -9..9) {
            val x = 149f * k
            line(x - top, top, x - bottom, bottom, STRIPE, 38f)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = BullyFrame(v)
        val hour = panel.hour
        val minute = panel.minute
        val x = 322f
        val y = at(333f)
        val r = grow(267f, 286f)
        disc(x, y + 10, r + 17, DARK)
        disc(x, y, r + 14, GOLD)
        disc(x, y, r + 5, DARK)
        disc(x, y, r, PAPER)
        if (!pictures.part(canvas, "HUD_clock", 22, 22, 106, 106, x - r, y - r, r * 2, r * 2)) {
            for (k in 1..12) {
                val a = Math.toRadians(30.0 * k)
                label(k.toString(), x + r * 0.8f * sin(a).toFloat(), y - r * 0.8f * cos(a).toFloat() + 19,
                    54f, DARK, Pen.CENTER, true)
            }
        }
        pictures.part(canvas, "HUD_circleoutline", 21, 21, 107, 107, x - r, y - r, r * 2, r * 2)
        rotated(hour * 30f + minute / 2f, x, y) {
            line(x, y + 32, x, y - r * 0.53f, DARK, 20f)
        }
        rotated(minute * 6f, x, y) {
            line(x, y + 41, x, y - r * 0.74f, DARK, 11f)
        }
        disc(x, y, 21f, DARK)
        disc(x, y, 10f, GOLD)
        val time = String.format(Locale.US, "%d:%02d %s", (hour + 11) % 12 + 1, minute, if (hour < 12) "AM" else "PM")
        label(time, x, at(728f), grow(91f, 114f), PAPER, Pen.CENTER, true, 538f)

        val cents = panel.money
        val cash = String.format(Locale.US, "$%,d.%02d", cents / 100, cents % 100)
        plaque(43f, "CASH", "coin_penny")
        label(cash, 939f, at(223f), 87f * tall, BLUE, Pen.CENTER, true, 516f)
        val hp = panel.health
        val max = panel.capacity
        plaque(296f, "HEALTH", "Icon_Health")
        label("$hp / $max", 1190f, at(432f), 75f * tall, BLUE, Pen.RIGHT, true, 510f)
        meter(460f, hp * 1000 / max, GREEN)
        plaque(549f, "TROUBLE", "Icon_Punish")
        label("${(panel.heat + 5) / 10}%", 1190f, at(685f), 75f * tall, BLUE, Pen.RIGHT, true, 510f)
        meter(713f, panel.heat, RED)
    }

    private fun Pen.plaque(y: Float, title: String, icon: String) {
        box(626f, at(y) + 8, 623f, 211f * tall, DARK)
        box(626f, at(y), 623f, 211f * tall, GOLD)
        box(634f, at(y) + 8, 607f, 211f * tall - 16, PAPER, 17f)
        box(649f, at(y + 16), 577f, 53f * tall, BLUE, 10f)
        val side = 58f * tall
        picture(icon, 663f, at(y + 13), side, side)
        label(title, 939f, at(y + 59), 45f * tall, GOLD, Pen.CENTER, true)
    }

    private fun Pen.meter(y: Float, part: Int, colour: Int) {
        box(677f, at(y - 6), 522f, 32f * tall, DARK, 6f)
        val w = 508f * part.coerceIn(0, 1000) / 1000
        if (w > 0) box(684f, at(y), w, 20f * tall, colour, 3f)
        if (part > 1000) box(684f, at(y), 508f * (part - 1000) / 1000, 20f * tall, GOLD, 3f)
    }

    private companion object {
        const val BLUE = 0xff122c48.toInt()
        const val STRIPE = 0xff173552.toInt()
        const val PAPER = 0xffffefd0.toInt()
        const val GOLD = 0xffedb84f.toInt()
        const val DARK = 0xff101720.toInt()
        const val GREEN = 0xff47ba5e.toInt()
        const val RED = 0xffdc4926.toInt()
    }
}
