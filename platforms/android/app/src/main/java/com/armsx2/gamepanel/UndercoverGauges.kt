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
 * Need for Speed: Undercover: the game's own map of its three cities, with the course of a race and everybody on it, and beside it
 * its display in the same shapes: slanted grey bands with orange titles, the bar of a pursuit, and the round dial with its needle.
 */
internal class UndercoverGauges : GameGauges() {
    private val roads = object : RoadMap(BLUE, FAINT) {
        override fun waits(sign: RoadSign) = false

        override fun Pen.under(x: Float, y: Float, k: Float, larger: Float) {
            pictures.numbers("course")?.let { course(it, x, y, k, larger) }
            val places = pictures.numbers("places")
            for (i in 0 until (places?.size ?: 0) / 4) {
                val number = places!![i * 4 + 2].toInt()
                val color = places[i * 4 + 3].toInt() or (255 shl 24)
                if (number >= 0) sign(number, x + places[i * 4] * k, y - places[i * 4 + 1] * k, 30f * larger, color)
            }
        }

        /** The roads of a course and, once it is known, its finish, which the first row is for. */
        private fun Pen.course(course: FloatArray, x: Float, y: Float, k: Float, larger: Float) {
            path.rewind()
            for (i in 1 until course.size / 4) {
                path.moveTo(x + course[i * 4] * k, y - course[i * 4 + 1] * k)
                path.lineTo(x + course[i * 4 + 2] * k, y - course[i * 4 + 3] * k)
            }
            for ((color, width) in listOf(GROUND to 11f, YELLOW to 7f)) {
                stroke(color, width * larger)
                paint.strokeCap = Paint.Cap.ROUND
                canvas.drawPath(path, paint)
            }
            if (course[3] > 0) {
                val finishX = x + course[0] * k
                val finishY = y - course[1] * k
                turned(finishX, finishY, course[2].toInt()) { sign(FINISH, finishX, finishY, 42f * larger, RED) }
            }
        }

        override fun Pen.mark(sign: RoadSign, x: Float, y: Float, radius: Float) {
            val (number, size) = when (sign.kind) {
                RoadMark.Checkpoint -> CHECKPOINT to 42f
                RoadMark.Roadblock -> ROADBLOCK to 36f
                else -> CAR to 38f
            }
            turned(x, y, sign.heading) { sign(number, x, y, size, sign.color) }
        }

        override fun Pen.arrow(x: Float, y: Float, degrees: Float, color: Int) {
            // The ring that the game has around him as well.
            stroke(GROUND, 8f)
            canvas.drawCircle(x, y, 32f, paint)
            stroke(ORANGE, 3f)
            canvas.drawCircle(x, y, 32f, paint)
            turned(x, y, degrees.toInt()) { sign(CAR, x, y, 56f, color) }
        }
    }

    override val changing get() = 3 * GamePanelNative.DISC_PART shl 1

    override fun painted(v: GamePanelFrame) = v[Field.Painted]

    override fun stays(name: String) = name == "signs" || name == "letters" || name == "titles"

    override fun draws(pictures: Pictures): Set<Item> = setOfNotNull(
        Item.Map.takeIf { "city" in pictures }, Item.Speed, Item.Rank, Item.Lap, Item.Times, Item.Wanted, Item.Heat,
    )

    override val bar = BarColours(GROUND, TEXT, ORANGE)

    override fun Pen.ground() = canvas.drawColor(GROUND)

    override fun Pen.draw(v: GamePanelFrame) {
        map(v)
        praise(v)
        var y = at(EDGE)
        val time = if (RaceText.shows(v, RaceText.CLOCK)) v[Field.LapTime] else if (v[Field.Chase] != 0) v[Field.ChaseTime] else -1
        if (time >= 0) y = clock(NeedForSpeedGauges.time(time), y)
        y = race(v, y)
        if (v[Field.Chase] != 0) y = chase(v, y)
        if (v[Field.Heat] > 0) y = heat(v, y)
        // The dial gets the room that is left.
        val lower = at(800f - EDGE)
        val size = (lower - y - 8f).coerceAtMost(WIDTH - 16f)
        dial(v, COLUMN + WIDTH / 2, lower - size / 2, size / 2)
    }

    // ---- Shapes of the game ------------------------------------------------------------------------------------------

    /** A picture from the sheet with the game's signs, in one colour on its own dark shape. */
    private fun Pen.sign(number: Int, x: Float, y: Float, size: Float, color: Int): Boolean {
        fun part(at: Int, color: Int): Boolean {
            val left = at % 8 * CELL
            val top = at / 8 * CELL
            return pictures.part(canvas, "signs", left, top, left + CELL, top + CELL, x - size / 2, y - size / 2, size, size, color)
        }
        if (part(SIGNS + number, GROUND)) return part(number, color)
        disc(x, y, size * .3f, GROUND)
        disc(x, y, size * .22f, color)
        return false
    }

