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
 * Midnight Club 3: the city with what waits for him there, or the course of a race with everybody on it, and beside it the game's own
 * dials, what his car can do, and his place in the race. The look is that of the map in the game's own menu.
 */
internal class MidnightClubGauges : GameGauges() {
    private val roads = object : RoadMap(GREEN) {
        override fun waits(sign: RoadSign) = true

        override fun Pen.under(view: MapView, larger: Float) {
            val places = pictures.numbers("places")
            for (i in 0 until (places?.size ?: 0) / 4) {
                val x = view.across(places!![i * 4], places[i * 4 + 1])
                val y = view.down(places[i * 4], places[i * 4 + 1])
                place(places[i * 4 + 2].toInt(), places[i * 4 + 3] > 0, x, y, 34f * larger)
            }
            val course = pictures.numbers("course") ?: return
            for (i in course.size / 4 - 1 downTo 0) {
                val x = view.across(course[i * 4], course[i * 4 + 1])
                val y = view.down(course[i * 4], course[i * 4 + 1])
                checkpoint(i, course[i * 4 + 2] > 0, x, y, larger)
            }
        }

        override fun Pen.mark(sign: RoadSign, x: Float, y: Float, radius: Float, degrees: Float) {
            if (sign.kind == RoadMark.Checkpoint) return // the target, which has a ring
            if (sign.kind == RoadMark.Police) disc(x, y, 25f, POLICE_BLUE)
            triangle(x, y, degrees, 17f, sign.color)
        }

        override fun Pen.arrow(x: Float, y: Float, degrees: Float, color: Int) {
            triangle(x, y, degrees, 23f, color)
        }
    }

    /** The reading that is being drawn, for the checkpoints. */
    private var reading: GamePanelFrame? = null

    /**
     * A checkpoint in the game's colours. In a race that goes through them in their order its own map has only the next one and the one
     * after it, so the others are here only once he has been there. In the frenzy it has all of them.
     */
    private fun Pen.checkpoint(number: Int, finish: Boolean, x: Float, y: Float, larger: Float) {
        val v = reading ?: return
        val inOrder = MidnightClub3Frame(v).event !in 4..6
        if (inOrder && number > MidnightClub3Frame(v).gate + 1 && MidnightClub3Frame(v).lap < 2 && MidnightClub3Frame(v).event != FRENZY) return
        val behind = when {
            inOrder -> number < MidnightClub3Frame(v).gate
            number < 32 -> MidnightClub3Frame(v).beaten ushr number and 1 != 0
            else -> MidnightClub3Frame(v).unexplored ushr number - 32 and 1 != 0
        }
        val (radius, color) = when {
            behind -> 7f to PASSED
            finish -> 14f to RED
            !inOrder || number == MidnightClub3Frame(v).gate -> 14f to ORANGE
            number == MidnightClub3Frame(v).gate + 1 -> 11f to ORANGE
            else -> 8f to YELLOW
        }
        disc(x, y, (radius + 4f) * larger, Pen.BLACK)
        disc(x, y, radius * larger, color)
    }

    /** Whether the map shows what is near the player and not all of it. */
    private var near = false

    /** The places, the course and the city change while he plays, and the two dials with the car. */
    override val changing get() = 31 * GamePanelNative.DISC_PART shl 1

    override fun painted(v: GamePanelFrame) = MidnightClub3Frame(v).painted

    override fun stays(name: String) = name == "signs" || name == "letters" || name == "digits"

    override fun draws(pictures: Pictures): Set<Item> = setOfNotNull(
        Item.Map.takeIf { "city" in pictures }, Item.Speed.takeIf { "speedometer" in pictures && "tachometer" in pictures },
        Item.Health, Item.Rank, Item.Lap, Item.Times,
    )

    override val bar = BarColours(GROUND, TEXT, GOLD)

    override fun Pen.ground() = canvas.drawColor(GROUND)

    override fun Pen.draw(v: GamePanelFrame) {
        map(v)
        val lower = at(800f - EDGE)
        val dials = grow(DIALS, DIALS + 34f)
        dials(v, lower - dials, dials)
        val gauges = gauges(v)
        val bars = lower - dials - GAP - gauges.size * BAR
        gauges.forEachIndexed { i, gauge -> bar(gauge, bars + i * BAR) }
        val upper = at(EDGE)
        if (MidnightClub3Frame(v).shown != 0) race(v, upper, bars - GAP) else city(v, upper, bars - GAP)
    }

