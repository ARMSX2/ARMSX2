// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Typeface
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.roundToInt

/** Burnout 3: where the rivals are, the speed over the last half minute and the boost track. */
internal class BurnoutGauges : GameGauges() {
    private val italic = Typeface.create("sans-serif-black", Typeface.BOLD_ITALIC)
    private val speeds = History()
    private var peak = 0
    private var range = 1

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        val made = HashMap(textures)
        textures["tread"]?.let { made["tyre"] = Bitmap.createBitmap(it, 0, 34, 64, 28) }
        return made
    }

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val panel = Burnout3Frame(v)
        peak = max(peak, panel.speed)
        return speeds.add(panel.speed, now)
    }

    override fun reset() {
        speeds.clear()
        peak = 0
    }

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        add(Item.Speed)
        if ("tyre" in pictures && "core" in pictures && "edge" in pictures && "over" in pictures) add(Item.Energy)
    }

    override val bar = BarColours(NIGHT, Pen.INK, BLUE)

    override fun Pen.ground() = canvas.drawColor(NIGHT)

    override fun Pen.draw(v: GamePanelFrame) {
        val miles = GamePanel.miles
        val unit = if (miles) "MPH" else "KM/H"
        // From hundredths of a metre per second.
        fun speed(n: Int) = (n * (if (miles) 0.02236936f else 0.036f)).toInt()
        enlarged(pick(1f, 1.17f), 328f, 393f, pick(328f, 364f), pick(393f, 322f)) { radar(v) }
        distance(v)
        val split = pick(660f, 716f)
        onTap(left, top, split - left, bottom - top) { range = (range + 1) % 3 }
        onTap(split, top, right - split, bottom - top) { GamePanel.toggleMiles() }

        val x = pick(690f, 738f)
        val end = pick(1222f, 1246f)
        val hint = I18n.get("secondScreen.gauges.tapUnits").replace("%s", if (miles) "KM/H" else "MPH")
        label("SPEED", x, pick(63f, -64f), pick(36f, 43f), bold = true)
        label(hint, end, pick(61f, -66f), pick(26f, 30f), BLUE, RIGHT, bold = true, width = pick(380f, 330f))
        enlarged(1f, 1260f, 85f, pick(1260f, 1280f), pick(85f, -36f)) {
            val h = pick(284f, 330f)
            val w = pick(612f, 592f)
            if (!picture("speedo", 1260 - w, 85f, w, h)) box(1276 - w, 97f, w - 32, h - 24, 0xff0e203b.toInt(), 40f)
            val value = speed(Burnout3Frame(v).speed).toString()
            val size = if (value.length > 3) pick(126f, 140f) else pick(163f, 190f)
            val y = pick(283f, 316f)
            label(value, 1072f, y + 7, size, Pen.BLACK, RIGHT, face = italic)
            label(value, 1066f, y, size, ACCENT, RIGHT, face = italic)
            label(unit, 1216f, y - 5, 40f, ACCENT, RIGHT, bold = true)
        }
        boost(v, x, end)
        label("PEAK", x, pick(515f, 484f), pick(31f, 40f), BLUE, bold = true)
        label("${speed(peak)} $unit", end - 1, pick(517f, 488f), pick(51f, 72f), align = RIGHT, bold = true)
        graph(speeds, x + 1, pick(566f, 546f), pick(524f, 500f), pick(122f, 280f), max(peak, 2500), ACCENT)
        label("SPEED   /   LAST 30 S", x, pick(750f, 888f), pick(27f, 33f), BLUE, bold = true)
    }

    private fun Pen.boost(v: GamePanelFrame, x: Float, end: Float) {
        val panel = Burnout3Frame(v)
        val factor = panel.factor
        if (factor !in 1..4) return
        val y = pick(399f, 332f)
        val h = pick(51f, 68f)
        val start = x + 112f
        val unit = (end - start - 65f) * (factor + 2) / (6f * factor)
        val length = unit * factor
        val lit = (unit * panel.boost / 250f).coerceIn(0f, length)
        label("BOOST", x, y + h * .76f, 29f, BLUE, bold = true, width = 101f)
        label("×$factor", start + length + 65f, y + h * .8f, 36f, ACCENT, RIGHT, face = italic, width = 57f)
        box(start, y, length, h, 0xff293950.toInt(), 2f)
        for (i in 0 until factor) picture("tyre", start + i * unit, y, unit, h, 0xff091221.toInt())
        if (lit <= 0f) return

        // The game plays three strips at different rates. Clip the burning tread at
        // the current fill and let the tips rise above it.
        val core = panel.core
        val edge = panel.edge
        val over = panel.over
        canvas.save()
        canvas.clipRect(start, y - h, start + lit, y + h)
        box(start, y, length, h, 0xffff6a0d.toInt(), 2f)
        for (i in 0 until factor) {
            val at = start + i * unit
            pictures.cell(canvas, "core", (core + i * 7) % 30, 1, 64, 64, at, y - h * .66f, unit, h * 1.6f)
            picture("tyre", at, y, unit, h, 0xffffe891.toInt())
        }
        for (i in 0 until factor step 2) {
            val at = start + i * unit
            pictures.cell(canvas, "edge", (edge + i * 5) % 41, 1, 128, 64, at, y - h, unit * minOf(2, factor), h * 1.26f)
            pictures.cell(canvas, "over", (over + i * 3) % 20, 1, 128, 32, at, y, unit * 2, h)
        }
        line(start, y + h / 2, start + lit, y + h / 2, 0xfffff8c5.toInt(), 3f)
        canvas.restore()
    }

    /** How far away the nearest rival is, which has the room below the radar in a high page. */
    private fun Pen.distance(v: GamePanelFrame) {
        val panel = Burnout3Frame(v)
        val closest = (0 until panel.nearby).minOfOrNull { hypot(panel.right(it) * .1f, panel.down(it) * .1f).roundToInt() }
        label("NEAREST RIVAL", pick(51f, 38f), pick(749f, 748f), pick(29f, 38f), BLUE, bold = true)
        label(if (closest == null) "—" else "$closest m", pick(603f, 684f), pick(753f, 888f), pick(48f, 150f), align = RIGHT, bold = true, width = 640f)
    }

    /** The rivals around the car, which points up. One beyond the range is grey, on the rim. */
    private fun Pen.radar(v: GamePanelFrame) {
        val metres = RANGES[range]
        label("RIVALS", 49f, 63f, 37f, bold = true)
        label("$metres M   /   " + I18n.get("secondScreen.gauges.tapZoom"), 612f, 60f, pick(26f, 28f), BLUE, RIGHT, bold = true, width = 390f)
        disc(328f, 393f, 288f, 0xff254367.toInt())
        disc(328f, 393f, 283f, 0xff0e203b.toInt())
        for (i in 0..2) {
            disc(328f, 393f, 206f - i * 66f, 0xff315880.toInt())
            disc(328f, 393f, 203f - i * 66f, 0xff102949.toInt())
        }
        line(50f, 393f, 606f, 393f, 0xff386289.toInt())
        line(328f, 116f, 328f, 670f, 0xff386289.toInt())
        val panel = Burnout3Frame(v)
        for (i in 0 until panel.nearby) {
            val x = panel.right(i) * .1f
            val y = panel.down(i) * .1f
            val distance = hypot(x, y)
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
    }

    private companion object {
        const val NIGHT = 0xff061325.toInt()
        const val ACCENT = 0xffffc530.toInt()
        const val BLUE = 0xff81ceff.toInt()
        val RANGES = intArrayOf(75, 200, 500)
    }
}
