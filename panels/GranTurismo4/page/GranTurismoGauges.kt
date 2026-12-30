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
        peakBoost = max(peakBoost, GranTurismo4Frame(v).boost)
        return false
    }

    override fun reset() {
        peakBoost = 100
    }

    override val bar = BarColours(GROUND, TEXT, ACCENT)

    override fun Pen.ground() = canvas.drawColor(GROUND)

    override fun Pen.draw(v: GamePanelFrame) {
        val tiles = tiles(v)
        map(v, at(24f), tiles - 24)
        instruments(v)
        val pedals = grow(642f, 722f)
        times(v, grow(326f, 250f), pedals)
        pedals(v, pedals)
        onTap(INSTRUMENTS - 20, top, right - INSTRUMENTS + 20, bottom - top) { wholeDashboard = !wholeDashboard }
        // The game leaves nothing out before that.
        if (pictures.track == null) return
        val caption =
            I18n.get(if (wholeDashboard) "secondScreen.gauges.dashboardHidden" else "secondScreen.gauges.dashboardShown")
        caption.split('·').forEachIndexed { i, part ->
            label(part.trim(), RIGHT_EDGE, grow(742f, 854f) + i * 34 * tall, 28f * tall, ACCENT, RIGHT, bold = true, width = RIGHT_EDGE - INSTRUMENTS)
        }
    }

    /** The track as large as it fits between [top] and [bottom]. Positions are in pixels of the game's outline from the middle of it. */
    private fun Pen.map(v: GamePanelFrame, top: Float, bottom: Float) {
        val track = pictures.track
        var scale = MAP_WIDTH / OUTLINE
        var middleX = MAP_X
        var middleY = (top + bottom) / 2
        if (track != null) {
            // The cars reach a little beyond the line.
            scale = min(MAP_WIDTH / track.width(), (bottom - top - 40) / track.height()) * DETAIL
            val size = OUTLINE * DETAIL
            middleX += (size - track.left - track.right) / 2 * scale / DETAIL
            middleY += (size - track.top - track.bottom) / 2 * scale / DETAIL
        }
        pictures.around(canvas, "outline", middleX, middleY, scale / DETAIL)
        val panel = GranTurismo4Frame(v)
        for (car in panel.nearby - 1 downTo 0) {
            val x = middleX + panel.right(car) * scale / 100
            val y = middleY + panel.down(car) * scale / 100
            disc(x, y, if (car == 0) 20f * tall else 14f * tall, Pen.BLACK)
            if (car == 0) disc(x, y, 17f * tall, TEXT)
            disc(x, y, if (car == 0) 13f * tall else 11f * tall, if (car == 0) RED else ACCENT)
        }
    }

    /** Position and lap side by side below the track. Returns where they begin, or the end of the page without any. */
    private fun Pen.tiles(v: GamePanelFrame): Float {
        val panel = GranTurismo4Frame(v)
        val tiles = ArrayList<Triple<String, Int, Int>>()
        if (RaceText.shows(v, RaceText.RANK)) tiles += Triple("POSITION", panel.rank, panel.cars)
        if (RaceText.shows(v, RaceText.LAP)) tiles += Triple("LAP", panel.lap, panel.laps)
        val bottom = at(778f)
        if (tiles.isEmpty()) return bottom
        val height = grow(110f, 196f)
        val width = (MAP_WIDTH + 16) / tiles.size - 16
        tiles.forEachIndexed { i, (name, value, of) ->
            val x = MAP_X - MAP_WIDTH / 2 + i * (width + 16)
            box(x, bottom - height, width, height, Pen.SLATE, 14f)
            label(name, x + 18, bottom - height + 34 * tall, 28f * tall, Pen.DIM, bold = true)
            val total = if (of > 0) " / $of" else ""
            label(total, x + width - 20, bottom - 18 * tall, grow(44f, 54f), Pen.DIM, RIGHT, bold = true)
            val used = 20 + paint.measureText(total)
            label(value.toString(), x + width - used, bottom - 18 * tall, grow(76f, 136f), align = RIGHT, bold = true, width = width - used - 12)
        }
        return bottom - height
    }

    private fun Pen.instruments(v: GamePanelFrame) {
        val panel = GranTurismo4Frame(v)
        val limit = panel.redLine
        val shift = limit > 0 && panel.revs >= limit
        val speed = grow(197f, 78f)
        label(panel.speed.toString(), 1096f, speed, 214f, align = RIGHT, bold = true, width = 376f)
        label(if (panel.miles != 0) "MPH" else "KM/H", RIGHT_EDGE, speed - 127, 36f, Pen.DIM, RIGHT, bold = true)
        box(1124f, speed - 110, 120f, 110f, if (shift) RED else Pen.SLATE, 14f)
        label(RaceText.gear(panel.gear), 1184f, speed - 19, 100f, align = CENTER, bold = true)

        // One bar for the whole dial. What lies beyond the red line is red, lit or not.
        val end = max(max(panel.dialEnd, limit), 1000)
        val width = (RIGHT_EDGE - INSTRUMENTS) / REV_BARS
        val dial = speed + 31 * tall
        val high = grow(44f, 64f)
        for (i in 0 until REV_BARS) {
            val revs = end * (i + 1) / REV_BARS
            val lit = panel.revs >= revs
            val red = limit in 1..<revs
            val color = if (red) (if (lit) RED else 0xff4a1a1e.toInt()) else if (lit) TEXT else Pen.RULE
            box(INSTRUMENTS + i * width, dial, width - 4, high, color, 3f)
        }
        val step = if (end >= 10000) 2 else 1
        for (thousand in 0..end / 1000 step step) {
            val x = INSTRUMENTS + (RIGHT_EDGE - INSTRUMENTS) * thousand * 1000 / end
            val align = if (thousand == 0) Paint.Align.LEFT else if (thousand * 1000 == end) RIGHT else CENTER
            label(thousand.toString(), x, dial + high + 33 * tall, grow(32f, 36f), if (limit in 1..thousand * 1000) RED else Pen.DIM, align, bold = true)
        }
    }

    /** A line for every time and gap, over the height from [top] to [bottom]. */
    private fun Pen.times(v: GamePanelFrame, top: Float, bottom: Float) {
        val panel = GranTurismo4Frame(v)
        // In a licence test the times to beat take the place of the gaps.
        val toBeat = RaceText.toBeat(v)
        val lines = ArrayList<Triple<String, String, Int>>()
        if (RaceText.shows(v, RaceText.CLOCK)) lines += Triple("TIME", RaceText.time(panel.lapTime), TEXT)
        if (RaceText.shows(v, RaceText.LAST)) lines += Triple("LAST", RaceText.time(panel.lastLap), TEXT)
        val best = if (toBeat.isEmpty()) Pen.GOLD else TEXT
        if (RaceText.shows(v, RaceText.BEST)) lines += Triple("BEST", RaceText.time(panel.bestLap), best)
        val reach = lines.size + RaceText.withinReach(v, toBeat)
        toBeat.forEachIndexed { i, time ->
            lines += Triple(MEDALS[i].first, RaceText.time(time), if (lines.size < reach) LOST else MEDALS[i].second)
        }
        if (toBeat.isEmpty() && RaceText.shows(v, RaceText.RANK) && panel.cars > 1) {
            lines += Triple("AHEAD", RaceText.gap(RaceText.ahead(v)), ACCENT)
            lines += Triple("BEHIND", RaceText.gap(RaceText.behind(v)), ACCENT)
        }
        val height = (bottom - top) / max(1, lines.size)
        val size = min(height * .72f, 76f * tall)
        lines.forEachIndexed { i, (name, value, color) ->
            val y = top + height * i
            if (toBeat.isNotEmpty() && i == reach) box(INSTRUMENTS - 8, y + 3, RIGHT_EDGE + 16 - INSTRUMENTS, height - 6, Pen.SLATE, 10f)
            label(name, INSTRUMENTS + 4, y + height / 2 + 11 * tall, 30f * tall, Pen.DIM, bold = true)
            label(value, RIGHT_EDGE - 4, y + height / 2 + size * .36f, size, color, RIGHT, bold = true, width = 340f)
            if (i > 0) line(INSTRUMENTS, y, RIGHT_EDGE, y, Pen.RULE)
        }
    }

    /** Small bars for the pedals, and for the fuel and the boost where there are any. */
    private fun Pen.pedals(v: GamePanelFrame, y: Float) {
        val panel = GranTurismo4Frame(v)
        val bars = ArrayList<Triple<String, Float, Int>>()
        // In the game's pause menu these are still where they were when Start was pressed.
        val driving = panel.halted == 0
        bars += Triple("BRAKE", if (driving) panel.brake / 100f else 0f, RED)
        bars += Triple(THROTTLE, if (driving) panel.throttle / 100f else 0f, GREEN)
        // The unit of the boost is not known, so it is shown against the highest so far.
        if (panel.turbo != 0) bars += Triple("BOOST", panel.boost.toFloat() / peakBoost, ACCENT)
        if (panel.tank > 0) bars += Triple("FUEL", panel.fuel.toFloat() / panel.tank, Pen.GOLD)
        // The longest word gets more of the room, so that all can be read.
        val share = (RIGHT_EDGE - INSTRUMENTS + 16) / (bars.size + .45f)
        var x = INSTRUMENTS
        for ((name, part, color) in bars) {
            val width = (if (name == THROTTLE) 1.45f * share else share) - 16
            label(name, x, y + 34 * tall, grow(28f, 30f), Pen.DIM, bold = true, width = width)
            box(x, y + 44 * tall, width, 16f * tall, Pen.RULE, 5f)
            if (part > 0) box(x, y + 44 * tall, width * min(part, 1f), 16f * tall, color, 5f)
            x += width + 16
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
        const val RIGHT_EDGE = 1244f
        const val REV_BARS = 36
        const val THROTTLE = "THROTTLE"

        /** The middle of the track map and the room for the line itself. */
        const val MAP_X = 362f
        const val MAP_WIDTH = 650f

        /** The game's outline has this many pixels both ways, and the one drawn here [DETAIL] times as many. */
        const val OUTLINE = 180f
        const val DETAIL = 4

        /** Whether the game leaves out its whole dashboard and not just its map. Stays for as long as the app runs. */
        var wholeDashboard = true
    }
}