    // ---- Shapes of the game ------------------------------------------------------------------------------------------

    /** The game's sign for a place: MidnightClubPlace. Races are plain dots there as well. */
    private fun Pen.place(kind: Int, own: Boolean, x: Float, y: Float, size: Float) {
        when (kind) {
            CITY_RACE -> {
                disc(x, y, size * .36f, Pen.BLACK)
                disc(x, y, size * .28f, RED)
            }
            HOOKMAN -> triangle(x, y, 0f, size * .5f, BLUE)
            else -> {
                val cell = if (kind == CLUB_RACE) (if (own) 3 else 4) else kind - GARAGE
                val s = size * if (kind == CLUB_RACE) 1.1f else 1.3f
                pictures.part(canvas, "signs", cell * SIGN, 0, (cell + 1) * SIGN, SIGN, x - s / 2, y - s / 2, s, s)
            }
        }
    }

    /** The arrow that the game has for every car on its map. */
    private fun Pen.triangle(x: Float, y: Float, degrees: Float, radius: Float, color: Int) = rotated(degrees, x, y) {
        path.rewind()
        path.moveTo(x, y - radius * 1.25f)
        path.lineTo(x + radius * .85f, y + radius)
        path.lineTo(x, y + radius * .62f)
        path.lineTo(x - radius * .85f, y + radius)
        path.close()
        stroke(Pen.BLACK, radius * .42f)
        paint.strokeJoin = Paint.Join.ROUND
        canvas.drawPath(path, paint)
        fill(color)
        canvas.drawPath(path, paint)
    }

    /** A title as in the game's menus: a light block, and gold letters on black with dark stripes. */
    private fun Pen.title(text: String, y: Float): Float {
        box(COLUMN, y, WIDTH, TITLE, Pen.BLACK, 0f)
        stripes(COLUMN, y, WIDTH, TITLE, STRIPE)
        box(COLUMN, y, 34f, TITLE, STEEL, 0f)
        write(TEXTS, text, COLUMN + 50f, y + TITLE - 15f, 56f, GOLD, width = WIDTH - 60f)
        return y + TITLE + 12f
    }

    private fun Pen.stripes(x: Float, y: Float, w: Float, h: Float, color: Int) {
        canvas.save()
        canvas.clipRect(x, y, x + w, y + h)
        fill(color)
        var from = x - h
        while (from < x + w) {
            path.rewind()
            path.moveTo(from, y + h)
            path.lineTo(from + h, y)
            path.lineTo(from + h + 34f, y)
            path.lineTo(from + 34f, y + h)
            path.close()
            canvas.drawPath(path, paint)
            from += 78f
        }
        canvas.restore()
    }

    private fun number(value: Int) = String.format(Locale.ROOT, "%,d", value)

    // ---- The map -----------------------------------------------------------------------------------------------------

    /** All of the course with some room around it, or none in a race without checkpoints. It does not move while they drive. */
    private fun Pen.course(): RoadCourse? {
        val course = pictures.numbers("course") ?: return null
        val east = (0 until course.size / 4).map { course[it * 4] }
        val north = (0 until course.size / 4).map { course[it * 4 + 1] }
        val least = RoadSign.MAP * .11f
        val acrossHalf = ((east.max() - east.min()) / 2 + RoadSign.MAP * .035f).coerceAtLeast(least)
        val upHalf = ((north.max() - north.min()) / 2 + RoadSign.MAP * .035f).coerceAtLeast(least)
        val middle = (east.min() + east.max()) / 2
        val between = (north.min() + north.max()) / 2
        return RoadCourse(middle - acrossHalf, between - upHalf, middle + acrossHalf, between + upHalf)
    }

