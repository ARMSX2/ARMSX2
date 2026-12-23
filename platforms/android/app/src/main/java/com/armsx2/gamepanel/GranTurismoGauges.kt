// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import kotlin.math.max
import kotlin.math.min

/** Gran Turismo 4: the track with every car on it, and the instruments of a race. */
internal class GranTurismoGauges : GameGauges() {
    private var peakBoost = 100

    /** The game keeps its dashboard until the outline of the track is on the panel. */
    override fun draws(pictures: Pictures): Set<Item> = when {
        pictures.track == null -> emptySet()
        wholeDashboard -> setOf(Item.Map, Item.Speed, Item.Rank, Item.Lap, Item.Times)
        else -> setOf(Item.Map)
    }

    // The outline is white with a dark edge for the game's daylight. On the panel's dark ground only the white is wanted.
    override fun recolour(name: String, pixels: IntArray) {
        for (i in pixels.indices) {
            val white = if (pixels[i] ushr 24 == 0) 0 else pixels[i] and 0xff
            pixels[i] = (white shl 24) or 0xffffff
        }
    }

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> =
        textures.mapValues { (_, outline) -> sharpened(outline) }

    /**
     * The outline [DETAIL] times as large, with edges as narrow as they are in the small one. It is drawn at several
     * times its size, which would leave it blurred.
     */
    private fun sharpened(small: Bitmap): Bitmap {
        val w = small.width
        val h = small.height
        val from = IntArray(w * h)
        small.getPixels(from, 0, w, 0, 0, w, h)
        fun alpha(x: Int, y: Int) = from[y.coerceIn(0, h - 1) * w + x.coerceIn(0, w - 1)] ushr 24
        val to = IntArray(w * h * DETAIL * DETAIL)
        for (i in to.indices) {
            val x = (i % (w * DETAIL) + .5f) / DETAIL - .5f + 1
            val y = (i / (w * DETAIL) + .5f) / DETAIL - .5f + 1
            val left = x.toInt() - 1
            val top = y.toInt() - 1
            val fx = x - x.toInt()
            val fy = y - y.toInt()
            val upper = alpha(left, top) * (1 - fx) + alpha(left + 1, top) * fx
            val lower = alpha(left, top + 1) * (1 - fx) + alpha(left + 1, top + 1) * fx
            val sharp = ((upper * (1 - fy) + lower * fy - 128) * DETAIL / 2 + 128).toInt().coerceIn(0, 255)
            to[i] = (sharp shl 24) or 0xffffff
        }
        return Bitmap.createBitmap(to, w * DETAIL, h * DETAIL, Bitmap.Config.ARGB_8888)
    }

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        peakBoost = max(peakBoost, v[Field.Boost])
        return false
    }

    override fun reset() {
        peakBoost = 100
    }

    override val bar = BarColours(GROUND, TEXT, ACCENT)

    override fun Pen.ground() = canvas.drawColor(GROUND)

    override fun tap(v: GamePanelFrame, x: Float, y: Float, held: Boolean): Boolean {
        if (x < INSTRUMENTS) return false
        wholeDashboard = !wholeDashboard
        return true
    }

    override fun Pen.draw(v: GamePanelFrame) {
        map(v)
        instruments(v)
        readings(v)
        pedals(v)
        // The game leaves nothing out before that.
        if (pictures.track == null) return
        val caption =
            I18n.get(if (wholeDashboard) "secondScreen.gauges.dashboardHidden" else "secondScreen.gauges.dashboardShown")
        label(caption, 1244f, 788f, 22f, ACCENT, RIGHT, bold = true, width = 1244 - INSTRUMENTS)
    }

    /** The track as large as it fits. Positions are in pixels of the game's outline from the middle of it. */
    private fun Pen.map(v: GamePanelFrame) {
        val track = pictures.track
        var scale = MAP_WIDTH / OUTLINE
        var middleX = MAP_X
        var middleY = MAP_Y
        if (track != null) {
            scale = min(MAP_WIDTH / track.width(), MAP_HEIGHT / track.height()) * DETAIL
            val size = OUTLINE * DETAIL
            middleX += (size - track.left - track.right) / 2 * scale / DETAIL
            middleY += (size - track.top - track.bottom) / 2 * scale / DETAIL
        }
        pictures.around(canvas, "outline", middleX, middleY, scale / DETAIL)
        for (car in v[Field.Nearby] - 1 downTo 0) {
            val x = middleX + v.pointX(2 * car) * scale / 100
            val y = middleY + v.pointY(2 * car) * scale / 100
            disc(x, y, if (car == 0) 19f else 13f, Pen.BLACK)
            if (car == 0) disc(x, y, 16f, TEXT)
            disc(x, y, if (car == 0) 12f else 10f, if (car == 0) RED else ACCENT)
        }
    }

    private fun Pen.instruments(v: GamePanelFrame) {
        val limit = v[Field.RedLine]
        val shift = limit > 0 && v[Field.Revs] >= limit
        label(v[Field.Speed].toString(), 1096f, 197f, 214f, align = RIGHT, bold = true, width = 376f)
        label(if (v[Field.Miles] != 0) "MPH" else "KM/H", 1244f, 70f, 34f, Pen.DIM, RIGHT, bold = true)
        box(1124f, 87f, 120f, 110f, if (shift) RED else Pen.SLATE, 14f)
        label(RaceText.gear(v[Field.Gear]), 1184f, 178f, 100f, align = CENTER, bold = true)

        // One bar for the whole dial. What lies beyond the red line is red, lit or not.
        val end = max(max(v[Field.DialEnd], limit), 1000)
        val width = (1244 - INSTRUMENTS) / REV_BARS
        for (i in 0 until REV_BARS) {
            val revs = end * (i + 1) / REV_BARS
            val lit = v[Field.Revs] >= revs
            val red = limit in 1..<revs
            val color = if (red) (if (lit) RED else 0xff4a1a1e.toInt()) else if (lit) TEXT else Pen.RULE
            box(INSTRUMENTS + i * width, 228f, width - 4, 44f, color, 3f)
        }
        val step = if (end > 12000) 2 else 1
        for (thousand in 0..end / 1000 step step) {
            val x = INSTRUMENTS + (1244 - INSTRUMENTS) * thousand * 1000 / end
            val align = if (thousand == 0) Paint.Align.LEFT else if (thousand * 1000 == end) RIGHT else CENTER
            label(thousand.toString(), x, 302f, 25f, if (limit in 1..thousand * 1000) RED else Pen.DIM, align, bold = true)
        }
    }

    /** Rank and lap side by side and a line for every time and gap, over the height there is. */
    private fun Pen.readings(v: GamePanelFrame) {
        val large = ArrayList<Triple<String, Int, Int>>()
        if (RaceText.shows(v, RaceText.RANK)) large += Triple("POSITION", v[Field.Rank], v[Field.Cars])
        if (RaceText.shows(v, RaceText.LAP)) large += Triple("LAP", v[Field.Lap], v[Field.Laps])
        // In a licence test the times to beat take the place of the gaps.
        val toBeat = RaceText.toBeat(v)
        val lines = ArrayList<Triple<String, String, Int>>()
        if (RaceText.shows(v, RaceText.CLOCK)) lines += Triple("TIME", RaceText.time(v[Field.LapTime]), TEXT)
        if (RaceText.shows(v, RaceText.LAST)) lines += Triple("LAST", RaceText.time(v[Field.LastLap]), TEXT)
        val best = if (toBeat.isEmpty()) Pen.GOLD else TEXT
        if (RaceText.shows(v, RaceText.BEST)) lines += Triple("BEST", RaceText.time(v[Field.BestLap]), best)
        val reach = lines.size + RaceText.withinReach(v, toBeat)
        toBeat.forEachIndexed { i, time ->
            lines += Triple(MEDALS[i].first, RaceText.time(time), if (lines.size < reach) LOST else MEDALS[i].second)
        }
        if (toBeat.isEmpty() && RaceText.shows(v, RaceText.RANK) && v[Field.Cars] > 1) {
            lines += Triple("AHEAD", RaceText.gap(RaceText.ahead(v)), ACCENT)
            lines += Triple("BEHIND", RaceText.gap(RaceText.behind(v)), ACCENT)
        }

        val top = 326f
        val block = if (large.isEmpty()) 0f else 126f
        val width = (1244 - INSTRUMENTS + 16) / max(1, large.size)
        large.forEachIndexed { i, (name, value, of) ->
            val x = INSTRUMENTS + i * width
            box(x, top, width - 16, 110f, Pen.SLATE, 14f)
            label(name, x + 18, top + 33, 23f, Pen.DIM, bold = true)
            val total = if (of > 0) " / $of" else ""
            label(total, x + width - 34, top + 95, 36f, Pen.DIM, RIGHT, bold = true)
            val used = 34 + paint.measureText(total)
            label(value.toString(), x + width - used, top + 95, 68f, align = RIGHT, bold = true, width = width - used - 12)
        }
        val height = (PEDALS - top - block) / max(1, lines.size)
        val size = min(height * .72f, 76f)
        lines.forEachIndexed { i, (name, value, color) ->
            val y = top + block + height * i
            if (toBeat.isNotEmpty() && i == reach) box(INSTRUMENTS - 8, y + 3, 1252 - INSTRUMENTS, height - 6, Pen.SLATE, 10f)
            label(name, INSTRUMENTS + 4, y + height / 2 + 10, 28f, Pen.DIM, bold = true)
            label(value, 1240f, y + height / 2 + size * .36f, size, color, RIGHT, bold = true, width = 360f)
            if (i > 0) line(INSTRUMENTS, y, 1244f, y, Pen.RULE)
        }
    }

    /** Small bars for the pedals, and for the fuel and the boost where there are any. */
    private fun Pen.pedals(v: GamePanelFrame) {
        val bars = ArrayList<Triple<String, Float, Int>>()
        // In the game's pause menu these are still where they were when Start was pressed.
        val driving = v[Field.Halted] == 0
        bars += Triple("BRAKE", if (driving) v[Field.Brake] / 100f else 0f, RED)
        bars += Triple("THROTTLE", if (driving) v[Field.Throttle] / 100f else 0f, GREEN)
        // The unit of the boost is not known, so it is shown against the highest so far.
        if (v[Field.Turbo] != 0) bars += Triple("BOOST", v[Field.Boost].toFloat() / peakBoost, ACCENT)
        if (v[Field.Tank] > 0) bars += Triple("FUEL", v[Field.Fuel].toFloat() / v[Field.Tank], Pen.GOLD)
        val width = (1244 - INSTRUMENTS + 16) / bars.size
        bars.forEachIndexed { i, (name, part, color) ->
            val x = INSTRUMENTS + i * width
            label(name, x + 2, PEDALS + 34, 20f, Pen.DIM, bold = true, width = width - 18)
            box(x, PEDALS + 44, width - 16, 14f, Pen.RULE, 5f)
            if (part > 0) box(x, PEDALS + 44, (width - 16) * min(part, 1f), 14f, color, 5f)
        }
    }

    private companion object {
        /** The page's colours: the ground, which is plain up to every edge, and what is written on it. */
        const val GROUND = 0xff0b0f16.toInt()
        const val TEXT = Pen.INK
        const val ACCENT = 0xff7cc4ff.toInt()
        const val RED = 0xffff4438.toInt()
        const val GREEN = 0xff63d984.toInt()

        /** The times to beat, by the colour of their cups, and one that is out of reach. */
        const val LOST = 0xff5d6f82.toInt()
        val MEDALS = listOf("GOLD" to Pen.GOLD, "SILVER" to 0xffd3dae2.toInt(), "BRONZE" to 0xffd98b52.toInt())

        const val INSTRUMENTS = 740f
        const val REV_BARS = 36
        const val PEDALS = 686f

        /** The middle of the track map and the room for the line itself. The cars reach a little beyond it. */
        const val MAP_X = 362f
        const val MAP_Y = 400f
        const val MAP_WIDTH = 650f
        const val MAP_HEIGHT = 690f

        /** The game's outline has this many pixels both ways, and the one drawn here [DETAIL] times as many. */
        const val OUTLINE = 180f
        const val DETAIL = 4

        /** Whether the game leaves out its whole dashboard and not just its map. Stays for as long as the app runs. */
        var wholeDashboard = true
    }
}
