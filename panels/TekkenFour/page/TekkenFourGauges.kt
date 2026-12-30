// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader

/** Tekken 4. Both life bars drain towards the centre, with the first win nearest the clock. */
internal class TekkenFourGauges : GameGauges() {
    override val bar = BarColours(NIGHT, Pen.INK, CYAN)

    override fun draws(pictures: Pictures) = buildSet {
        if ("clock" in pictures && "names" in pictures && "life" in pictures && "damage" in pictures) {
            add(Item.Clock)
            add(Item.Health)
        }
        if ("open" in pictures && "won" in pictures) add(Item.Score)
    }

    private val steel = Paint().apply {
        shader = LinearGradient(0f, -100f, 0f, 900f, 0xff214160.toInt(), NIGHT, Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() {
        canvas.drawPaint(steel)
        for (x in -800..2200 step 96) {
            line(x + 280f, top, x - 280f, bottom, 0x09050d16, 52f)
            line(x + 306f, top, x - 254f, bottom, 0x0aa2e8ff, 2f)
        }
    }

    private fun GamePanelFrame.value(i: Int) = values[Field.Points.ordinal + i]

    override fun Pen.draw(v: GamePanelFrame) {
        box(0f, at(0f), 1280f, 212f * tall, 0x83050c18.toInt(), 0f)
        line(0f, at(212f), 1280f, at(212f), STEEL, 4f)
        line(640f, at(258f), 640f, at(764f), 0x6076a2c6, 3f)
        timer(v[Field.TimeLeft])
        for (side in 0..1) {
            val x = 320f + side * 640f
            val index = 1 + side * 3
            val row = 20 * v.value(index)
            val life = v.value(index + 1)
            rounds(side, v.value(0), v.value(index + 2))

            val w = grow(490f, 568f)
            if (!pictures.part(canvas, "names", 0, row, 124, row + 18, x - w / 2, at(270f), w, 80f * tall)) {
                val name = v.text(index + 6, 3).ifEmpty { if (side == 0) "1P" else "2P" }
                label(name, x, at(342f), 96f * tall, Pen.INK, Pen.CENTER, true, 552f)
            }
            lifeBar(v, x, side, life)
            val percent = life / 10
            label("$percent%", x, at(755f), 208f * tall, if (life == 0) RED else Pen.INK, Pen.CENTER, true, 556f)
        }
    }

    private fun Pen.timer(seconds: Int) {
        val half = grow(212f, 246f)
        path.rewind()
        path.moveTo(640f - half, at(54f))
        path.lineTo(674f - half, at(18f))
        path.lineTo(606f + half, at(18f))
        path.lineTo(640f + half, at(54f))
        path.lineTo(552f + half, at(232f))
        path.lineTo(728f - half, at(232f))
        path.close()
        fill(NIGHT)
        canvas.drawPath(path, paint)
        stroke(STEEL, 11f)
        canvas.drawPath(path, paint)
        stroke(ICE, 3f)
        canvas.drawPath(path, paint)

        val h = grow(138f, 167f)
        val y = at(116f)
        if ("clock" !in pictures) {
            val text = if (seconds < 0) "∞" else seconds.toString().padStart(2, '0')
            label(text, 640f, y + h * .44f, h * 1.23f, Pen.INK, Pen.CENTER, true, h * 2)
        } else {
            val w = h * 30 / 32
            val first = if (seconds < 0) 10 else seconds / 10
            val second = if (seconds < 0) 11 else seconds % 10
            pictures.cell(canvas, "clock", first, 12, 30, 32, 640f - w, y - h / 2, w, h)
            pictures.cell(canvas, "clock", second, 12, 30, 32, 640f, y - h / 2, w, h)
        }
    }

    private fun Pen.rounds(side: Int, count: Int, won: Int) {
        val centre = if (side == 0) 198f else 1082f
        val step = minOf(grow(126f, 148f), 352f / count)
        val w = step * .86f
        val h = w * .69f
        for (i in 0 until count) {
            val x = centre + (i - (count - 1) / 2f) * if (side == 0) -step else step
            val y = at(109f - 4 * i)
            val lit = i < won
            if (!pictures.part(canvas, if (lit) "won" else "open", 0, 1, 19, 13, x - w / 2, y - h / 2, w, h)) {
                box(x - w / 2, y - h / 2, w, h, if (lit) GOLD else STEEL, 7f)
                box(x - w / 2 + 4, y - h / 2 + 4, w - 8, h - 8, if (lit) ORANGE else NIGHT, 4f)
            }
        }
    }

    private fun Pen.lifeBar(v: GamePanelFrame, x: Float, side: Int, life: Int) {
        canvas.save()
        canvas.translate(x - 270f, at(401f))
        if (side == 1) canvas.scale(-1f, 1f, 270f, 0f)
        val h = 126f * tall
        path.rewind()
        path.moveTo(0f, 0f)
        path.lineTo(518f, 0f)
        path.lineTo(540f, h * .68f)
        path.lineTo(518f, h)
        path.lineTo(18f, h * .64f)
        path.close()
        stroke(STEEL, 27f)
        canvas.drawPath(path, paint)
        stroke(ICE, 14f)
        canvas.drawPath(path, paint)
        fill(NIGHT)
        canvas.drawPath(path, paint)
        canvas.clipPath(path)
        for (i in 0 until v.value(13).coerceIn(0, 128)) {
            val hit = GamePanelFrame.POINT_COUNT + 3 * i
            if (v.value(hit) != side) continue
            val alpha = v.value(hit + 2)
            strip("damage", v.value(hit + 1), h, if (alpha == 255) 0 else (alpha shl 24) or 0xd3f3ff)
        }
        if (life > 0) strip("life", life, h, 0)
        canvas.restore()
    }

    private fun Pen.strip(texture: String, amount: Int, h: Float, tint: Int) {
        val edge = (1000 - amount) * 512f / 1000
        path.rewind()
        path.moveTo(edge, 0f)
        path.lineTo(542f, 0f)
        path.lineTo(542f, h)
        path.lineTo(edge + 28f, h)
        path.close()
        canvas.save()
        canvas.clipPath(path)
        if (!pictures.part(canvas, texture, 0, 0, 251, 21, 0f, 0f, 540f, h, tint)) {
            fill(if (texture == "life") RED else if (tint == 0) ICE else tint)
            canvas.drawPath(path, paint)
            if (texture == "life") line(0f, h * .2f, 540f, h * .37f, 0x62ffb41a, h * .3f)
        }
        canvas.restore()
    }

    private companion object {
        const val NIGHT = 0xff0c192e.toInt()
        const val STEEL = 0xff76a2c6.toInt()
        const val ICE = 0xffd3f3ff.toInt()
        const val CYAN = 0xff48fff5.toInt()
        const val GOLD = 0xffffda44.toInt()
        const val ORANGE = 0xffff9d00.toInt()
        const val RED = 0xffef3948.toInt()
    }
}