    private fun Pen.map(v: GamePanelFrame) {
        val panel = MidnightClub3Frame(v)
        reading = v
        val y = at(EDGE)
        val h = at(800f - EDGE) - y
        box(LEFT, y, MAP_WIDTH, h, MAP_GROUND, 0f)
        stripes(LEFT, y, MAP_WIDTH, h, MAP_STRIPE)
        if (panel.scene == 0) {
            write(TEXTS, "NO MAP", LEFT + MAP_WIDTH / 2, y + h / 2 + 16f, 44f, DIM, CENTER)
        } else {
            val signs = List(panel.nearby) { RoadSign(v, it) }
            val course = if (near) null else course()
            with(roads) {
                if (course != null) {
                    val size = RoadSign.MAP * minOf(MAP_WIDTH / (course.east - course.west), h / (course.north - course.south))
                    map(v, signs, LEFT, y, MAP_WIDTH, h, size, 1.2f, around = course)
                } else {
                    map(v, signs, LEFT, y, MAP_WIDTH, h, if (near) NEAR else MAP_WIDTH, if (near) 1.45f else 1f, if (near) 1.3f else 1f)
                }
            }
        }
        stroke(FRAME, 4f)
        canvas.drawRect(LEFT + 2f, y + 2f, LEFT + MAP_WIDTH - 2f, y + h - 2f, paint)
        val hint = I18n.get("secondScreen.gauges.tapZoom")
        box(LEFT + 4f, y + h - 50f, pictures.width(TEXTS.sheet, hint) * 32f * RoadLettering.CAPITALS / (TEXTS.base - TEXTS.top) + 28f, 46f, HINT_GROUND, 0f)
        write(TEXTS, hint, LEFT + 18f, y + h - 16f, 32f, DIM)
        onTap(LEFT, y, MAP_WIDTH, h) { near = !near }
    }

    // ---- The race, and the city between races ------------------------------------------------------------------------

    /** What the menu of the game says about the city: what he has, and what each of the signs on the map stands for. */
    private fun Pen.city(v: GamePanelFrame, from: Float, end: Float) {
        val panel = MidnightClub3Frame(v)
        var y = title(CITIES.getOrElse(panel.scene - 1) { "" }, from)
        if (panel.money >= 0) {
            write(TEXTS, "CASH", COLUMN + 4f, y + 38f, 40f, LABEL)
            write(TEXTS, number(panel.money), COLUMN + WIDTH, y + 40f, 50f, TEXT, RIGHT, width = WIDTH - 180f)
            y += 58f
        }
        if (panel.chase != 0) y = police(v, y)
        val places = pictures.numbers("places") ?: return
        val counts = (0 until places.size / 4).groupingBy { places[it * 4 + 2].toInt() }.eachCount()
        val rows = NAMES.indices.filter { (counts[it] ?: 0) > 0 }
        val h = if (rows.isEmpty()) return else ((end - y) / rows.size).coerceAtMost(54f)
        if (h < 30f) return
        rows.forEachIndexed { i, kind ->
            val middle = y + i * h + h / 2
            place(kind, true, COLUMN + 24f, middle, 32f)
            write(TEXTS, NAMES[kind], COLUMN + 58f, middle + 13f, 36f, TEXT, width = 320f)
            write(TEXTS, "${counts[kind]}", COLUMN + WIDTH, middle + 13f, 38f, GOLD, RIGHT)
        }
    }

    private fun Pen.police(v: GamePanelFrame, y: Float): Float {
        box(COLUMN, y, WIDTH / 2, 50f, POLICE_RED, 0f)
        box(COLUMN + WIDTH / 2, y, WIDTH / 2, 50f, POLICE_BLUE, 0f)
        write(TEXTS, "POLICE", COLUMN + 16f, y + 40f, 44f, Pen.INK)
        write(TEXTS, "${MidnightClub3Frame(v).police}", COLUMN + WIDTH - 16f, y + 40f, 44f, Pen.INK, RIGHT)
        return y + 60f
    }