    private fun Pen.turned(x: Float, y: Float, degrees: Int, draw: () -> Unit) {
        canvas.save()
        canvas.rotate(degrees.coerceAtLeast(0).toFloat(), x, y)
        draw()
        canvas.restore()
    }

    /** A band with slanted ends, each as far in below as [left] and [right] say. */
    private fun Pen.band(x: Float, y: Float, w: Float, h: Float, color: Int, left: Float, right: Float) {
        path.rewind()
        path.moveTo(x + left.coerceAtMost(0f) * -1, y)
        path.lineTo(x + w - right.coerceAtMost(0f) * -1, y)
        path.lineTo(x + w - right.coerceAtLeast(0f), y + h)
        path.lineTo(x + left.coerceAtLeast(0f), y + h)
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    // ---- The map -----------------------------------------------------------------------------------------------------

    private fun Pen.map(v: GamePanelFrame) {
        val y = at(EDGE)
        val h = at(800f - EDGE) - y
        if (v[Field.Scene] == 0) {
            write(TEXTS, "No map", LEFT + MAP_WIDTH / 2, y + h / 2 + 16f, 44f, DIM, CENTER)
            return
        }
        val signs = List(v[Field.Nearby]) { RoadSign(v, it) }
        with(roads) { views(v, signs, LEFT, y, MAP_WIDTH, h, MAP_WIDTH * 3.6f) }
        onTap(LEFT, y, MAP_WIDTH, h) { roads.turn() }
        write(TEXTS, I18n.get("secondScreen.gauges.tapZoom"), LEFT + 14f, y + h - 18f, 34f, DIM)
    }

    /** What he has just done well and the points for it. The game writes it beside its dial, for a second or two. */
    private fun Pen.praise(v: GamePanelFrame) {
        val text = (0 until v[Field.Board]).joinToString("") { v.text(RoadRacer.AT + it * RoadRacer.SIZE, 4) }
        if (text.isBlank()) return
        val y = at(EDGE)
        band(LEFT, y, MAP_WIDTH, 68f, GREY, 40f, 40f)
        write(TITLES, text, LEFT + MAP_WIDTH / 2, y + 50f, 46f, ORANGE, CENTER, width = MAP_WIDTH - 110f)
    }

    // ---- The race and the police -------------------------------------------------------------------------------------

    private fun Pen.clock(time: String, y: Float): Float {
        band(COLUMN, y, WIDTH, 76f, GREY, 44f, 44f)
        sign(TIMER, COLUMN + 92f, y + 38f, 64f, TEXT)
        write(TEXTS, time, COLUMN + WIDTH - 66f, y + 62f, 72f, TEXT, RIGHT, width = WIDTH - 200f)
        return y + 90f
    }

    /** His place, and below it the laps, the gates or how far he has come, or what the police would get for him. */
    private fun Pen.race(v: GamePanelFrame, from: Float): Float {
        var y = from
        if (RaceText.shows(v, RaceText.RANK)) {
            band(COLUMN + 60f, y, WIDTH - 60f, 96f, GREY, -60f, 0f)
            write(TITLES, "${v[Field.Rank]}/${v[Field.Cars]}", COLUMN + WIDTH - 16f, y + 77f, 96f, ORANGE, RIGHT)
            y += 108f
        }
        val way = when {
            v[Field.Gates] > 0 && v[Field.Gate] <= v[Field.Gates] -> "CHECKPOINT ${v[Field.Gate]}/${v[Field.Gates]}"
            RaceText.shows(v, RaceText.LAP) && v[Field.Laps] == 0 -> "LAP ${v[Field.Lap]}"
            RaceText.shows(v, RaceText.LAP) -> "LAP ${v[Field.Lap]}/${v[Field.Laps]}"
            v[Field.Covered] >= 0 -> "COMPLETE ${v[Field.Covered]}%"
            else -> ""
        }
        val bounty = if (v[Field.Money] >= 0) "Bounty ${String.format(Locale.ROOT, "%,d", v[Field.Money])}" else ""
        val driven = if (v[Field.Driven] > 0) String.format(Locale.ROOT, if (v[Field.Miles] != 0) "%,dft" else "%,dm", v[Field.Driven]) else ""
        for (line in listOf(way, driven, bounty)) {
            if (line.isEmpty()) continue
            band(COLUMN, y, WIDTH, 60f, GREY, -36f, 0f)
            write(TITLES, line, COLUMN + WIDTH - 16f, y + 45f, 44f, ORANGE, RIGHT, width = WIDTH - 60f)
            y += 72f
        }
        return y
    }

    /** What the police are doing: how many of them there are, and whether they are about to have him or to lose him. */
    private fun Pen.chase(v: GamePanelFrame, from: Float): Float {
        var y = from + 4f
        sign(COPS, COLUMN + 40f, y + 32f, 76f, TEXT)
        write(TEXTS, "${v[Field.Police]}", COLUMN + 92f, y + 56f, 64f, TEXT)
        sign(WRECKED, COLUMN + WIDTH - 40f, y + 32f, 76f, TEXT)
        write(TEXTS, "${v[Field.Wrecked]}", COLUMN + WIDTH - 92f, y + 56f, 64f, TEXT, RIGHT)
        y += 76f
        val h = 58f
        if (v[Field.Chase] == RoadChase.Cooldown.ordinal) {
            band(COLUMN, y, WIDTH, h, GREY, 30f, 30f)
            canvas.save()
            canvas.clipRect(COLUMN, y, COLUMN + WIDTH * v[Field.Hidden] / 1000f, y + h)
            band(COLUMN, y, WIDTH, h, DARK_BLUE, 30f, 30f)
            canvas.restore()
            write(TEXTS, "Cooldown", COLUMN + WIDTH / 2, y + 46f, 50f, TEXT, CENTER)
        } else {
            // From the middle to the left as they get him, first yellow and then red, and to the right as he gets away.
            val caught = v[Field.Caught] / 1000f
            val middle = COLUMN + WIDTH / 2
            val end = middle - WIDTH / 2 * caught
            band(COLUMN, y, WIDTH, h, GREY, 30f, 30f)
            canvas.save()
            canvas.clipRect(minOf(middle, end), y, maxOf(middle, end), y + h)
            if (caught != 0f) band(COLUMN, y, WIDTH, h, if (caught > 0) caughtColour(caught) else GREEN, 30f, 30f)
            canvas.restore()
            write(TEXTS, "Busted", COLUMN + 42f, y + 46f, 50f, TEXT)
            write(TEXTS, "Evade", COLUMN + WIDTH - 42f, y + 46f, 50f, TEXT, RIGHT)
        }
        y += h + 12f
        if (v[Field.Backup] > 0) {
            write(TEXTS, "Backup", COLUMN + 6f, y + 42f, 48f, ORANGE)
            write(TEXTS, NeedForSpeedGauges.time(v[Field.Backup]), COLUMN + WIDTH - 6f, y + 42f, 52f, ORANGE, RIGHT)
            y += 56f
        }
        return y
    }

    private fun caughtColour(caught: Float) = 0xfff01e14.toInt() + ((200 * (1 - caught)).toInt() shl 8)

    /** How much the police want him: the whole steps beside the flame, and how much of the next one there is. */
    private fun Pen.heat(v: GamePanelFrame, y: Float): Float {
        sign(FLAME, COLUMN + 36f, y + 34f, 76f, RED)
        val w = if (v[Field.Heat] < 1000) 0f else write(TITLES, "x${v[Field.Heat] / 1000}", COLUMN + 76f, y + 54f, 60f, RED)
        val left = COLUMN + 96f + w
        band(left, y + 14f, COLUMN + WIDTH - left, 38f, DARK_RED, 14f, 14f)
        canvas.save()
        canvas.clipRect(left, y, left + (COLUMN + WIDTH - left) * (v[Field.Heat] % 1000) / 1000f, y + 60f)
        band(left, y + 14f, COLUMN + WIDTH - left, 38f, RED, 14f, 14f)
        canvas.restore()
        return y + 72f
    }

    // ---- The dial ----------------------------------------------------------------------------------------------------

    /** From [from] to [to] degrees with the clock, where 0 is on the right. */
    private fun Pen.arc(x: Float, y: Float, radius: Float, from: Float, to: Float, color: Int, width: Float) {
        val steps = (kotlin.math.abs(to - from) / 3).toInt() + 1
        path.rewind()
        for (i in 0..steps) {
            val a = (from + (to - from) * i / steps) * RADIANS
            if (i == 0) path.moveTo(x + radius * cos(a), y + radius * sin(a)) else path.lineTo(x + radius * cos(a), y + radius * sin(a))
        }
        stroke(color, width)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    /**
     * The scale goes from the lower left to the lower right and has no numbers. On its left rim is the nitrous, and on its right one the
     * speedbreaker, both full from below. Above them is how far he is to the next factor for good driving.
     */
    private fun Pen.dial(v: GamePanelFrame, x: Float, y: Float, radius: Float) {
        disc(x, y, radius * .87f, PLATE)
        disc(x, y, radius * .62f, INNER)
        for (i in 0..20) {
            val a = (START + STEP * i / 2) * RADIANS
            val inner = if (i % 2 == 0) .68f else .74f
            line(
                x + radius * inner * cos(a), y + radius * inner * sin(a), x + radius * .82f * cos(a), y + radius * .82f * sin(a),
                if (i > 15) RED_TICK else TEXT, if (i % 2 == 0) 6f else 4f,
            )
        }
        for ((from, to, value) in listOf(Triple(118f, 196f, v[Field.Nitrous]), Triple(62f, -16f, v[Field.SlowMotion]))) {
            arc(x, y, radius * .93f, from, to, if (value < 0) GREY else DARK_BLUE, radius * .1f)
            if (value > 0) arc(x, y, radius * .93f, from, from + (to - from) * value / 1000f, BLUE, radius * .1f)
        }
        if (v[Field.Factor] > 0) {
            arc(x, y, radius * .93f, SKILL, SKILL + SKILL_WIDTH, GREY, radius * .1f)
            val skill = SKILL_WIDTH * v[Field.Experience] / v[Field.ExperienceCap].coerceAtLeast(1)
            if (skill > 0) arc(x, y, radius * .93f, SKILL, SKILL + skill, ORANGE, radius * .1f)
            val factor = String.format(Locale.ROOT, "x%.1f", v[Field.Factor] / 2f)
            write(TITLES, factor, x + (radius * 1.25f).coerceAtMost(WIDTH / 2), y - radius * .84f, (radius * .2f).coerceAtLeast(40f), ORANGE, RIGHT)
        }

        val revs = (v[Field.Revs].toFloat() / v[Field.DialEnd].coerceAtLeast(1)).coerceIn(0f, 1f)
        val a = (START + STEP * 10 * revs) * RADIANS
        val dx = cos(a)
        val dy = sin(a)
        for ((color, width) in listOf(NEEDLE_RIM to radius * .075f, NEEDLE to radius * .035f)) {
            line(x - dx * radius * .1f, y - dy * radius * .1f, x + dx * radius * .76f, y + dy * radius * .76f, color, width)
        }
        disc(x, y, radius * .07f, HUB)

        // Over the needle, so that it hides none of them.
        write(TEXTS, NeedForSpeedGauges.gear(v[Field.Gear]), x, y - radius * .24f, radius * .34f, TEXT, CENTER)
        write(TEXTS, "${v[Field.Speed]}", x, y + radius * .44f, radius * .5f, TEXT, CENTER)
        write(TEXTS, if (v[Field.Miles] != 0) "mph" else "km/h", x, y + radius * .76f, radius * .27f, TEXT, CENTER)
    }

    companion object {
        // The fonts, as NeedForSpeedUndercover.cpp makes pictures of them.
        val TEXTS = RoadLettering("letters", RoadLettering.CHARACTERS, 12, 96, 104, top = 16, base = 76, gap = 6, space = 24)

        /** Its 1 is half as wide as the other digits, and the game sets it as close to them as they are to each other. */
        val TITLES = RoadLettering("titles", RoadLettering.CHARACTERS, 12, 96, 84, top = 12, base = 66, gap = 6, space = 24, loose = true)

        // The signs, in the order of its list.
        private const val CELL = 96
        private const val SIGNS = 18
        private const val CAR = 0
        private const val CHECKPOINT = 8
        private const val FINISH = 9
        private const val ROADBLOCK = 10
        private const val FLAME = 14
        private const val TIMER = 15
        private const val COPS = 16
        private const val WRECKED = 17

        private const val GROUND = 0xff080f16.toInt()
        private const val FAINT = 0x90080f16.toInt()
        private const val TEXT = 0xffe8ecf0.toInt()
        private const val DIM = 0xffa0b0bc.toInt()
        private const val GREY = 0xff36454f.toInt()
        private const val PLATE = 0xff2c4256.toInt()
        private const val INNER = 0xff3d5a72.toInt()
        private const val ORANGE = 0xffffb400.toInt()
        private const val YELLOW = 0xfff5f050.toInt()
        private const val BLUE = 0xff28a0e6.toInt()
        private const val DARK_BLUE = 0xff1c4666.toInt()
        private const val RED = 0xfff01e14.toInt()
        private const val RED_TICK = 0xffff5a3c.toInt()
        private const val DARK_RED = 0xff541a18.toInt()
        private const val GREEN = 0xff64b414.toInt()
        private const val NEEDLE = 0xffffaa1e.toInt()
        private const val NEEDLE_RIM = 0xffc8280a.toInt()
        private const val HUB = 0xff2a2010.toInt()

        /** Where the scale begins, and how far one of its ten parts goes, in degrees with the clock from the right. */
        private const val START = 157.5f
        private const val STEP = 22.5f

        /** Where the arc for the factor begins, and how far it goes when it is full. */
        private const val SKILL = 203f
        private const val SKILL_WIDTH = 125f
        private const val RADIANS = .017453292f

        private const val EDGE = 20f
        private const val LEFT = 24f
        private const val MAP_WIDTH = 744f
        private const val COLUMN = LEFT + MAP_WIDTH + 20f
        private const val WIDTH = 1280f - 24f - COLUMN
    }
}
