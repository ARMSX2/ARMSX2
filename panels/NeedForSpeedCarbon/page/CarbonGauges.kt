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
 * Need for Speed: Carbon: the city with its districts, the course of a race and what the game marks there, and beside it the game's
 * own display in its shapes: bars and rows that end in an arrow, and the dial that is a part of a circle around the speed.
 */
internal class CarbonGauges : GameGauges() {
    private val roads = object : RoadMap(TEAL, FAINT) {
        override fun waits(sign: RoadSign) = false

        override fun Pen.under(view: MapView, larger: Float) {
            pictures.numbers("course")?.let { course(it, view, larger) }
            val places = pictures.numbers("places")
            for (i in 0 until (places?.size ?: 0) / 4) {
                val number = places!![i * 4 + 2].toInt()
                val color = places[i * 4 + 3].toInt() or (255 shl 24)
                if (number >= 0) sign(number, view.across(places[i * 4], places[i * 4 + 1]), view.down(places[i * 4], places[i * 4 + 1]), 30f * larger, color)
            }
        }

        /** The roads of a course and, once it is known, its finish, which the first row is for. */
        private fun Pen.course(course: FloatArray, view: MapView, larger: Float) {
            path.rewind()
            for (i in 4 until course.size / 4 * 4 step 4) {
                path.moveTo(view.across(course[i], course[i + 1]), view.down(course[i], course[i + 1]))
                path.lineTo(view.across(course[i + 2], course[i + 3]), view.down(course[i + 2], course[i + 3]))
            }
            for ((color, width) in listOf(GROUND to 11f, YELLOW to 7f)) {
                stroke(color, width * larger)
                paint.strokeCap = Paint.Cap.ROUND
                canvas.drawPath(path, paint)
            }
            if (course[3] > 0) {
                val finishX = view.across(course[0], course[1])
                val finishY = view.down(course[0], course[1])
                rotated(course[2] + view.turn, finishX, finishY) { sign(FINISH, finishX, finishY, 42f * larger, RED_LINE) }
            }
        }

        override fun Pen.mark(sign: RoadSign, x: Float, y: Float, radius: Float, degrees: Float) {
            val (number, size) = when (sign.kind) {
                RoadMark.Checkpoint -> CHECKPOINT to 42f
                RoadMark.Roadblock -> ROADBLOCK to 36f
                else -> CAR to 38f
            }
            rotated(degrees, x, y) { sign(number, x, y, size, sign.color) }
        }

        override fun Pen.arrow(x: Float, y: Float, degrees: Float, color: Int) {
            // The ring that the game has around him as well.
            stroke(GROUND, 9f)
            canvas.drawCircle(x, y, 32f, paint)
            stroke(TEAL, 4f)
            canvas.drawCircle(x, y, 32f, paint)
            rotated(degrees, x, y) { sign(CAR, x, y, 56f, color) }
        }
    }

    override val changing get() = 3 * GamePanelNative.DISC_PART shl 1

    override fun painted(v: GamePanelFrame) = NeedForSpeedCarbonFrame(v).painted

    override fun stays(name: String) = name == "signs" || name == "instruments" || name == "crew" || name == "letters" || name == "digits"

    override fun draws(pictures: Pictures): Set<Item> = setOfNotNull(
        Item.Map.takeIf { "city" in pictures }, Item.Speed, Item.Rank, Item.Lap, Item.Times, Item.Wanted, Item.Heat, Item.Crew,
    )

    override val bar = BarColours(GROUND, TEXT, TEAL)