    private fun Pen.race(v: GamePanelFrame, from: Float, end: Float) {
        val panel = MidnightClub3Frame(v)
        var y = from
        if (RaceText.shows(v, RaceText.RANK)) {
            val w = write(DIGITS, "${panel.rank}", COLUMN + 4f, y + 68f, 90f, GOLD)
            write(TEXTS, "/${panel.cars}", COLUMN + 16f + w, y + 68f, 52f, TEXT)
        }
        val (name, value) = when {
            RaceText.shows(v, RaceText.LAP) -> "LAP" to "${panel.lap}/${panel.laps}"
            panel.gates > 0 -> "CHECKPOINT" to "${panel.gate}/${panel.gates}"
            else -> "" to ""
        }
        write(TEXTS, name, COLUMN + WIDTH, y + 26f, 34f, LABEL, RIGHT)
        write(TEXTS, value, COLUMN + WIDTH, y + 70f, 52f, TEXT, RIGHT)
        y += 84f
        val left = panel.timeLeft
        if (panel.goldTime > 0) {
            laps(v, y, end)
            return
        }
        if (left < 0 && RaceText.shows(v, RaceText.LAP)) {
            // This lap's on the left and the race's on the right, as in the game.
            write(TEXTS, "LAP TIME", COLUMN + 4f, y + 20f, 30f, LABEL)
            write(TEXTS, "TIME", COLUMN + WIDTH, y + 20f, 30f, LABEL, RIGHT)
            write(TEXTS, clock(panel.lastLap), COLUMN + 4f, y + 58f, 46f, TEXT, width = WIDTH / 2 - 16f)
            write(TEXTS, clock(panel.lapTime), COLUMN + WIDTH, y + 58f, 46f, TEXT, RIGHT, width = WIDTH / 2 - 16f)
            y += 72f
        } else {
            write(TEXTS, if (left >= 0) "TIME LEFT" else "TIME", COLUMN + 4f, y + 38f, 34f, LABEL)
            write(TEXTS, clock(if (left >= 0) left else panel.lapTime), COLUMN + WIDTH, y + 40f, 48f, if (left in 0..9999) RED else TEXT, RIGHT)
            y += 56f
        }
        if (panel.chase != 0) y = police(v, y)
        table(v, y, end)
    }

    /** The time to beat, and that of each lap: green when it is less, and red when it is more, as in the game. */
    private fun Pen.laps(v: GamePanelFrame, from: Float, end: Float) {
        val panel = MidnightClub3Frame(v)
        val target = panel.goldTime
        write(TEXTS, "TARGET", COLUMN + 4f, from + 38f, 32f, LABEL)
        write(TEXTS, clock(target), COLUMN + WIDTH, from + 40f, 46f, GOLD, RIGHT)
        val y = from + 62f
        val laps = panel.laps.coerceIn(1, 5)
        val h = ((end - y) / laps).coerceAtMost(54f)
        for (i in 0 until laps) {
            val time = panel.lapHistory(i)
            val base = y + i * h + h / 2 + 15f
            if (i == panel.lap - 1) box(COLUMN, y + i * h + 2f, WIDTH, h - 4f, STEEL, 0f)
            write(TEXTS, "LAP ${i + 1}", COLUMN + 14f, base, 36f, LABEL)
            write(TEXTS, clock(time), COLUMN + WIDTH - 8f, base, 42f, if (time == 0) DIM else if (time > target) RED else if (i < panel.lap - 1) GREEN else TEXT, RIGHT)
        }
    }

    /** As the game writes it. */
    private fun clock(ms: Int) =
        if (ms < 0) "-:--:--" else String.format(Locale.ROOT, "%d:%02d:%02d", ms / 60000, ms / 1000 % 60, ms / 10 % 100)

    /** Everybody by their places. */
    private fun Pen.table(v: GamePanelFrame, y: Float, end: Float) {
        val rows = MidnightClub3Frame(v).board
        if (rows == 0) return
        val h = ((end - y) / rows).coerceAtMost(66f)
        if (h < 25f) return
        val size = h.coerceIn(32f, 52f)
        for (i in 0 until rows) {
            val racer = RoadRacer(v, i)
            val at = y + i * h
            if (racer.own) box(COLUMN, at + 2f, WIDTH, h - 4f, STEEL, 0f)
            val base = at + h / 2 + size * .36f
            val color = if (racer.own) GOLD else TEXT
            write(TEXTS, "${i + 1}", COLUMN + 46f, base, size, if (racer.own) GOLD else LABEL, RIGHT)
            write(TEXTS, racer.name.uppercase(Locale.ROOT), COLUMN + 72f, base, size, color, width = WIDTH - 82f)
        }
    }

    // ---- The car -----------------------------------------------------------------------------------------------------

