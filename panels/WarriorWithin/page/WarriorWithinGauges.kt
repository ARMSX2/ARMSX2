// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Typeface
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.cos
import kotlin.math.sin

/** The Prince's life ring, sand tanks and time arc. */
internal class WarriorWithinGauges : GameGauges() {
    override val bar = BarColours(DARK, IVORY, AMBER)
    private val serif = Typeface.create("serif", Typeface.BOLD)

    override fun draws(pictures: Pictures) = setOf(Item.Health, Item.Magic, Item.Clock)

    override fun Pen.ground() {
        canvas.drawColor(DARK)
        box(0f, top, 802f, bottom - top, 0xff1d120e.toInt(), 0f)
        line(802f, top, 802f, bottom, BRONZE, 3f)
        line(811f, top, 811f, bottom, 0xff553421.toInt())
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = WarriorWithinFrame(v)
        val life = panel.health
        val full = panel.capacity.coerceAtLeast(1)
        val sand = panel.magic
        val tanks = panel.magicCap
        val time = panel.timeLeft
        val active = panel.shown != 0
        val blue = if (life * 4 <= full) RED else BLUE
        val white = if (active) GREEN else IVORY

        val r = grow(337f, 371f)
        val x = 401f
        val y = 400f
        disc(x, y, r + 19f, 0xff442b1c.toInt())
        disc(x, y, r + 15f, DARK)
        disc(x, y, r + 7f, BRONZE)
        disc(x, y, r + 3f, DARK)
        // These pictures are stored bottom up. The tanks run clockwise from twelve o'clock.
        canvas.save()
        canvas.scale(1f, -1f, x, y)
        picture("dial", x - r, y - r, 2 * r, 2 * r)
        canvas.restore()
        ring(x, y, r * .96f, life.toFloat() / full, blue)
        for (i in 0 until 6) {
            val angle = i * Math.PI / 3
            val cx = x + r * .63f * sin(angle).toFloat()
            val cy = y - r * .63f * cos(angle).toFloat()
            val size = r * .125f
            disc(cx, cy, size, if (i < tanks) BRONZE else 0xff3b2519.toInt())
            disc(cx, cy, size - 4f, if (i < tanks) 0xff382215.toInt() else DARK)
            if (i < sand && !picture("sand", cx - size, cy - size, size * 2, size * 2)) {
                disc(cx, cy, size * .84f, AMBER)
                disc(cx, cy, size * .6f, IVORY)
            }
        }
        val half = r * .38f
        canvas.save()
        canvas.clipRect(x - half, y - half, x - half + 2 * half * time / 1000f, y)
        canvas.scale(1f, -1f, x, y - half * .5f)
        if (!picture(if (active) "power" else "time", x - half, y - half, 2 * half, half)) {
            path.rewind()
            path.moveTo(x - half, y - half)
            path.quadTo(x, y + half * .65f, x + half, y - half)
            stroke(white, r * .042f)
            canvas.drawPath(path, paint)
        }
        canvas.restore()

        reading(0f, "LIFE", life, full, blue)
        reading(245f, "SAND", sand, tanks, AMBER)
        reading(490f, "TIME", (time + 5) / 10, -1, white)
        divider(at(765f))
    }

    private fun Pen.ring(x: Float, y: Float, r: Float, fraction: Float, color: Int) {
        if (fraction <= 0) return
        canvas.save()
        path.rewind()
        path.moveTo(x, y)
        for (i in 0..64) {
            val angle = i * fraction * Math.PI / 32
            path.lineTo(x - 1.1f * r * sin(angle).toFloat(), y + 1.1f * r * cos(angle).toFloat())
        }
        path.close()
        canvas.clipPath(path)
        canvas.scale(1f, -1f, x, y)
        if (!picture("life", x - r, y - r, 2 * r, 2 * r, if (color == RED) RED else 0)) {
            path.rewind()
            path.addCircle(x, y, r * .95f, android.graphics.Path.Direction.CW)
            stroke(color, r * .06f)
            canvas.drawPath(path, paint)
        }
        canvas.restore()
    }

    private fun Pen.divider(y: Float) {
        line(850f, y, 1238f, y, BRONZE, 3f)
        disc(1044f, y, 7f, AMBER)
    }

    private fun Pen.reading(start: Float, title: String, amount: Int, limit: Int, ink: Int) {
        divider(at(start + 30f))
        label(title, 1044f, at(start + 101f), 43f * tall, IVORY, CENTER, width = 380f, face = serif)
        val y = at(start + 223f)
        if (limit < 0) {
            label("${amount}%", 1044f, y, 120f * tall, ink, CENTER, true, width = 368f)
        } else if (limit == 0) {
            label("—", 1044f, y, 120f * tall, BRONZE, CENTER)
        } else {
            label(amount.toString(), 1078f, y, 120f * tall, ink, RIGHT, true, width = 228f)
            label("/ $limit", 1095f, y, 54f * tall, IVORY, width = 142f)
        }
    }

    private companion object {
        const val DARK = 0xff120c0a.toInt()
        const val BRONZE = 0xffa66d42.toInt()
        const val IVORY = 0xffffefd5.toInt()
        const val AMBER = 0xffffc45f.toInt()
        const val BLUE = 0xff81cafd.toInt()
        const val GREEN = 0xffd6ee80.toInt()
        const val RED = 0xffff7256.toInt()
    }
}
