// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Typeface
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/** Burnout 3: where the rivals are, and the speed with its last half minute. */
internal class BurnoutGauges : GameGauges() {
    private val italic = Typeface.create("sans-serif-black", Typeface.BOLD_ITALIC)
    private val speeds = History()
    private var peak = 0
    private var range = 1

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        val made = HashMap<String, Bitmap>()
        textures["speedo"]?.let { made["speedo"] = it }
        textures["tread"]?.let { made["tyre"] = Bitmap.createBitmap(it, 0, 34, 64, 28) }
        return made
    }

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        peak = max(peak, v[Field.Speed])
        return speeds.add(v[Field.Speed], now)
    }

    override fun reset() {
        speeds.clear()
        peak = 0
    }

    override fun tap(v: GamePanelFrame, x: Float, y: Float, held: Boolean): Boolean {
        if (x < 660) range = (range + 1) % 3 else GamePanel.toggleMiles()
        return true
    }

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Speed)

    override val bar = BarColours(NIGHT, Pen.INK, BLUE)

    override fun Pen.ground() = canvas.drawColor(NIGHT)

    override fun Pen.draw(v: GamePanelFrame) {
        val miles = GamePanel.miles
        val unit = if (miles) "MPH" else "KM/H"
        // From hundredths of a metre per second.
        fun speed(n: Int) = (n * (if (miles) 0.02236936f else 0.036f)).toInt()
        radar(v)

        label("SPEED", 690f, 63f, 36f, bold = true)
        label(I18n.get("secondScreen.gauges.tapUnits").replace("%s", if (miles) "KM/H" else "MPH"), 1222f, 61f, 26f, BLUE, RIGHT,
            bold = true, width = 380f)
        if (!picture("speedo", 648f, 85f, 612f, 284f)) box(664f, 97f, 580f, 260f, 0xff0e203b.toInt(), 40f)
        val value = speed(v[Field.Speed]).toString()
        val size = if (value.length > 3) 126f else 163f
        label(value, 1072f, 290f, size, Pen.BLACK, RIGHT, font = italic)
        label(value, 1066f, 283f, size, ACCENT, RIGHT, font = italic)
        label(unit, 1216f, 278f, 40f, ACCENT, RIGHT, bold = true)
        for (i in 0..4) {
            if (!picture("tyre", 687 + i * 108f, 387f, 108f, 44f, 0x80549bcc.toInt()))
                box(691 + i * 108f, 398f, 100f, 20f, 0x40549bcc, 4f)
        }
        label("PEAK", 690f, 515f, 31f, BLUE, bold = true)
        label("${speed(peak)} $unit", 1221f, 517f, 51f, align = RIGHT, bold = true)
        graph(speeds, 691f, 566f, 524f, 122f, max(peak, 2500), ACCENT)
        label("SPEED   /   LAST 30 S", 690f, 750f, 27f, BLUE, bold = true)
    }

    /** The rivals around the car, which points up. One beyond the range is grey, on the rim. */
    private fun Pen.radar(v: GamePanelFrame) {
        val metres = RANGES[range]
        label("RIVALS", 49f, 63f, 37f, bold = true)
        label("$metres M   /   " + I18n.get("secondScreen.gauges.tapZoom"), 612f, 60f, 26f, BLUE, RIGHT, bold = true, width = 390f)
        disc(328f, 393f, 288f, 0xff254367.toInt())
        disc(328f, 393f, 283f, 0xff0e203b.toInt())
        for (i in 0..2) {
            disc(328f, 393f, 206f - i * 66f, 0xff315880.toInt())
            disc(328f, 393f, 203f - i * 66f, 0xff102949.toInt())
        }
        line(50f, 393f, 606f, 393f, 0xff386289.toInt())
        line(328f, 116f, 328f, 670f, 0xff386289.toInt())
        var closest = Int.MAX_VALUE
        for (i in 0 until v[Field.Nearby]) {
            val x = v.pointX(i) * .1f
            val y = v.pointY(i) * .1f
            val distance = hypot(x, y)
            closest = min(closest, distance.roundToInt())
            val scale = 270f / max(metres.toFloat(), distance)
            disc(328 + x * scale, 393 + y * scale, 14f, Pen.BLACK)
            disc(328 + x * scale, 393 + y * scale, 10f, if (distance > metres) Pen.DIM else BLUE)
        }
        path.rewind()
        path.moveTo(328f, 366f)
        path.lineTo(347f, 415f)
        path.lineTo(328f, 405f)
        path.lineTo(309f, 415f)
        path.close()
        fill(ACCENT)
        canvas.drawPath(path, paint)
        label("NEAREST RIVAL", 51f, 749f, 29f, BLUE, bold = true)
        label(if (closest == Int.MAX_VALUE) "—" else "$closest m", 603f, 753f, 48f, align = RIGHT, bold = true)
    }

    private companion object {
        const val NIGHT = 0xff061325.toInt()
        const val ACCENT = 0xffffc530.toInt()
        const val BLUE = 0xff81ceff.toInt()
        val RANGES = intArrayOf(75, 200, 500)
    }
}
