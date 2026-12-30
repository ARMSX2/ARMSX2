// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.cos
import kotlin.math.sin

/**
 * Need for Speed: Underground: the map of the course, and beside it what the game has on its own display, in its shapes: the lap and
 * the position in the letters of a digital clock, the times, the table, and the dial with the nitrous around its hub.
 */
internal class UndergroundGauges : GameGauges() {
    private val roads = object : RoadMap(ORANGE) {
        /** The others are arrows as well, and the start and the finish are flags. */
        override fun Pen.mark(sign: RoadSign, x: Float, y: Float, radius: Float, degrees: Float) = when (sign.kind) {
            RoadMark.Start, RoadMark.Finish -> flag(x, y, sign.kind == RoadMark.Finish)
            else -> enlarged(.55f, x, y) { arrow(x, y, degrees, RIVAL) }
        }
    }

    /** Whether the map shows what is near the player and not all of it. */
    private var near = false

    override fun draws(pictures: Pictures): Set<Item> =
        setOfNotNull(Item.Map.takeIf { "city" in pictures }, Item.Speed, Item.Rank, Item.Lap, Item.Times)

    override val bar = BarColours(GROUND, TEXT, BLUE)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        // The fine lines that the game's menus have behind them.
        var y = top
        while (y < bottom) {
            line(left, y, right, y, STRIPE, 2f)
            y += 8f
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = NeedForSpeedUndergroundFrame(v)
        if (panel.scene == 0 && panel.shown != 0 && panel.board == 0) return drag(v)
        map(v)
        val high = at(800f - EDGE) - at(EDGE)
        val counts = high * .165f
        counts(v, at(EDGE), counts)
        val times = times(v, at(EDGE) + counts + GAP, high * .062f)
        val dial = grow(330f, 420f)
        table(v, times + GAP, at(800f - EDGE) - dial - GAP)
        val k = dial / DIAL_HEIGHT
        enlarged(k.coerceAtMost(1f), 0f, 0f, COLUMN + WIDTH - DIAL_WIDTH * k.coerceAtMost(1f), at(800f - EDGE) - DIAL_HEIGHT * k.coerceAtMost(1f)) { dial(v) }
    }