    private class Gauge(val name: String, val parts: Int, val full: Float, val color: Int)

    /** What helps him on: each as full as the arc that the game has for it. */
    private fun gauges(v: GamePanelFrame) = buildList {
        val panel = MidnightClub3Frame(v)
        val bottles = panel.magazine
        if (bottles > 0) add(Gauge("NITROUS", bottles, (panel.clip + panel.nitrous / 1000f) / bottles, BLUE))
        add(Gauge(if (panel.turbo != 0) "BURNOUT" else "SLIPSTREAM", 1, panel.boost / 1000f, TEXT))
        // While he uses one it is what is left of that, and else how much there is of the next one.
        val used = panel.raging
        val more = (if (used > 0) used - 1 else panel.adrenaline) / 1000f
        SPECIALS.getOrNull(panel.style - 1)?.let { add(Gauge(it, KEPT, (panel.special + more) / KEPT, if (used > 0) ORANGE else GOLD)) }
    }

    private fun Pen.bar(gauge: Gauge, y: Float) {
        write(TEXTS, gauge.name, COLUMN + 4f, y + 30f, 28f, LABEL, width = BAR_LEFT - 10f)
        val w = (WIDTH - BAR_LEFT + 6f) / gauge.parts
        for (i in 0 until gauge.parts) {
            val x = COLUMN + BAR_LEFT + i * w
            box(x, y + 8f, w - 6f, 24f, EMPTY, 0f)
            val lit = (gauge.full * gauge.parts - i).coerceIn(0f, 1f)
            if (lit > 0) box(x, y + 8f, (w - 6f) * lit, 24f, gauge.color, 0f)
        }
    }

    /** The game's dials with their needles, and the speed as a number as well. */
    private fun Pen.dials(v: GamePanelFrame, top: Float, h: Float) {
        val panel = MidnightClub3Frame(v)
        val large = h - 16f
        val small = minOf(h - 116f, WIDTH - large + 10f)
        val x = COLUMN - 6f
        dial("speedometer", SPEED_FACE, x, top + 16f, large, panel.speed.toFloat() / panel.dial.coerceAtLeast(1))
        damage(x + large / 2, top + 16f + large / 2, large * .485f, (100 - panel.condition) / 100f)
        val right = COLUMN + WIDTH
        dial("tachometer", REVS_FACE, right - small + 4f, top, small, panel.revs.toFloat() / panel.dialEnd.coerceAtLeast(1))
        // The gear on its own small plate between the two. The game has its digits in the picture of the revs.
        val plate = 84f
        val gearX = COLUMN + large - 10f
        val gearY = top + small - 18f
        pictures.part(canvas, "tachometer", 0, 0, 160, 160, gearX, gearY, plate, plate)
        val cell = when (panel.gear) {
            0 -> 0
            GEAR_NEUTRAL -> 1
            else -> panel.gear + 1
        }
        val left = 172 + cell % 4 * 84
        val upper = cell / 4 * 76
        pictures.part(canvas, "tachometer", left, upper, left + 84, upper + 76, gearX + plate * .22f, gearY + plate * .25f, plate * .56f, plate * .5f, TEXT)
        val base = top + h - 6f
        write(TEXTS, "${panel.speed}", right, base, 74f, TEXT, RIGHT, width = small)
        write(TEXTS, if (panel.miles != 0) "MPH" else "KM/H", right, base - 62f, 32f, LABEL, RIGHT)
    }

