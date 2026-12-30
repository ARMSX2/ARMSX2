// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader

/** Ultraman Fighting Evolution Rebirth. Both life bars face the clock. */
internal class UltramanGauges : GameGauges() {
    override val bar = BarColours(NAVY, Pen.INK, GOLD)

    private fun Pictures.hasBars() =
        "life" in this && "red" in this && "blue" in this && "damage" in this && "flash" in this && "names" in this

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if (pictures.hasBars()) add(Item.Health)
        if ("clock" in pictures && "warning" in pictures && "urgent" in pictures) add(Item.Clock)
    }

    private val groundPaint = Paint().apply {
        shader = LinearGradient(320f, -80f, 960f, 880f, 0xff292d54.toInt(), NAVY, Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() {
        canvas.drawPaint(groundPaint)
        for (y in -400..1200 step 8) line(left, y.toFloat(), right, y.toFloat(), 0x0caaadb9, 2f)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = UltramanFrame(v)
        val upper = at(290f)
        val lower = at(510f)
        box(left, upper, right - left, lower - upper, 0x72050714, 0f)
        for (y in listOf(upper, lower)) {
            line(left, y, right, y, 0xff535884.toInt(), 4f)
            line(410f, y, 870f, y, 0xffbdc9f2.toInt(), 4f)
        }
        timer(panel.timeLeft, panel.timerSheet)
        for (side in 0..1) {
            name(v, side)
            val life = if (side == 0) panel.health else panel.foeHealth
            val y = at(if (side == 0) 98f else 497f)
            if (pictures.hasBars()) {
                canvas.save()
                if (side == 1) canvas.scale(-1f, 1f, 640f, 0f)
                gauge(v, side, life, y)
                canvas.restore()
            } else {
                plain(side, life, y)
            }
        }
    }

    private fun Pen.timer(seconds: Int, palette: Int) {
        val sheet = when (palette) {
            2 -> "warning"
            4 -> "urgent"
            else -> "clock"
        }
        if (sheet !in pictures) {
            val text = "${seconds / 60}:${(seconds % 60).toString().padStart(2, '0')}"
            label(text, 640f, at(455f), 158f * tall, if (seconds < 60) RED else Pen.INK, Pen.CENTER, true, 746f)
            return
        }
        val step = grow(153f, 181f)
        val glyphs = intArrayOf(seconds / 60, 10, seconds / 10 % 6, seconds % 10)
        for (i in glyphs.indices) {
            val u = 128 + glyphs[i] % 8 * 16
            val v = glyphs[i] / 8 * 32
            pictures.part(canvas, sheet, u, v + 5, u + 16, v + 27, 640f + (i - 2) * step, at(301f), step, 198f * tall)
        }
    }

    private fun Pen.name(v: GamePanelFrame, side: Int) {
        val panel = UltramanFrame(v)
        fun pieceWidth(i: Int) = if (side == 0) panel.leftWidth(i) else panel.rightWidth(i)
        val baseline = if (side == 0) 69f else 730f
        val width = (0..3).sumOf { pieceWidth(it) }
        if ("names" !in pictures || width == 0) {
            label(if (side == 0) "1P" else "2P", 640f, at(baseline + 27f), 82f * tall, Pen.INK, Pen.CENTER, true)
            return
        }
        val scale = minOf(8f * tall, 1140f / width)
        var x = 640f - width * scale / 2
        for (i in 0..3) {
            val u = if (side == 0) panel.leftX(i) else panel.rightX(i)
            val top = if (side == 0) panel.leftY(i) else panel.rightY(i)
            val w = pieceWidth(i)
            if (w == 0) break
            pictures.part(canvas, "names", u, top, u + w, top + 16, x, at(baseline - 58f), w * scale, 116f * tall)
            x += w * scale
        }
    }

    private fun Pen.gauge(v: GamePanelFrame, side: Int, life: Int, y: Float) {
        val panel = UltramanFrame(v)
        val phase = panel.phase.coerceIn(1, 4)
        val trail = panel.trail(side)
        val h = 180f * tall
        val scale = 5.6f
        val x = 640f - 104 * scale
        fun strip(sheet: String, left: Int, top: Int, right: Int, start: Int, colour: Int = 0) {
            pictures.part(canvas, sheet, left, top, right, top + 40, x + start * scale, y, (right - left) * scale, h, colour)
        }
        fun layer(sheet: String, amount: Int) {
            val width = amount.coerceIn(0, 512) * 154 / 512
            strip(sheet, 184 - width, phase * 40, 218, 168 - width)
        }

        strip(if (panel.flash(side)) "flash" else "life", 16, 200, 224, 0)
        // The bar wraps. Its red layer remains under the gold one, and the blue layer comes last.
        for (level in 0..2) {
            val base = level * 512
            if (trail > base && trail <= base + 512 && life < trail) layer("damage", trail - base)
            if (trail > base || life > base) {
                val sheet = when (level) {
                    0 -> "red"
                    1 -> "life"
                    else -> "blue"
                }
                layer(sheet, if (trail > base + 512) 512 else life - base)
            }
        }
        val wing = panel.wing(side).coerceIn(1, 3)
        val wingTop = (wing + 1) * 40
        strip("life", 224, wingTop, 256, 6)
        val blend = panel.blend(side)
        if (blend > 0) {
            val rgb = if (wing == 3) 0xffa52b else 0xf6f262
            strip("life", 224, wingTop, 256, 6, (blend * 2 shl 24) or rgb)
        }
        if (panel.glow(side)) strip("life", 224, wingTop, 256, 6, 0x80ffdfbf.toInt())
        strip("life", 16, 0, 224, 0)
    }

    private fun Pen.plain(side: Int, life: Int, y: Float) {
        val h = 88f * tall
        val top = y + 56f * tall
        box(64f, top, 1152f, h, 0xff575971.toInt(), 12f)
        box(70f, top + 6, 1140f, h - 12, NAVY, 8f)
        for (i in 0..2) {
            val w = (life - 512 * i).coerceIn(0, 512) * 1140f / 512
            if (w <= 0) break
            val colour = when (i) {
                0 -> RED
                1 -> GOLD
                else -> 0xff798def.toInt()
            }
            box(if (side == 0) 1210f - w else 70f, top + 6, w, h - 12, colour, 8f)
        }
    }

    private companion object {
        const val NAVY = 0xff090b1b.toInt()
        const val GOLD = 0xfff9b334.toInt()
        const val RED = 0xffd73d36.toInt()
    }
}