    /** A dark plate as in the game's menus, with one corner cut off, and a light line along its upper edge. */
    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float, color: Int = PLATE, cut: Float = 22f, line: Int = EDGES) {
        path.rewind()
        path.moveTo(x, y)
        path.lineTo(x + w - cut, y)
        path.lineTo(x + w, y + cut)
        path.lineTo(x + w, y + h)
        path.lineTo(x, y + h)
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
        stroke(line, 3f)
        path.rewind()
        path.moveTo(x, y)
        path.lineTo(x + w - cut, y)
        path.lineTo(x + w, y + cut)
        canvas.drawPath(path, paint)
    }

    // ---- The map -----------------------------------------------------------------------------------------------------

    private fun Pen.map(v: GamePanelFrame) {
        val panel = NeedForSpeedUndergroundFrame(v)
        val y = at(EDGE)
        val h = at(800f - EDGE) - y
        plate(LEFT, y, MAP_WIDTH, h)
        if (panel.scene == 0) {
            write(TEXTS, "NO MAP", LEFT + MAP_WIDTH / 2, y + h / 2 + 16f, 44f, DIM, CENTER)
            return
        }
        val signs = List(panel.nearby) { RoadSign(v, it) }
        val inner = 3f
        val whole = MAP_WIDTH - 2 * inner
        with(roads) {
            map(v, signs, LEFT + inner, y + HEAD, whole, h - HEAD - FOOT, if (near) whole * 2.4f else whole, if (near) 1.6f else 1.25f, if (near) 1.45f else 1.2f)
        }
        write(TEXTS, panel.course, LEFT + 22f, y + HEAD - 18f, 40f, TEXT, width = MAP_WIDTH - 80f)
        write(TEXTS, I18n.get("secondScreen.gauges.tapZoom"), LEFT + 22f, y + h - 18f, 30f, DIM)
        onTap(LEFT, y, MAP_WIDTH, h) { near = !near }
    }

    /** Two rows of squares, white and black, on a staff for the finish. */
    private fun Pen.flag(x: Float, y: Float, finish: Boolean) {
        val s = 6f
        box(x - 3 * s, y - 2 * s, 6 * s, 4 * s, Pen.BLACK, 2f)
        for (row in 0..1) for (i in 0..1) {
            box(x - 2 * s + (2 * i + row) * s - s / 2, y - s + row * s, s, s, if (finish) GOLD else TEXT, 0f)
        }
    }

    // ---- The race ----------------------------------------------------------------------------------------------------

    /** The lap on the left and the position on the right, each a large digit and small beside it the rest, or one of them alone. */
    private fun Pen.counts(v: GamePanelFrame, y: Float, h: Float) {
        val panel = NeedForSpeedUndergroundFrame(v)
        val lap = RaceText.shows(v, RaceText.LAP)
        val rank = RaceText.shows(v, RaceText.RANK)
        val w = if (lap && rank) (WIDTH - GAP) / 2 else WIDTH
        fun count(x: Float, value: String, draw: (Float, Float) -> Unit) {
            plate(x, y, w, h)
            val middle = x + w / 2
            write(LCD, value, middle - 4f, y + h * .89f, h * 1.08f, LIGHT, RIGHT, width = 110f)
            draw(middle, h * .34f)
        }
        if (lap) count(COLUMN, "${panel.lap}") { x, size ->
            if (panel.laps > 0) write(BOLD, "/${panel.laps}", x + 14f, y + h * .47f, size, BLUE)
            write(BOLD, "Laps", x + 8f, y + h * .84f, size, BLUE, width = 96f)
        }
        if (rank) count(COLUMN + WIDTH - w, "${panel.rank}") { x, size ->
            write(BOLD, ordinal(panel.rank), x + 14f, y + h * .47f, size, LIGHT)
            write(BOLD, "/${panel.cars}", x + 8f, y + h * .84f, size, BLUE)
        }
    }

    /** The clock and the best lap, or the points of the best lap in a drift. Returns where they end. */
    private fun Pen.times(v: GamePanelFrame, y: Float, h: Float): Float {
        val panel = NeedForSpeedUndergroundFrame(v)
        val rows = ArrayList<Triple<String, String, Int>>()
        if (RaceText.shows(v, RaceText.CLOCK)) rows += Triple("Current:", time(panel.lapTime), TEXT)
        if (RaceText.shows(v, RaceText.POINTS)) rows += Triple("Best:", "${panel.score}", TEXT)
        else if (RaceText.shows(v, RaceText.BEST)) rows += Triple("Best:", time(panel.bestLap), TEXT)
        rows.forEachIndexed { i, (name, value, color) ->
            row(y + i * h, h, false)
            write(TEXTS, name, COLUMN + 18f, y + i * h + h * .74f, h * .74f, LIGHT)
            write(TEXTS, value, COLUMN + WIDTH - 18f, y + i * h + h * .74f, h * .8f, color, RIGHT)
        }
        return y + rows.size * h
    }

    private fun Pen.row(y: Float, h: Float, own: Boolean) {
        box(COLUMN, y + 1.5f, WIDTH, h - 3f, if (own) OWN else PLATE, 0f)
    }

    /** Who is where, and how far away in seconds, or with how many points in a drift. */
    private fun Pen.table(v: GamePanelFrame, y: Float, end: Float) {
        val rows = NeedForSpeedUndergroundFrame(v).board
        if (rows == 0) return
        val h = ((end - y) / rows).coerceAtMost(62f)
        val points = RaceText.shows(v, RaceText.POINTS)
        for (i in 0 until rows) {
            val racer = RoadRacer(v, i)
            val top = y + i * h
            row(top, h, racer.own)
            val base = top + h * .5f + 14f
            write(TEXTS, "${i + 1}:", COLUMN + 18f, base, 40f, LIGHT)
            write(TEXTS, racer.name, COLUMN + 66f, base, 40f, if (racer.own) BLUE else TEXT, width = 220f)
            val gap = racer.gap
            when {
                gap == null -> write(TEXTS, "OUT", COLUMN + WIDTH - 18f, base, 40f, DIM, RIGHT)
                points -> write(TEXTS, "$gap", COLUMN + WIDTH - 18f, base, 40f, TEXT, RIGHT)
                !racer.own -> write(TEXTS, gap(gap), COLUMN + WIDTH - 18f, base, 40f, if (gap < 0) LIGHT else DIM, RIGHT)
            }
        }
    }

    /** A race down one road, without a map: the dial is in the middle, and the rest above it. */
    private fun Pen.drag(v: GamePanelFrame) {
        val panel = NeedForSpeedUndergroundFrame(v)
        val y = at(EDGE)
        val h = grow(130f, 180f)
        val w = 300f
        plate(LEFT, y, w, h)
        write(LCD, "${panel.rank}", LEFT + w * .46f, y + h * .84f, h * .95f, LIGHT, RIGHT, width = w * .4f)
        write(BOLD, ordinal(panel.rank), LEFT + w * .53f, y + h * .47f, h * .34f, LIGHT)
        write(BOLD, "/${panel.cars}", LEFT + w * .51f, y + h * .84f, h * .34f, BLUE)
        plate(1280f - LEFT - w, y, w, h)
        write(TEXTS, "Current:", 1280f - LEFT - w + 20f, y + h * .36f, 40f, LIGHT)
        write(TEXTS, time(panel.lapTime), 1280f - LEFT - 20f, y + h * .84f, 72f, TEXT, RIGHT, width = w - 40f)
        val k = grow(1.95f, 2.3f)
        enlarged(k, 0f, 0f, 640f - DIAL_WIDTH * k / 2 - 40f, at(800f - EDGE) - DIAL_HEIGHT * k) { dial(v) }
    }

    // ---- The dial ----------------------------------------------------------------------------------------------------

    /** Places on a circle around the hub. The scale begins at the lower left and ends at the upper right, as in the game. */
    private fun dialX(at: Float, radius: Float, x: Float = HUB_X) = x + radius * cos((135 + 180 * at) * RADIAN)
    private fun dialY(at: Float, radius: Float, y: Float = HUB_Y) = y + radius * sin((135 + 180 * at) * RADIAN)

    private fun Pen.arc(radius: Float, from: Float, to: Float, color: Int, width: Float) {
        if (to <= from) return
        val steps = ((to - from) * 50).toInt() + 1
        path.rewind()
        for (i in 0..steps) {
            val at = from + (to - from) * i / steps
            if (i == 0) path.moveTo(dialX(at, radius), dialY(at, radius)) else path.lineTo(dialX(at, radius), dialY(at, radius))
        }
        stroke(color, width)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    /** Laid out for [DIAL_WIDTH] by [DIAL_HEIGHT] units from 0, 0 on. */
    private fun Pen.dial(v: GamePanelFrame) {
        val panel = NeedForSpeedUndergroundFrame(v)
        val end = panel.dialEnd.coerceAtLeast(1000)
        val revs = (panel.revs.toFloat() / end).coerceIn(0f, 1f)
        val red = (panel.redLine.toFloat() / end).coerceIn(0f, 1f)
        val over = revs >= red

        fill(PLATE)
        canvas.drawCircle(HUB_X, HUB_Y, RADIUS + 16f, paint)
        box(HUB_X, 132f, DIAL_WIDTH - HUB_X, DIAL_HEIGHT - 132f, PLATE, 26f)

        // The scale, with a line for each half.
        for (i in 0..end / 500) {
            val at = i * 500f / end
            val whole = i % 2 == 0
            val length = if (whole) 24f else 14f
            line(dialX(at, RADIUS), dialY(at, RADIUS), dialX(at, RADIUS - length), dialY(at, RADIUS - length), if (at >= red) RED else SCALE, if (whole) 6f else 4f)
            if (whole) write(TEXTS, "${i / 2}", dialX(at, RADIUS - 46f), dialY(at, RADIUS - 46f) + 12f, 34f, if (at >= red) RED else BLUE, CENTER)
        }
        arc(RADIUS + 4f, red, 1f, RED, 12f)

        // The bottle, in the six parts that the game has for a full one.
        if (panel.nitrous >= 0) {
            val full = panel.nitrous / 1000f
            for (i in 0 until 6) {
                val from = i / 6f + .008f
                val to = (i + 1) / 6f - .008f
                arc(76f, from, to, DARK_GREEN, 34f)
                arc(76f, from, minOf(to, full), GREEN, 34f)
                if (minOf(to, full) > from) arc(92f, from, minOf(to, full), LIME, 6f)
            }
            write(BOLD, "N2O", HUB_X + 62f, HUB_Y + 66f, 26f, if (full > 0) LIME else DIM, CENTER)
        }

        // The needle, white with a dark line in the middle.
        val tipX = dialX(revs, RADIUS - 20f)
        val tipY = dialY(revs, RADIUS - 20f)
        line(HUB_X, HUB_Y, tipX, tipY, Pen.BLACK, 15f)
        line(HUB_X, HUB_Y, tipX, tipY, LIGHT, 10f)
        line(HUB_X, HUB_Y, tipX, tipY, GROUND, 2.5f)
        disc(HUB_X, HUB_Y, 22f, GROUND)
        stroke(SCALE, 5f)
        canvas.drawCircle(HUB_X, HUB_Y, 15f, paint)

        if (panel.turbo != 0) turbo(panel.boost / 1000f)

        write(LCD, NeedForSpeedGauges.gear(panel.gear), DIAL_WIDTH - 24f, 236f, 112f, if (over) RED else BLUE, RIGHT)
        write(BOLD, if (panel.miles != 0) "MPH" else "KM/H", DIAL_WIDTH - 24f, 270f, 30f, LIGHT, RIGHT)
        write(LCD, "${panel.speed}", DIAL_WIDTH - 24f, DIAL_HEIGHT - 16f, 100f, BLUE, RIGHT, width = 200f)
    }

    /** The small dial of the turbo, from the least pressure to the most. */
    private fun Pen.turbo(pressure: Float) {
        val x = 62f
        val y = DIAL_HEIGHT - 62f
        fill(PLATE)
        canvas.drawCircle(x, y, 60f, paint)
        for (i in 0..8) line(dialX(i / 8f, 56f, x), dialY(i / 8f, 56f, y), dialX(i / 8f, 44f, x), dialY(i / 8f, 44f, y), if (i == 0 || i == 8) RED else SCALE, 4f)
        val at = ((pressure + 1) / 2).coerceIn(0f, 1f)
        line(x, y, dialX(at, 46f, x), dialY(at, 46f, y), LIGHT, 7f)
        disc(x, y, 10f, SCALE)
        write(BOLD, "Turbo", x + 16f, y + 58f, 26f, LIGHT)
    }

    companion object {
        /** How the game writes a place after its number. */
        fun ordinal(n: Int): String = when {
            n % 100 in 11..13 -> "th"
            n % 10 == 1 -> "st"
            n % 10 == 2 -> "nd"
            n % 10 == 3 -> "rd"
            else -> "th"
        }

        /** A time as the game writes it, which has 0 for a lap that is not there yet. */
        fun time(ms: Int): String = ms.coerceAtLeast(0).let { String.format(Locale.ROOT, "%d:%02d.%02d", it / 60000, it / 1000 % 60, it % 1000 / 10) }

        /** Less than 0 for one ahead. */
        fun gap(ms: Int): String = NeedForSpeedGauges.gap(ms)

        // The fonts, as NeedForSpeedUnderground.cpp makes pictures of them.
        val TEXTS = RoadLettering("letters", RoadLettering.CHARACTERS, 12, 80, 112, top = 16, base = 80, gap = 4, space = 26)
        val BOLD = RoadLettering("bold", RoadLettering.CHARACTERS, 12, 88, 100, top = 10, base = 74, gap = 2, space = 24)
        val LCD = RoadLettering("digits", RoadLettering.DIGITS, 6, 112, 152, top = 4, base = 148, gap = 8, space = 40)

        private const val RADIAN = 0.017453292f

        private const val GROUND = 0xff06151c.toInt()
        private const val STRIPE = 0xff081a23.toInt()
        private const val PLATE = 0xff0c2734.toInt()
        private const val EDGES = 0xff3d6f8c.toInt()
        private const val OWN = 0xff1c5876.toInt()
        private const val TEXT = 0xffe4ecff.toInt()
        private const val LIGHT = 0xffa9c0f5.toInt()
        private const val BLUE = 0xff35a2e4.toInt()
        private const val SCALE = 0xff7cc4f2.toInt()
        private const val DIM = 0xff7f9db0.toInt()
        private const val RIVAL = 0xff2f86ff.toInt()
        private const val ORANGE = 0xffff7a1e.toInt()
        private const val GOLD = 0xffffd23c.toInt()
        private const val RED = 0xffe03a35.toInt()
        private const val GREEN = 0xff1da32a.toInt()
        private const val LIME = 0xff6bea5a.toInt()
        private const val DARK_GREEN = 0xff0f3a20.toInt()

        private const val EDGE = 20f
        private const val GAP = 14f
        private const val LEFT = 24f
        private const val MAP_WIDTH = 744f

        /** The course's name above the map, and the hint below it. */
        private const val HEAD = 62f
        private const val FOOT = 52f
        private const val COLUMN = LEFT + MAP_WIDTH + 18f
        private const val WIDTH = 1280f - 24f - COLUMN

        private const val DIAL_WIDTH = 470f
        private const val DIAL_HEIGHT = 372f
        private const val HUB_X = 262f
        private const val HUB_Y = 190f
        private const val RADIUS = 172f
    }
}