    /** How much of the car is broken, on the rim of the dial as in the game: from its lower end around the left side. */
    private fun Pen.damage(x: Float, y: Float, radius: Float, part: Float) {
        if (part <= 0) return
        val steps = (part * 40).toInt() + 1
        path.rewind()
        for (i in 0..steps) {
            val angle = (90f + 250f * part * i / steps) * .017453292f
            val px = x + radius * cos(angle)
            val py = y + radius * sin(angle)
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        stroke(RED, 13f)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    /** Where a dial and its needle are in their picture, and where the needle turns, all in the picture's pixels. */
    private class Face(
        val x: Int, val y: Int, val size: Int, val centerX: Float, val centerY: Float, val from: Float, val to: Float,
        val needleX: Int, val needleY: Int, val needleWidth: Int, val needleHeight: Int, val pivotX: Float, val pivotY: Float,
    )

    private fun Pen.dial(name: String, face: Face, x: Float, y: Float, size: Float, part: Float) {
        val k = size / face.size
        if (!pictures.part(canvas, name, face.x, face.y, face.x + face.size, face.y + face.size, x, y, size, size)) return
        val centerX = x + (face.centerX - face.x) * k
        val centerY = y + (face.centerY - face.y) * k
        canvas.save()
        canvas.rotate(face.from + (face.to - face.from) * part.coerceIn(0f, 1.05f), centerX, centerY)
        pictures.part(
            canvas, name, face.needleX, face.needleY, face.needleX + face.needleWidth, face.needleY + face.needleHeight,
            centerX - (face.pivotX - face.needleX) * k, centerY - (face.pivotY - face.needleY) * k, face.needleWidth * k, face.needleHeight * k,
        )
        canvas.restore()
    }

    companion object {
        // The fonts, as MidnightClub3.cpp makes pictures of them.
        val TEXTS = RoadLettering("letters", RoadLettering.CHARACTERS, 12, 138, 102, top = 3, base = 69, gap = 9, space = 30)
        val DIGITS = RoadLettering("digits", "0123456789", 5, 168, 90, top = 0, base = 87, gap = 6, space = 40)

        // MidnightClubPlace, in its order.
        private const val CITY_RACE = 0
        private const val HOOKMAN = 1
        private const val CLUB_RACE = 2
        private const val GARAGE = 3
        private val NAMES = arrayOf("CITY RACES", "RACERS", "CLUB RACES", "GARAGE", "TOURNAMENTS", "MOVERS")
        private val CITIES = arrayOf("SAN DIEGO", "ATLANTA", "DETROIT", "TOKYO")
        private val SPECIALS = arrayOf("ZONE", "AGRO", "ROAR")

        /** The kind of race that lasts as long as the time that the checkpoints bring. */
        private const val FRENZY = 18

        /** How many of the special move he can keep. */
        private const val KEPT = 5

        /** How wide a cell of the picture with the signs is. */
        private const val SIGN = 96
        private const val GEAR_NEUTRAL = -1

        // Four times as large as the game's own pictures.
        private val SPEED_FACE = Face(0, 80, 432, 208f, 312f, -130f, 119f, 452, 312, 36, 200, 472f, 464f)
        private val REVS_FACE = Face(0, 192, 320, 156f, 372f, -131f, 103.5f, 424, 360, 32, 132, 440f, 452f)

        private const val GROUND = 0xff0c0e11.toInt()
        private const val HINT_GROUND = 0xc00c0e11.toInt()
        private const val STRIPE = 0xff1b2028.toInt()
        private const val MAP_GROUND = 0xff2a2d31.toInt()
        private const val MAP_STRIPE = 0xff232529.toInt()
        private const val FRAME = 0xffb9c0c8.toInt()
        private const val STEEL = 0xff3d4a6b.toInt()
        private const val LABEL = 0xff8fa3d0.toInt()
        private const val TEXT = 0xffeef0f2.toInt()
        private const val DIM = 0xffa2a8b0.toInt()
        private const val EMPTY = 0xff2b3038.toInt()
        private const val GOLD = 0xfff8c818.toInt()
        private const val ORANGE = 0xffff8a25.toInt()
        private const val GREEN = 0xff52ff00.toInt()
        private const val YELLOW = 0xffd8d060.toInt()
        private const val PASSED = 0xff6a7078.toInt()
        private const val BLUE = 0xff66d0f0.toInt()
        private const val RED = 0xffff3400.toInt()
        private const val POLICE_RED = 0xffb0201a.toInt()
        private const val POLICE_BLUE = 0xff2a2ae0.toInt()

        private const val EDGE = 20f
        private const val GAP = 14f
        private const val LEFT = 24f
        private const val MAP_WIDTH = 744f
        private const val NEAR = MAP_WIDTH * 2.6f
        private const val COLUMN = LEFT + MAP_WIDTH + 20f
        private const val WIDTH = 1280f - 24f - COLUMN
        private const val TITLE = 62f
        private const val DIALS = 286f
        private const val BAR = 40f
        private const val BAR_LEFT = 232f
    }
}
