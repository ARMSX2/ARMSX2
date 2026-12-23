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
        shader = RadialGradient(976f, 194f, 136f, intArrayOf(0xfffff8ca.toInt(), 0xffff5341.toInt(), 0xffbb1004.toInt(),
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

    protected fun Pen.borders() {
        frieze(0f)
        frieze(GamePanelFit.HEIGHT - BAND)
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
        label(s, x + 2, y + 4, size, Pen.BLACK, align, width = width, font = serif)
        label(s, x, y, size, color, align, width = width, font = serif)
    }

    protected fun number(value: Int): String = numbers.format(value)

    /** A value below 0 stands for a meter that the story has not given the player yet. */
    private fun amount(value: Int, cap: Int): String = if (value < 0) "LOCKED" else "$value / $cap"

    /** Health and magic on the game's own picture of a blade, or on plain meters and false until that is there. */
    protected fun Pen.vitals(v: GamePanelFrame): Boolean {
        val emerald = 0xff8adc3b.toInt()
        val azure = 0xff4bafff.toInt()
        if (picture("meter", 46f, 62f, 744f, 279f)) {
            bladeGauge("HEALTH", v[Field.Health], v[Field.Capacity], 137f, 350f, 269f, emerald)
            bladeGauge("MAGIC", v[Field.Magic], v[Field.MagicCap], 169f, 281f, 543f, azure)
            return true
        }
        meter("HEALTH", v[Field.Health], v[Field.Capacity], 122f, emerald)
        meter("MAGIC", v[Field.Magic], v[Field.MagicCap], 252f, azure)
        return false
    }

    protected fun Pen.redOrbs(count: Int) {
        disc(1005f, 232f, 112f, Pen.BLACK)
        disc(1005f, 232f, 106f, Pen.GOLD)
        canvas.drawCircle(1005f, 232f, 101f, orb)
        inscription("RED ORBS", 1005f, 110f, 34f, Pen.GOLD, Pen.CENTER)
        val amount = number(count)
        inscription(amount, 1005f, 425f, min(74f, 562f / amount.length), IVORY, Pen.CENTER)
    }

    protected fun Pen.meter(name: String, value: Int, cap: Int, y: Float, color: Int) {
        inscription(name, 73f, y, 36f, IVORY)
        inscription(amount(value, cap), 717f, y, 31f, Pen.GOLD, Pen.RIGHT)
        path.rewind()
        path.moveTo(54f, y + 20)
        path.lineTo(737f, y + 20)
        path.lineTo(697f, y + 57)
        path.lineTo(95f, y + 57)
        path.close()
        fill(Pen.BLACK)
        canvas.drawPath(path, paint)
        if (cap > 0 && value > 0) {
            val end = 54f + 683f * value.coerceAtMost(cap) / cap
            canvas.save()
            canvas.clipPath(path)
            box(50f, y + 21, end - 50, 35f, color, 0f)
            box(50f, y + 25, end - 50, 5f, 0x66ffffff, 0f)
            box(50f, y + 45, end - 50, 11f, 0x55000000, 0f)
            canvas.restore()
        }
        stroke(Pen.GOLD, 4f)
        paint.strokeJoin = Paint.Join.MITER
        canvas.drawPath(path, paint)
    }

    /** One of the two bars on the game's own picture of a blade. */
    private fun Pen.bladeGauge(name: String, value: Int, cap: Int, y: Float, width: Float, nameX: Float, color: Int) {
        box(255f, y, width, 27f, Pen.BLACK, 1f)
        if (cap > 0 && value > 0) {
            val filled = (width - 8) * value.coerceAtMost(cap) / cap
            box(259f, y + 4, filled, 19f, color, 1f)
            box(259f, y + 4, filled, 5f, 0x77ffffff, 1f)
            box(259f, y + 17, filled, 6f, 0x55000000, 1f)
        }
        inscription(name, nameX, 291f, 25f, color)
        inscription(amount(value, cap), nameX, 329f, 32f, IVORY)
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
        borders()

        if (vitals(v)) inscription("Ω", 142f, 259f, 69f, Pen.GOLD, Pen.CENTER)
        meter("RAGE", v[Field.Rage], 100, 382f, 0xffff880f.toInt())
        line(798f, 85f, 798f, 442f, 0x99cba161.toInt(), 3f)
        redOrbs(v[Field.Money])
        line(45f, 489f, 1235f, 489f, Pen.GOLD, 3f)
        collection("GORGON EYES", "eye", v[Field.Eyes], 346f, 0xff9be44e.toInt())
        collection("PHOENIX FEATHERS", "", v[Field.Feathers], 934f, 0xff6acbff.toInt())
    }

    /** Six make a set, and each set raises a capacity. */
    private fun Pen.collection(name: String, icon: String, count: Int, x: Float, color: Int) {
        inscription(name, x, 553f, 36f, IVORY, Pen.CENTER)
        for (i in 0..5) {
            val cx = x + (i - 2.5f) * 83
            disc(cx, 617f, 33f, Pen.BLACK)
            disc(cx, 617f, 30f, Pen.GOLD)
            disc(cx, 617f, 26f, 0xff341d10.toInt())
            if (i >= count % 6 || picture(icon, cx - 29, 588f, 58f, 58f)) continue
            disc(cx, 617f, 22f, color)
            disc(cx - 6, 610f, 8f, IVORY)
        }
        inscription("${count % 6} / 6", x - 235, 711f, 34f, color)
        inscription("$count TOTAL    ·    ${count / 6} " + if (count / 6 == 1) "SET" else "SETS", x + 235, 708f, 26f, Pen.GOLD, Pen.RIGHT)
    }
}
