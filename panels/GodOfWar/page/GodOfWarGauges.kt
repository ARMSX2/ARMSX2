// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import android.graphics.RadialGradient
import android.graphics.Shader
import android.graphics.Typeface
import java.text.NumberFormat
import java.util.Locale
import kotlin.math.floor
import kotlin.math.min

/** What the pages of the God of War games share: the stone and its borders, the lettering, the meters and the red orbs. */
internal abstract class GodOfWarStyle : GameGauges() {
    private val serif = Typeface.create("serif", Typeface.BOLD)
    private val numbers = NumberFormat.getIntegerInstance(Locale.US)
    private val orb = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        shader = RadialGradient(-29f, -38f, 136f, intArrayOf(0xfffff8ca.toInt(), 0xffff5341.toInt(), 0xffbb1004.toInt(),
            0xff4a0607.toInt()), null, Shader.TileMode.CLAMP)
    }

    override val bar = BarColours(EARTH, IVORY, Pen.GOLD)

    /** The game's own stone from its disc, darkened, or a plain ground until it is there. */
    override fun Pen.ground() {
        canvas.drawColor(EARTH)
        var textured = false
        var y = floor(top / 128) * 128
        while (y < bottom) {
            var x = floor(left / 256) * 256
            while (x < right) {
                textured = picture("stone", x, y, 256f, 128f) || textured
                x += 256
            }
            y += 128
        }
        if (textured) canvas.drawColor(0xb31e0c04.toInt())
    }

    /** The friezes along the upper and the lower edge of the page. */
    protected fun Pen.borders() {
        frieze(at(0f))
        frieze(at(800f) - BAND)
    }

    /** The border along the top or the bottom, with the game's own ornament once that is there. */
    private fun Pen.frieze(y: Float) {
        box(left, y, right - left, BAND, BRONZE, 0f)
        var x = floor(left / 128) * 128
        while (x < right && picture("frieze", x, y, 128f, BAND)) x += 128
        if (x >= right) box(left, y, right - left, BAND, 0x66a04c00, 0f)
        line(left, y + 1, right, y + 1, Pen.GOLD, 3f)
        line(left, y + BAND - 1, right, y + BAND - 1, Pen.GOLD, 3f)
    }

    /** Text on the baseline [y], smaller where it would be wider than [width]. */
    protected fun Pen.inscription(
        s: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align = Paint.Align.LEFT, width: Float = Float.MAX_VALUE,
    ) {
        label(s, x + 2, y + 4, size, Pen.BLACK, align, width = width, face = serif)
        label(s, x, y, size, color, align, width = width, face = serif)
    }

    protected fun number(value: Int): String = numbers.format(value)

    /** A value below 0 stands for a meter that the story has not given the player yet. */
    private fun amount(value: Int, cap: Int): String = if (value < 0) "LOCKED" else "$value / $cap"

    /**
     * Health and magic on the game's own picture of a blade, rage below it and the red orbs beside it, from the upper frieze
     * down to a line at [bottom]. [emblem] draws what is on the blade's round part. Without the picture there are plain meters.
     */
    protected fun Pen.gauges(v: GamePanelFrame, bottom: Float, emblem: () -> Unit) {
        val panel = GodOfWarFrame(v)
        val top = at(0f) + BAND
        // The blade is 744 by 279 units and the meter 92 high before they are enlarged.
        val k = min((bottom - top - 28) / 371, grow(1.08f, 1.16f))
        val gap = (bottom - top - 371 * k) / 3
        val bars = listOf(
            Bar("HEALTH", panel.health, panel.capacity, 0xff8adc3b.toInt()),
            Bar("MAGIC", panel.magic, panel.magicCap, 0xff4bafff.toInt()),
            Bar("RAGE", panel.rage, 100, 0xffff880f.toInt()),
        )
        if ("meter" in pictures) {
            enlarged(k, 46f, 62f, toY = top + gap) {
                picture("meter", 46f, 62f, 744f, 279f)
                bladeGauge(bars[0], 137f, 350f, 269f)
                bladeGauge(bars[1], 169f, 281f, 543f)
                emblem()
            }
            enlarged(k, 46f, 57f, toY = bottom - gap) { meter(bars[2]) }
        } else {
            val each = (bottom - top) / bars.size
            bars.forEachIndexed { i, bar -> enlarged(k, 46f, 11f, toY = top + (i + .5f) * each) { meter(bar) } }
        }
        val side = 54 + 744 * k
        line(side, top + 32, side, bottom - 32, 0x99cba161.toInt(), 3f)
        redOrbs(panel.money, side, top, bottom)
        line(45f, bottom, 1235f, bottom, Pen.GOLD, 3f)
    }

    /** The orbs to the right of [left], in the middle of the height there is. */
    private fun Pen.redOrbs(count: Int, left: Float, top: Float, bottom: Float) {
        val x = (left + 1240) / 2
        val radius = min((bottom - top - 165 * tall) / 2, x - left - 18)
        val upper = (top + bottom - 2 * radius - 128 * tall) / 2
        inscription("RED ORBS", x, upper + 32 * tall, 36f * tall, Pen.GOLD, Pen.CENTER)
        enlarged(radius / 112, 0f, 0f, x, upper + 46 * tall + radius) {
            disc(0f, 0f, 112f, Pen.BLACK)
            disc(0f, 0f, 106f, Pen.GOLD)
            canvas.drawCircle(0f, 0f, 101f, orb)
        }
        inscription(number(count), x, upper + 2 * radius + 116 * tall, 76f * tall, IVORY, Pen.CENTER, 2 * (x - left) - 50)
    }

    private class Bar(val name: String, val value: Int, val cap: Int, val color: Int)

    /** A plain meter from the place 46, -35 to 745, 57. */
    private fun Pen.meter(bar: Bar) {
        inscription(bar.name, 73f, 0f, 36f, IVORY)
        inscription(amount(bar.value, bar.cap), 717f, 0f, 34f, Pen.GOLD, Pen.RIGHT)
        path.rewind()
        path.moveTo(54f, 20f)
        path.lineTo(737f, 20f)
        path.lineTo(697f, 57f)
        path.lineTo(95f, 57f)
        path.close()
        fill(Pen.BLACK)
        canvas.drawPath(path, paint)
        if (bar.cap > 0 && bar.value > 0) {
            val end = 54f + 683f * bar.value.coerceAtMost(bar.cap) / bar.cap
            canvas.save()
            canvas.clipPath(path)
            box(50f, 21f, end - 50, 35f, bar.color, 0f)
            box(50f, 25f, end - 50, 5f, 0x66ffffff, 0f)
            box(50f, 45f, end - 50, 11f, 0x55000000, 0f)
            canvas.restore()
        }
        stroke(Pen.GOLD, 4f)
        paint.strokeJoin = Paint.Join.MITER
        canvas.drawPath(path, paint)
    }

    /** One of the two bars on the game's own picture of a blade. */
    private fun Pen.bladeGauge(bar: Bar, y: Float, width: Float, nameX: Float) {
        box(255f, y, width, 27f, Pen.BLACK, 1f)
        if (bar.cap > 0 && bar.value > 0) {
            val filled = (width - 8) * bar.value.coerceAtMost(bar.cap) / bar.cap
            box(259f, y + 4, filled, 19f, bar.color, 1f)
            box(259f, y + 4, filled, 5f, 0x77ffffff, 1f)
            box(259f, y + 17, filled, 6f, 0x55000000, 1f)
        }
        inscription(bar.name, nameX, 289f, 28f, bar.color)
        inscription(amount(bar.value, bar.cap), nameX, 330f, 36f, IVORY)
    }

    protected companion object {
        const val IVORY = 0xffffedca.toInt()
        const val EARTH = 0xff2b1a10.toInt()
        const val BRONZE = 0xff5a3a1c.toInt()
        const val BAND = 48f
    }
}

