// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import android.graphics.Path
import android.graphics.RadialGradient
import android.graphics.Shader
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.sin

/** The two halves of the dragon ring fill upwards. The coin count lasts as long as its animation. */
internal class KungFuPandaGauges : GameGauges() {
    override val bar = BarColours(LACQUER, PAPER, GOLD)
    override val ofScene: Int get() = GamePanelNative.DISC_PART shl 1
    override fun stays(name: String) = name != "face"

    override fun draws(pictures: Pictures) = if ("face" in pictures && "dragon" in pictures)
        setOf(Item.Health, Item.Energy, Item.Money) else setOf(Item.Money)

    private val ground = Paint().apply {
        shader = RadialGradient(640f, 368f, 800f, intArrayOf(0xff6b3926.toInt(), LACQUER, 0xff190d0b.toInt()), null, Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() {
        canvas.drawPaint(ground)
        for (x in -900..2180 step 86) {
            line(x - 750f, -350f, x + 750f, 1150f, 0x13ffcc70, 3f)
            line(x + 750f, -350f, x - 750f, 1150f, 0x13ffcc70, 3f)
        }
        for (x in floatArrayOf(20f, 1260f)) {
            line(x, top, x, bottom, 0xff791e17.toInt(), 29f)
            line(x - 15f, top, x - 15f, bottom, BRASS, 3f)
            line(x + 15f, top, x + 15f, bottom, BRASS, 3f)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = KungFuPandaFrame(v)
        val y = at(378f)
        val k = grow(4.25f, 5.55f)
        val radius = 66f * k
        for (edge in floatArrayOf(at(26f), at(774f))) {
            box(53f, edge - 2f, 1174f, 4f, BRASS, 0f)
            for (x in floatArrayOf(71f, 1209f)) disc(x, edge, 7f, GOLD)
        }

        ribbon(51f, y, "CHI", BLUE)
        ribbon(1229f, y, "HEALTH", RED)
        disc(640f, y + 5f, radius, 0x77000000)
        disc(640f, y, radius, BRASS)
        disc(640f, y, 61f * k, DARK)
        half(y, k, panel.energy, -1f, BLUE, 0xff625cce.toInt())
        half(y, k, panel.health, 1f, RED, 0xffef5651.toInt())
        disc(640f, y, 44f * k, GOLD)
        disc(640f, y, 42f * k, DARK)
        canvas.save()
        path.rewind()
        path.addCircle(640f, y, 42f * k, Path.Direction.CW)
        canvas.clipPath(path)
        if (!picture("face", 640f - 60f * k, y - 62f * k, 120f * k, 120f * k)) {
            val name = when (panel.scene) {
                0xf3aac72d.toInt() -> "PO"
                0xc2065931.toInt() -> "TIGRESS"
                else -> "CHI"
            }
            label(name, 640f, y + 6f * k, 18f * k, PAPER, Pen.CENTER, true, 70f * k)
        }
        canvas.restore()
        pictures.part(canvas, "dragon", 32, 50, 224, 204, 640f - 79f * k, y - 82f * k, 192f * k, 154f * k)

        if (panel.money >= 0) {
            val baseline = at(746f)
            val side = 78f * tall
            if (!picture("coin", 361f, baseline - side * .87f, side, side))
                label("COINS", 385f, baseline - 8f, 39f * tall, GOLD, Pen.CENTER, true, 148f)
            label(panel.money.toString(), 888f, baseline, 90f * tall, PAPER, Pen.RIGHT, true, 398f)
        }
    }

    private fun Pen.ribbon(edge: Float, y: Float, text: String, color: Int) {
        val sign = if (edge < 640f) 1f else -1f
        val half = 42f * tall
        val x = edge + 111f * sign
        box(minOf(edge, 640f), y - half, kotlin.math.abs(640f - edge), 2 * half, BRASS, 0f)
        box(minOf(edge, 640f), y - half + 5f, kotlin.math.abs(640f - edge), 2 * half - 10f, color, 0f)
        label(text, x, y + 16f * tall, 46f * tall, PAPER, Pen.CENTER, true, 194f)
    }

    private fun Pen.half(y: Float, k: Float, amount: Int, side: Float, base: Int, shine: Int) {
        if (amount <= 0) return
        path.rewind()
        for (i in 0..amount.coerceAtMost(100)) {
            val angle = i * PI / 100
            val x = 640f + side * 51.5f * k * sin(angle).toFloat()
            val down = y + 51.5f * k * cos(angle).toFloat()
            if (i == 0) path.moveTo(x, down) else path.lineTo(x, down)
        }
        stroke(base, 16f * k)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
        stroke(shine, 7f * k)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    private companion object {
        const val LACQUER = 0xff461914.toInt()
        const val DARK = 0xff21120e.toInt()
        const val PAPER = 0xfffff3d4.toInt()
        const val GOLD = 0xffffd378.toInt()
        const val BRASS = 0xffb28238.toInt()
        const val BLUE = 0xff191682.toInt()
        const val RED = 0xff971617.toInt()
    }
}
