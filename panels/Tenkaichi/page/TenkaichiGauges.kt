// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader

/** Both fighters, with the left fighter above the right. One green bar is ten thousand life. */
internal class TenkaichiGauges : GameGauges() {
    override val bar = BarColours(NIGHT, Pen.INK, GOLD)

    override fun draws(pictures: Pictures) =
        if ("left" in pictures && "right" in pictures) setOf(Item.Health, Item.Energy, Item.Magic) else emptySet()

    private val sky = Paint().apply {
        shader = LinearGradient(190f, 0f, 1010f, 880f, 0xff103e64.toInt(), NIGHT, Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() {
        canvas.drawPaint(sky)
        for (x in -840..2020 step 92) {
            fill(0x0921ddff)
            path.rewind()
            path.moveTo(x + 720f, -400f)
            path.lineTo(x - 300f, 1200f)
            path.lineTo(x - 258f, 1200f)
            path.close()
            canvas.drawPath(path, paint)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        for (side in 0..1) {
            val start = side * 400f
            val rightSide = side == 1
            val health = v[if (rightSide) Field.FoeHealth else Field.Health]
            val points = Field.Points.ordinal + side
            val trail = v.values[points]
            val ki = v.values[points + 2]
            val stock = v.values[points + 4]
            fun x(place: Float) = if (rightSide) 1280f - place else place
            fun y(place: Float) = at(start + place)
            fun slot(place: Float, down: Float, width: Float, height: Float, colour: Int, fraction: Float = 1f) {
                val end = width * fraction.coerceIn(0f, 1f)
                if (end > 0f) slant(x(place), y(down), x(place + end), height * tall, if (rightSide) -26f else 26f, colour)
            }

            val radius = grow(111f, 132f)
            val face = x(173f)
            disc(face, y(154f), radius + 10, EDGE)
            disc(face, y(154f), radius + 5, NIGHT)
            canvas.save()
            if (rightSide) canvas.scale(-1f, 1f, face, y(154f))
            val portrait = pictures.part(
                canvas, if (rightSide) "right" else "left", 0, 0, 52, 43,
                face - radius, y(154f) - radius * 0.83f, 2 * radius, 1.66f * radius,
            )
            canvas.restore()
            if (!portrait) {
                label(if (rightSide) "2P" else "1P", face, y(182f), 80f, Pen.INK, Pen.CENTER, bold = true)
            }

            val lives = (health - 1).coerceAtLeast(0) / 10000
            for (i in 0 until 9) {
                val p = 349f + i * 48f
                slot(p, 54f, 39f, 40f, EDGE)
                slot(p + 4f, 58f, 31f, 32f, if (i >= lives) WELL else if (i < 5) GREEN else BLUE)
            }
            label("HP", x(861f), y(91f), 44f, Pen.INK, Pen.CENTER, bold = true)
            label(health.toString(), if (rightSide) 378f else 1238f, y(95f), grow(86f, 98f), Pen.INK, Pen.RIGHT, true, 322f)

            val base = lives * 10000
            slot(316f, 114f, 910f, 93f, EDGE)
            slot(322f, 120f, 898f, 81f, WELL)
            slot(327f, 125f, 888f, 71f, RED, (trail - base) / 10000f)
            val life = (health - base) / 10000f
            slot(327f, 125f, 888f, 71f, if (lives >= 5) BLUE else GREEN, life)
            slant(x(348f), y(125f), x(348f + 888f * life), 14f * tall, x(5f) - x(0f), 0x70ffffff)

            label("KI", x(321f), y(294f), 50f, GOLD, Pen.CENTER, bold = true)
            for (i in 0..4) {
                val p = 375f + i * 157f
                slot(p, 234f, 145f, 81f, EDGE)
                slot(p + 4, 238f, 137f, 73f, WELL)
                val charge = ki / 20000f - i
                slot(p + 9, 243f, 127f, 63f, ORANGE, charge)
                slant(x(p + 22), y(243f), x(p + 22 + 127 * charge.coerceIn(0f, 1f)), 31f * tall, x(13f) - x(0f), GOLD)
            }

            disc(x(105f), y(305f), 66f * tall, EDGE)
            disc(x(105f), y(305f), 60f * tall, WELL)
            label((stock / 100000).toString(), x(105f), y(336f), 88f * tall, GOLD, Pen.CENTER, bold = true)
            label("BLAST", x(263f), y(374f), 38f, Pen.INK, Pen.CENTER, true, 140f)
            slot(358f, 342f, 439f, 35f, EDGE)
            slot(363f, 347f, 429f, 25f, WELL)
            slot(363f, 347f, 429f, 25f, BLUE, stock % 100000 / 100000f)
        }
    }

    /** Mirrored edges so that the two gauges drain towards their respective portraits. */
    private fun Pen.slant(x: Float, y: Float, end: Float, h: Float, tilt: Float, colour: Int) {
        fill(colour)
        path.rewind()
        path.moveTo(x + tilt, y)
        path.lineTo(end + tilt, y)
        path.lineTo(end, y + h)
        path.lineTo(x, y + h)
        path.close()
        canvas.drawPath(path, paint)
    }

    private companion object {
        const val NIGHT = 0xff070e24.toInt()
        const val EDGE = 0xff90afba.toInt()
        const val WELL = 0xff142431.toInt()
        const val BLUE = 0xff4bdfff.toInt()
        const val GREEN = 0xff47ef54.toInt()
        const val RED = 0xffe13224.toInt()
        const val GOLD = 0xffffed69.toInt()
        const val ORANGE = 0xffffa32a.toInt()
    }
}