/** God of War II: health, magic, rage, red orbs and the two collections that add to health and magic. */
internal class GodOfWarGauges : GodOfWarStyle() {
    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Magic, Item.Rage, Item.Money)

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = GodOfWarFrame(v)
        borders()
        val middle = at(489f)
        gauges(v, middle) { inscription("Ω", 142f, 259f, 69f, Pen.GOLD, Pen.CENTER) }
        val y = (middle + at(800f) - BAND) / 2
        val k = grow(1f, 1.12f)
        enlarged(k, 0f, 615f, 332f, y) { collection("GORGON EYES", "eye", panel.eyes, 0xff9be44e.toInt()) }
        enlarged(k, 0f, 615f, 948f, y) { collection("PHOENIX FEATHERS", "", panel.feathers, 0xff6acbff.toInt()) }
    }

    /** Six make a set, and each set raises a capacity. It is drawn around the place 0, 615. */
    private fun Pen.collection(name: String, icon: String, count: Int, color: Int) {
        inscription(name, 0f, 553f, 36f, IVORY, Pen.CENTER)
        for (i in 0..5) {
            val cx = (i - 2.5f) * 83
            disc(cx, 617f, 33f, Pen.BLACK)
            disc(cx, 617f, 30f, Pen.GOLD)
            disc(cx, 617f, 26f, 0xff341d10.toInt())
            if (i >= count % 6 || picture(icon, cx - 29, 588f, 58f, 58f)) continue
            disc(cx, 617f, 22f, color)
            disc(cx - 6, 610f, 8f, IVORY)
        }
        inscription("${count % 6} / 6", -235f, 710f, 36f, color)
        inscription("$count TOTAL    ·    ${count / 6} " + if (count / 6 == 1) "SET" else "SETS", 235f, 710f, 32f, Pen.GOLD, Pen.RIGHT)
    }
}
