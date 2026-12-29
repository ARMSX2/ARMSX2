// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader

/** Left fighter above the right. A square and one full bar both stand for a thousand life. */
internal class BudokaiGauges : GameGauges() {
    override val bar = BarColours(NIGHT, Pen.INK, GOLD)

    override fun draws(pictures: Pictures): Set<Item> =
        if ("left" in pictures && "right" in pictures && "status" in pictures && "frame" in pictures &&
            "silver" in pictures && "gold" in pictures
        ) setOf(Item.Health, Item.Energy) else emptySet()

    private val blue = Paint().apply {
        shader = LinearGradient(80f, 0f, 1050f, 830f, 0xff203298.toInt(), NIGHT, Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() {
        canvas.drawPaint(blue)
        for (x in -1500..2150 step 180) {
            line(x + 840f, top, x.toFloat(), bottom, 0x0925baff, 82f)
            line(x + 890f, top, x + 50f, bottom, 0x10166aff, 8f)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        for (side in 0..1) {
            val right = side == 1
            val points = Field.Points.ordinal + side
            val health = v[if (right) Field.FoeHealth else Field.Health]
            val full = v[if (right) Field.FoeCapacity else Field.Capacity]
            val ki = v.values[points + 2]
            val start = side * 400f
            fun y(place: Float) = at(start + place)
            fun x(place: Float) = if (right) 1280f - place else place

            canvas.save()
            if (right) canvas.scale(-1f, 1f, 640f, 400f)
            if (!picture("frame", 14f, y(20f), 1252f, 362f * tall)) {
                box(26f, y(28f), 1228f, 344f * tall, 0xff1937b5.toInt(), 58f)
            }
            val width = grow(350f, 406f)
            val portrait = picture(
                if (right) "right" else "left", 1050f - width / 2, y(155f) - width * 0.3125f, width, width * 0.625f,
            )
            val status = v.values[points + 6]
            if (status ushr 24 != 0) picture("status", 985f, y(274f), 130f, 97.5f, status)
            healthBar(health, full, v.values[points], start)
            when (v.values[points + 8]) {
                3 -> picture("silver", 0f, y(99f), 108f, 126f)
                5 -> picture("gold", 0f, y(83f), 108f, 162f)
            }
            for (i in 0 until 7) {
                val high = i < v.values[points + 4]
                val base = 112f + 56f * i
                val h = (if (high) 124f else 82f) * tall
                val tilt = if (high) 36f else 24f
                val bottom = y(351f)
                charge(base, bottom, 48f, h, tilt, WELL)
                val fill = (ki / 1000f - i).coerceIn(0f, 1f)
                val colour = if (fill >= 1) GOLD else if (i == 0) RED else ORANGE
                charge(base + 5, bottom - 5, 41f, (h - 10) * fill, tilt * fill, colour)
            }
            canvas.restore()

            if (!portrait) label(if (right) "2P" else "1P", x(1050f), y(194f), 112f, Pen.INK, Pen.CENTER, true)
            label("HP", x(471f), y(109f), 50f, Pen.INK, Pen.CENTER, true)
            amount(health, if (right) 747f else 827f, y(88f), 72f)
            label("KI", x(585f), y(322f), 50f, GOLD, Pen.CENTER, true)
            amount(ki, if (right) 655f else 865f, y(300f), 60f)
        }
    }

    private fun Pen.amount(value: Int, edge: Float, centre: Float, cell: Float) {
        val s = value.toString()
        val h = grow(cell * 1.19f, cell * 1.42f)
        if (!pictures.text(canvas, DIGITS, s, edge - cell * s.length, centre - h / 2, cell, h, 0)) {
            label(s, edge, centre + h * 0.34f, h, Pen.INK, Pen.RIGHT, true, 4 * cell)
        }
    }

    private fun Pen.healthBar(health: Int, full: Int, damage: Int, start: Float) {
        val level = ((health + 999) / 1000).coerceIn(0, 7)
        val squares = if (level == 0) 0 else ((full + 999) / 1000).coerceIn(0, 7)
        for (i in 0 until squares) {
            val x = 109f + i * 44f
            val y = at(start + 67f)
            box(x, y, 36f, 36f, WELL, 3f)
            if (i < level && !picture("life", x - 6, y - 6, 48f, 48f)) {
                box(x + 4, y + 4, 28f, 28f, LIME, 2f)
            }
        }
        fun y(place: Float) = at(start + place)
        fun bar(units: Int, colour: Int) {
            if (units > 0) box(98f, y(141f), units.coerceAtMost(1000) * 0.724f, 65f * tall, colour, 0f)
        }
        box(90f, y(133f), 740f, 81f * tall, WELL, 6f)
        if (level == 0) return
        val amount = health - (level - 1) * 1000
        bar(1000, BACK[level - 1])
        if (damage > 0) bar(amount + damage, RED)
        bar(amount, LIFE[level - 1])
        // A hit that crossed a colour boundary also leaves a red strip at the start of the bar.
        bar(health % 1000 + damage - 1000, RED)
        box(98f, y(141f), 724f, 13f * tall, 0x44ffffff, 0f)
        box(98f, y(191f), 724f, 15f * tall, 0x44000030, 0f)
    }

    private fun Pen.charge(x: Float, bottom: Float, width: Float, h: Float, tilt: Float, colour: Int) {
        if (h <= 0) return
        fill(colour)
        path.rewind()
        path.moveTo(x, bottom)
        path.lineTo(x + tilt, bottom - h)
        path.lineTo(x + tilt + width, bottom - h)
        path.lineTo(x + width, bottom)
        path.close()
        canvas.drawPath(path, paint)
    }

    private companion object {
        val DIGITS = Sheet("digits", "0123456789", 5, 24, 24)
        const val NIGHT = 0xff0b0b2d.toInt()
        const val WELL = 0xff070f29.toInt()
        const val GOLD = 0xffffeb00.toInt()
        const val ORANGE = 0xfff58b02.toInt()
        const val RED = 0xffd40a11.toInt()
        const val LIME = 0xff79ea00.toInt()
        val LIFE = intArrayOf(
            ORANGE, GOLD, 0xff09df30.toInt(), 0xff00bceb.toInt(), 0xff71ddff.toInt(), 0xffbcf6ff.toInt(), Pen.INK,
        )
        val BACK = intArrayOf(
            WELL, 0xff965913.toInt(), 0xff816707.toInt(), 0xff436522.toInt(), 0xff105587.toInt(),
            0xff087587.toInt(), 0xff628b99.toInt(),
        )
    }
}