    override fun Pen.ground() = canvas.drawColor(GROUND)

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = NeedForSpeedCarbonFrame(v)
        map(v)
        val upper = at(EDGE)
        val lower = at(800f - EDGE)
        val dial = grow(DIAL_HEIGHT, DIAL_HEIGHT + 60f)
        dial(v, lower - dial)
        var y = upper
        val racing = panel.shown != 0
        if (panel.chase != 0) y = chase(v, y, !racing)
        y = race(v, y)
        if (panel.heat > 0) y = heat(v, y)
        // With the police behind him in a race there is only room for his own place.
        when {
            panel.board > 0 && panel.chase != 0 -> row("POSITION", "${panel.rank}", "${panel.cars}", y)
            panel.board > 0 -> table(v, y, lower - dial - GAP)
            else -> legend(v, y, lower - dial - GAP)
        }
    }

    // ---- Shapes of the game ------------------------------------------------------------------------------------------

    /** A picture from one of the sheets with the game's signs, in one colour on its own dark shape. */
    private fun Pen.sign(number: Int, x: Float, y: Float, size: Float, color: Int, sheet: String = "signs", count: Int = SIGNS, cell: Int = 96): Boolean {
        fun part(at: Int, color: Int): Boolean {
            val left = at % 8 * cell
            val top = at / 8 * cell
            return pictures.part(canvas, sheet, left, top, left + cell, top + cell, x - size / 2, y - size / 2, size, size, color)
        }
        if (part(count + number, GROUND)) return part(number, color)
        disc(x, y, size * .3f, GROUND)
        disc(x, y, size * .22f, color)
        return false
    }

    private fun Pen.instrument(number: Int, x: Float, y: Float, size: Float, color: Int) = sign(number, x, y, size, color, "instruments", INSTRUMENTS)

    /** A band that ends in an arrow on the left or on the right. */
    private fun Pen.band(x: Float, y: Float, w: Float, h: Float, color: Int, toLeft: Boolean = false) {
        val tip = h * .42f
        path.rewind()
        if (toLeft) {
            path.moveTo(x, y + h / 2)
            path.lineTo(x + tip, y)
            path.lineTo(x + w, y)
            path.lineTo(x + w, y + h)
            path.lineTo(x + tip, y + h)
        } else {
            path.moveTo(x + w, y + h / 2)
            path.lineTo(x + w - tip, y)
            path.lineTo(x, y)
            path.lineTo(x, y + h)
            path.lineTo(x + w - tip, y + h)
        }
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    /** A bar that is full up to its arrow on the left. */
    private fun Pen.bar(x: Float, y: Float, w: Float, h: Float, part: Float, color: Int, empty: Int) {
        band(x, y, w, h, empty, toLeft = true)
        val full = w * part.coerceIn(0f, 1f)
        if (full > h * .42f) band(x + w - full, y, full, h, color, toLeft = true)
        else if (full > 0) box(x + w - full, y, full, h, color, 0f)
    }

    // ---- The map -----------------------------------------------------------------------------------------------------

    private fun Pen.map(v: GamePanelFrame) {
        val panel = NeedForSpeedCarbonFrame(v)
        val y = at(EDGE)
        val h = at(800f - EDGE) - y
        if (panel.scene == 0) {
            write(TEXTS, "NO MAP", LEFT + MAP_WIDTH / 2, y + h / 2 + 16f, 44f, DIM, CENTER)
            return
        }
        val signs = List(panel.nearby) { RoadSign(v, it) }
        with(roads) { views(v, signs, LEFT, y, MAP_WIDTH, h, MAP_WIDTH * 2.6f) }
        // The dots that the game has around its own.
        fill(DARK_TEAL)
        var x = LEFT + 5f
        while (x < LEFT + MAP_WIDTH) {
            canvas.drawRect(x, y, x + 7f, y + 4f, paint)
            canvas.drawRect(x, y + h - 4f, x + 7f, y + h, paint)
            x += 14f
        }
        onTap(LEFT, y, MAP_WIDTH, h) { roads.turn() }
        write(TEXTS, I18n.get("secondScreen.gauges.tapZoom"), LEFT + 14f, y + h - 18f, 32f, DIM)
    }

    // ---- The race and the police -------------------------------------------------------------------------------------

    /** A stopwatch and the time, and below them the laps or the gates or how far he has come. Returns where they end. */
    private fun Pen.race(v: GamePanelFrame, from: Float): Float {
        val panel = NeedForSpeedCarbonFrame(v)
        var y = from
        if (RaceText.shows(v, RaceText.CLOCK)) y = large(TIMER, NeedForSpeedGauges.time(panel.lapTime), y)
        if (RaceText.shows(v, RaceText.POINTS)) y = large(POINTS, number(panel.score), y)
        val (name, value, of) = when {
            panel.gates > 0 -> Triple(if (RaceText.shows(v, RaceText.SPEEDS)) "SPEEDTRAP" else "CHECKPOINT", "${panel.gate}", "${panel.gates}")
            RaceText.shows(v, RaceText.LAP) -> Triple("LAP", "${panel.lap}", "${panel.laps}")
            panel.covered >= 0 -> Triple("COMPLETE", "${panel.covered}%", "")
            else -> return y
        }
        y = row(name, value, of, y + 4f)
        dots(y)
        return y + 18f
    }

    /** A name on a grey band, and after it how far he is, and of how many. */
    private fun Pen.row(name: String, value: String, of: String, y: Float): Float {
        band(COLUMN + 60f, y, 256f, 50f, GREY)
        write(TEXTS, name, COLUMN + 286f, y + 41f, 44f, GROUND, RIGHT, width = 214f)
        if (of.isEmpty()) {
            write(TEXTS, value, COLUMN + WIDTH, y + 46f, 58f, TEAL, RIGHT)
        } else {
            val w = write(TEXTS, of, COLUMN + WIDTH, y + 46f, 58f, TEXT, RIGHT)
            write(TEXTS, "$value:", COLUMN + WIDTH - w.coerceAtLeast(28f) - 14f, y + 46f, 58f, TEAL, RIGHT)
        }
        return y + 66f
    }

    private fun Pen.large(sign: Int, value: String, y: Float): Float {
        band(COLUMN + 4f, y + 6f, 96f, 52f, DARK_TEAL)
        instrument(sign, COLUMN + 38f, y + 32f, 72f, TEAL)
        write(TEXTS, value, COLUMN + WIDTH, y + 58f, 80f, TEAL, RIGHT, width = WIDTH - 120f)
        return y + 74f
    }

    /** A number with its unit, and a long one without it, for the name has to fit beside it. */
    private fun with(value: Int, unit: String) = if (value < 1000) "$value $unit" else number(value)

    private fun number(value: Int) = String.format(Locale.ROOT, "%,d", value)

    private fun Pen.dots(y: Float) {
        fill(TEAL)
        var x = COLUMN
        while (x < COLUMN + WIDTH) {
            canvas.drawRect(x, y, x + 7f, y + 5f, paint)
            x += 13f
        }
    }

    /**
     * The drivers by their places, as the game writes them: the own row and the one of his crew on a band, and beside the number the
     * time to him, his points, or the sum of his speeds.
     */
    private fun Pen.table(v: GamePanelFrame, y: Float, end: Float) {
        val rows = NeedForSpeedCarbonFrame(v).board
        val h = ((end - y) / rows).coerceAtMost(66f)
        val size = (h * .84f).coerceAtMost(46f)
        for (i in 0 until rows) {
            val racer = RoadRacer(v, i)
            val top = y + i * h
            val color = if (racer.own) TEAL else if (racer.crew) GREEN else TEXT
            if (racer.own || racer.crew) band(COLUMN, top + 3f, WIDTH - 50f, h - 6f, if (racer.own) DARK_TEAL else DARK_GREEN, toLeft = true)
            val base = top + h / 2 + size * .36f
            write(TEXTS, "${i + 1}", COLUMN + WIDTH, base, size, color, RIGHT)
            val gap = racer.gap
            val beside = when {
                gap == null -> "OUT"
                RaceText.shows(v, RaceText.POINTS) -> with(gap, "PTS")
                RaceText.shows(v, RaceText.SPEEDS) -> with(gap, unit(v))
                racer.own -> ""
                else -> NeedForSpeedGauges.gap(gap)
            }
            val wide = if (beside.isEmpty()) 0f else write(TEXTS, beside, COLUMN + WIDTH - 58f, base, size, color, RIGHT)
            write(TEXTS, racer.name, COLUMN + 34f, base, size, color, width = WIDTH - 58f - 34f - wide - 14f)
        }
    }

    /** What the police are doing: since when, how many of them, and whether they are about to have him or to lose him. */
    private fun Pen.chase(v: GamePanelFrame, from: Float, withTime: Boolean): Float {
        val panel = NeedForSpeedCarbonFrame(v)
        var y = if (withTime) large(TIMER, NeedForSpeedGauges.time(panel.chaseTime), from) + 6f else from
        val h = 60f
        instrument(COPS, COLUMN + 34f, y + h / 2, 72f, TEAL)
        band(COLUMN + 76f, y + 5f, 140f, h - 10f, GREY_BAR)
        write(TEXTS, "${panel.police}", COLUMN + 138f, y + 49f, 56f, TEAL, CENTER, width = 96f)
        instrument(WRECKED, COLUMN + WIDTH - 34f, y + h / 2, 72f, TEAL)
        band(COLUMN + WIDTH - 216f, y + 5f, 140f, h - 10f, GREY_BAR, toLeft = true)
        write(TEXTS, "${panel.wrecked}", COLUMN + WIDTH - 138f, y + 49f, 56f, TEAL, CENTER, width = 96f)
        y += h + 16f
        if (panel.chase == RoadChase.Cooldown.ordinal) {
            bar(COLUMN, y, WIDTH, 36f, panel.hidden / 1000f, TEAL, DARK_TEAL)
            write(TEXTS, "COOLDOWN", COLUMN + WIDTH, y + 78f, 46f, TEAL, RIGHT)
        } else {
            // Red on the left when they are about to have him, and green on the right when he is about to be gone.
            val caught = panel.caught / 1000f
            val middle = COLUMN + WIDTH / 2
            val half = WIDTH / 2 - 28f
            band(COLUMN, y, half, 36f, DARK_RED, toLeft = true)
            band(COLUMN + WIDTH - half, y, half, 36f, DARK_GREEN)
            box(middle - 24f, y, 48f, 36f, DARK_YELLOW, 0f)
            if (caught > 0) part(COLUMN, y, half, caught, RED, toLeft = true)
            if (caught < 0) part(COLUMN + WIDTH - half, y, half, -caught, GREEN, toLeft = false)
            write(TEXTS, "BUSTED", COLUMN + 2f, y + 78f, 46f, if (caught > 0) RED else DIM)
            write(TEXTS, "EVADE", COLUMN + WIDTH - 2f, y + 78f, 46f, if (caught < 0) GREEN else DIM, RIGHT)
        }
        y += 92f
        if (panel.backup > 0) {
            write(TEXTS, "BACKUP", COLUMN + 2f, y + 42f, 46f, ORANGE)
            write(TEXTS, NeedForSpeedGauges.time(panel.backup), COLUMN + WIDTH, y + 42f, 52f, ORANGE, RIGHT)
            y += 56f
        }
        return y
    }

    /** The part of a band that is lit, from its flat end to its arrow. */
    private fun Pen.part(x: Float, y: Float, w: Float, part: Float, color: Int, toLeft: Boolean) {
        canvas.save()
        val lit = w * part
        if (toLeft) canvas.clipRect(x + w - lit, y, x + w, y + 36f) else canvas.clipRect(x, y, x + lit, y + 36f)
        band(x, y, w, 36f, color, toLeft)
        canvas.restore()
    }

    /** How much the police want him: the whole steps beside the flame, and how much of the next one there is. */
    private fun Pen.heat(v: GamePanelFrame, y: Float): Float {
        val panel = NeedForSpeedCarbonFrame(v)
        val steps = panel.heat / 1000
        sign(FLAME, COLUMN + 30f, y + 32f, 72f, TEAL)
        val w = write(TEXTS, "x$steps", COLUMN + 64f, y + 52f, 54f, TEAL)
        band(COLUMN + 84f + w, y + 14f, WIDTH - 84f - w, 36f, DARK_TEAL)
        val part = panel.heat % 1000 / 1000f
        canvas.save()
        canvas.clipRect(COLUMN + 84f + w, y, COLUMN + 84f + w + (WIDTH - 84f - w) * part, y + 60f)
        band(COLUMN + 84f + w, y + 14f, WIDTH - 84f - w, 36f, TEAL)
        canvas.restore()
        return y + 74f
    }

    /** What there is on the map, while there is room for it. */
    private fun Pen.legend(v: GamePanelFrame, from: Float, end: Float) {
        val panel = NeedForSpeedCarbonFrame(v)
        var y = from
        if (panel.money >= 0) {
            write(TEXTS, "CASH", COLUMN + 6f, y + 48f, 42f, DIM)
            write(TEXTS, number(panel.money), COLUMN + WIDTH, y + 52f, 58f, TEAL, RIGHT, width = WIDTH - 130f)
            y += 68f
            dots(y)
            y += 18f
        }
        val places = pictures.numbers("places") ?: return
        val counts = HashMap<Long, Int>()
        for (i in 0 until places.size / 4) {
            val number = places[i * 4 + 2].toInt()
            if (number >= 0) counts.merge(number.toLong() shl 32 or places[i * 4 + 3].toLong(), 1, Int::plus)
        }
        val rows = counts.entries.filter { (it.key shr 32).toInt() < NAMES.size }.sortedByDescending { it.value }
        val h = if (rows.isEmpty()) 0f else ((end - y) / rows.size).coerceAtMost(62f)
        if (h < 40f) return
        rows.forEachIndexed { i, (key, count) ->
            val number = (key shr 32).toInt()
            val color = (key and 0xffffff).toInt() or (255 shl 24)
            val middle = y + i * h + h / 2
            sign(number, COLUMN + 30f, middle, 52f, color)
            write(TEXTS, NAMES[number], COLUMN + 68f, middle + 15f, 42f, TEXT, width = 300f)
            write(TEXTS, "$count", COLUMN + WIDTH, middle + 15f, 44f, color, RIGHT)
        }
    }

    // ---- The dial ----------------------------------------------------------------------------------------------------

    private fun unit(v: GamePanelFrame) = if (NeedForSpeedCarbonFrame(v).miles != 0) "MPH" else "KM/H"

    private fun Pen.arc(x: Float, y: Float, radius: Float, from: Float, to: Float, color: Int, width: Float) {
        if (to <= from) return
        val steps = ((to - from) * 40).toInt() + 1
        path.rewind()
        for (i in 0..steps) {
            val a = angle(from + (to - from) * i / steps)
            val px = x + radius * cos(a)
            val py = y + radius * sin(a)
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        stroke(color, width)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    /** The scale begins below and ends on the right. */
    private fun angle(at: Float) = (71f - 77f * at) * .017453292f

    private fun Pen.dial(v: GamePanelFrame, top: Float) {
        val panel = NeedForSpeedCarbonFrame(v)
        val h = at(800f - EDGE) - top
        val end = panel.dialEnd.coerceAtLeast(1000)
        val revs = (panel.revs.toFloat() / end).coerceIn(0f, 1f)
        val red = (panel.redLine.toFloat() / end).coerceIn(0f, 1f)
        val over = revs >= red
        val x = COLUMN + 228f
        val y = top + h - 200f
        // From teal to a warm grey as the revs rise, as in the game, and red beyond the line.
        val warm = ((revs / red.coerceAtLeast(.1f) - .6f) / .4f).coerceIn(0f, 1f)
        arc(x, y, RADIUS, 0f, red, DARK_TEAL, 32f)
        arc(x, y, RADIUS, red, 1f, DARK_RED, 32f)
        arc(x, y, RADIUS, 0f, minOf(revs, red), mix(TEAL, SAND, warm), 32f)
        arc(x, y, RADIUS, red, revs, RED, 32f)
        for (i in 1..end / 1000) {
            val a = angle(i * 1000f / end)
            if (i % 2 == 0) {
                write(TEXTS, "$i", x + (RADIUS + 44f) * cos(a), y + (RADIUS + 44f) * sin(a) + 13f, 38f, if (i * 1000 >= panel.redLine) RED else TEAL, CENTER)
            }
            disc(x + (RADIUS + 23f) * cos(a), y + (RADIUS + 23f) * sin(a), 3.5f, TEAL)
        }

        // The bars, each in front of its sign. What he cannot use now is dark, as in the game.
        for ((i, icon, value) in listOf(Triple(0, BOTTLE, panel.nitrous), Triple(1, WATCH, panel.slowMotion))) {
            val middle = top + 26f + i * 56f
            bar(COLUMN + 4f, middle - 13f, 236f, 26f, value / 1000f, TEAL, if (value < 0) GREY_BAR else DARK_TEAL)
            instrument(icon, COLUMN + 278f, middle, 68f, if (value < 0) GREY else TEAL)
        }
        if (panel.crew >= 0) {
            val middle = top + 26f + 2 * 56f
            bar(COLUMN + 4f, middle - 13f, 236f, 26f, panel.crew / 1000f, GREEN, DARK_GREEN)
            sign(panel.wingman - 1, COLUMN + 278f, middle, 60f, GREEN, "crew", 3, 128)
        }

        val base = top + h - 44f
        write(TEXTS, NeedForSpeedGauges.gear(panel.gear), COLUMN + 30f, base, 58f, if (over) RED else TEAL, RIGHT)
        instrument(COG, COLUMN + 56f, base - 21f, 56f, if (over) RED else TEAL)
        // The places that the number does not need have a dark 8, as in the game.
        val speed = "${panel.speed}"
        val wide = write(NUMBERS, speed, COLUMN + 264f, base, 96f, TEXT, RIGHT)
        write(NUMBERS, "888".drop(speed.length), COLUMN + 264f - wide - 10f, base, 96f, SHADOW, RIGHT)
        write(TEXTS, unit(v), COLUMN + 174f, base + 42f, 42f, DIM, CENTER)
    }

    private fun mix(a: Int, b: Int, part: Float): Int {
        fun channel(shift: Int) = ((a ushr shift and 255) + ((b ushr shift and 255) - (a ushr shift and 255)) * part).toInt() shl shift
        return (255 shl 24) or channel(16) or channel(8) or channel(0)
    }

    companion object {
        // The fonts, as NeedForSpeedCarbon.cpp makes pictures of them.
        val TEXTS = RoadLettering("letters", RoadLettering.CHARACTERS, 12, 80, 96, top = 3, base = 60, gap = 6, space = 22)
        val NUMBERS = RoadLettering("digits", RoadLettering.CHARACTERS, 12, 120, 136, top = 15, base = 96, gap = 12, space = 40)

        // The signs, in the order of its lists.
        private const val SIGNS = 17
        private const val CAR = 0
        private const val CHECKPOINT = 10
        private const val FINISH = 11
        private const val ROADBLOCK = 12
        private const val FLAME = 16
        private const val INSTRUMENTS = 7
        private const val BOTTLE = 0
        private const val WATCH = 1
        private const val COG = 2
        private const val COPS = 3
        private const val WRECKED = 4
        private const val TIMER = 5
        private const val POINTS = 6
        private val NAMES = arrayOf(
            "", "OPEN RACES", "RACES WON", "BOSS RACES", "BOSSES BEATEN", "RACE WARS", "RACE WARS WON", "CAR LOTS", "SAFE HOUSES", "CHOP SHOPS",
        )

        private const val GROUND = 0xff061418.toInt()
        private const val FAINT = 0x90061418.toInt()
        private const val TEXT = 0xffe6f0ee.toInt()
        private const val DIM = 0xff8fa5a5.toInt()
        private const val GREY = 0xff8a9494.toInt()
        private const val GREY_BAR = 0xff333f42.toInt()
        private const val SHADOW = 0xff1d2b2f.toInt()
        private const val TEAL = 0xff50f0f0.toInt()
        private const val DARK_TEAL = 0xff1c5654.toInt()
        private const val SAND = 0xffc9ab74.toInt()
        private const val GREEN = 0xff9bff41.toInt()
        private const val DARK_GREEN = 0xff2f5414.toInt()
        private const val YELLOW = 0xfffff03c.toInt()
        private const val DARK_YELLOW = 0xff6b5c10.toInt()
        private const val ORANGE = 0xfff29010.toInt()
        private const val RED = 0xffff5a3c.toInt()
        private const val RED_LINE = 0xffe0140a.toInt()
        private const val DARK_RED = 0xff5a1f14.toInt()

        private const val EDGE = 20f
        private const val GAP = 16f
        private const val LEFT = 24f
        private const val MAP_WIDTH = 744f
        private const val COLUMN = LEFT + MAP_WIDTH + 20f
        private const val WIDTH = 1280f - 24f - COLUMN
        private const val DIAL_HEIGHT = 330f
        private const val RADIUS = 180f
    }
}
