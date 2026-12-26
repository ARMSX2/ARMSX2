// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.cos
import kotlin.math.min
import kotlin.math.sin

/**
 * Stuntman: the poster and the name of the scene with the clock of the take, how much of the scene is done and how much is needed,
 * all of its stunts with the signs that the game has shown for them, and below them the dial, the sign for what comes next and the
 * car with its damage. The driving games have their laps, gates or tokens in place of the stunts.
 */
internal class StuntmanGauges : GameGauges() {
    override fun stays(name: String): Boolean = name != "poster"

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Clock, Item.Speed, Item.Energy, Item.Score, Item.Lap)

    override val bar = BarColours(GROUND, TEXT, GOLD)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        // The poster is made for a screen of 4 to 3, and only shines through here. It goes on from the panel's bar to the page.
        val h = (right - left) * 7 / 8
        if (picture("poster", (left + right) / 2 - h * 2 / 3, 360f - h / 2, h * 4 / 3, h)) box(left, top, right - left, bottom - top, SHADE, 0f)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val y0 = at(18f)
        val y1 = at(782f)
        val head = grow(196f, 262f)
        // In an arena that the player has built the game counts nothing, and the car has all of the room.
        val plain = v[Field.StuntmanStunts] == 0 && v[Field.Event] == 0
        val foot = if (plain) y1 - y0 - head - GAP else grow(262f, 350f)
        title(v, y0, head)
        val y = y0 + head + GAP
        val h = y1 - foot - GAP - y
        if (v[Field.StuntmanStunts] > 0) stunts(v, y, h) else if (!plain) counts(v, y, h)
        val low = y1 - foot
        val damage = v[Field.Shown] and DAMAGE != 0
        val car = if (damage) CAR + GAP else 0f
        // Only a film has signs.
        val signs = if (v[Field.StuntmanStunts] > 0) EDGE - LEFT - DIAL - GAP - car else 0f
        dial(v, LEFT, low, if (signs > 0) DIAL else EDGE - LEFT - car, foot)
        if (signs > 0) sign(v, LEFT + DIAL + GAP, low, signs, foot)
        if (damage) car(v, EDGE - CAR, low, CAR, foot)
    }

    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float) = box(x, y, w, h, PLATE, 6f)

    // ---- The scene -----------------------------------------------------------------------------------------------------

    private fun Pen.title(v: GamePanelFrame, y: Float, h: Float) {
        plate(LEFT, y, EDGE - LEFT, h)
        val wide = h * 4 / 3
        val there = picture("poster", LEFT, y, wide, h)
        val x = if (there) LEFT + wide + 28f else LEFT + 28f
        val room = EDGE - 24f - x
        val name = v.text(NAME_AT, NAME_SIZE).uppercase()
        val poster = v[Field.Scene]
        val number = v[Field.Level]
        val above = when {
            poster in FILMS.indices && !there -> "${FILMS[poster]}  -  SCENE $number"
            poster in FILMS.indices -> "SCENE $number"
            poster in SHOWS -> "ARENA SHOW $number"
            poster == GAMES -> "DRIVING GAMES"
            else -> ""
        }
        val below = when {
            name.isNotEmpty() -> name
            poster == GAMES -> listOf("STUNT TEST", "PRECISION TEST", "SPEED TEST").getOrElse(v[Field.Event] - 1) { "TEST" } + " $number"
            else -> "STUNT CONSTRUCTOR"
        }
        write(LETTERS, above, x, y + h * .22f, 46f * tall, GOLD, width = room)
        write(LETTERS, below, x, y + h * .56f, 80f * tall, TEXT, width = room)
        val base = y + h - 22f
        val size = h * .36f
        var at = x
        if (v[Field.Shown] and CLOCK != 0) {
            at += write(LETTERS, "TC", x, base, size, DIM) + 18f
            at += write(CLOCKS, time(v[Field.LapTime] / 10), at, base, size, TEXT) + 50f
        }
        // What counts down has the game's colours: white, yellow below ten seconds and red below four.
        if (v[Field.Shown] and COUNTDOWN != 0) {
            val left = v[Field.TimeLeft]
            val color = if (left < 400) RED else if (left < 1000) YELLOW else TEXT
            write(CLOCKS, "%02d:%02d".format(Locale.ROOT, left / 100 % 100, left % 100), EDGE - 24f, base, size, color, RIGHT, EDGE - 24f - at)
        }
    }

    // ---- The stunts ----------------------------------------------------------------------------------------------------

    private fun Pen.stunts(v: GamePanelFrame, y: Float, h: Float) {
        plate(LEFT, y, EDGE - LEFT, h)
        val stunts = List(v[Field.StuntmanStunts].coerceAtMost(STUNTS)) { Stunt(v.values[Field.Points.ordinal + it]) }
        val x = LEFT + 20f
        val room = EDGE - 20f - x
        val score = v[Field.Score]
        val needed = v[Field.StuntmanNeeded]
        val line = grow(66f, 84f)
        val base = y + line
        val large = line * 1.1f
        val wide = write(LETTERS, "$score%", x, base, large, if (score >= needed) GREEN else TEXT)
        write(LETTERS, "DONE", x + maxOf(wide, large * 1.1f) + 16f, base, 40f, DIM)
        write(LETTERS, "$needed%", EDGE - 20f, base, large, GOLD, RIGHT)
        write(LETTERS, "NEEDED", EDGE - 20f - large * 1.95f, base, 40f, DIM, RIGHT)

        // The game's own two bars: above what is still to be had, and below what is reached, with a mark at what is needed.
        val bars = base + 14f
        val high = grow(24f, 32f)
        box(x - 4f, bars, room + 8f, 2 * high + 12f, FRAME, 0f)
        box(x, bars + 4f, room, high, EMPTY, 0f)
        box(x, bars + 8f + high, room, high, EMPTY, 0f)
        var from = 0
        for (stunt in stunts) {
            if (stunt.state != DONE) box(x + room * from / 100, bars + 4f, room * stunt.share / 100 - 3f, high, stunt.color, 0f)
            from += stunt.share
        }
        box(x, bars + 8f + high, room * score.coerceIn(0, 100) / 100, high, GREEN, 0f)
        for (mark in MARKS) box(x + room * mark / 100 - 1.5f, bars + 8f + high, 3f, high, FRAME, 0f)
        box(x + room * needed / 100 - 6f, bars + 8f + high, 12f, high, FRAME, 0f)

        // Each stunt with its sign, once the game has shown that.
        val top = bars + 2 * high + 26f
        val rows = if (stunts.size > ROW) 2 else 1
        val columns = maxOf((stunts.size + rows - 1) / rows, 6)
        val w = (room + 8f) / columns
        val tile = (y + h - 14f - top - (rows - 1) * 8f) / rows
        stunts.forEachIndexed { i, stunt ->
            val left = x + i % columns * w
            val over = top + i / columns * (tile + 8f)
            box(left, over, w - 8f, tile, if (stunt.state == 0) EMPTY else stunt.dark, 6f)
            if (stunt.state != 0) box(left, over + tile - 6f, w - 8f, 6f, stunt.color, 0f)
            val share = "${stunt.share}%"
            val color = if (stunt.state == 0) DIM else TEXT
            val middle = left + (w - 8f) / 2
            // A low tile has its sign beside the number.
            if (tile < 100f) {
                val side = min(tile - 14f, (w - 8f) / 2 - 8f)
                val known = stunt.icon >= 0 && picture(stunt, middle - side - 4f, over + (tile - 6f - side) / 2, side)
                write(LETTERS, share, if (known) middle + 4f else middle, over + tile / 2 + 11f, 36f, color, if (known) Paint.Align.LEFT else CENTER, (w - 16f) / if (known) 2 else 1)
            } else {
                val text = min(42f * tall, tile * .32f)
                val side = min(w - 16f, tile - text - 16f)
                val known = stunt.icon >= 0 && picture(stunt, middle - side / 2, over + 6f, side)
                write(LETTERS, share, middle, if (known) over + tile - 14f else over + tile / 2 + text * .36f, text, color, CENTER, w - 14f)
            }
        }
    }

    /** What the game says about one stunt, or about the sign in its corner. */
    private class Stunt(value: Int) {
        val share = value and 0x7f
        val icon = (value shr 8 and 0xff) - 1
        val mirrored = value and MIRRORED != 0
        val upright = value and UPRIGHT != 0
        val state = value shr 18 and 3
        val color get() = when (state) { ACTIVE -> YELLOW; MISSED -> RED; else -> GREEN }
        val dark get() = when (state) { ACTIVE -> DARK_YELLOW; MISSED -> DARK_RED; else -> DARK_GREEN }
    }

    /** A sign of the game. False without the game's picture. */
    private fun Pen.picture(stunt: Stunt, x: Float, y: Float, side: Float): Boolean {
        val row = when (stunt.state) { DONE -> 1; MISSED -> 2; else -> 0 }
        canvas.save()
        canvas.scale(if (stunt.mirrored) -1f else 1f, if (stunt.upright) -1f else 1f, x + side / 2, y + side / 2)
        val there = pictures.part(canvas, "signs", stunt.icon * SIGN, row * SIGN, (stunt.icon + 1) * SIGN, (row + 1) * SIGN, x, y, side, side)
        canvas.restore()
        return there
    }

    // ---- The driving games ---------------------------------------------------------------------------------------------

    private fun Pen.counts(v: GamePanelFrame, y: Float, h: Float) {
        val all = ArrayList<Triple<String, String, String>>()
        fun of(value: Field, most: Field) = "/${v[most]}".takeIf { v[most] > 0 } ?: ""
        when (v[Field.Event]) {
            TOKENS -> all += Triple("TOKENS", "${v[Field.Gate]}", of(Field.Gate, Field.Gates))
            GATES -> {
                all += Triple("GATE", "${v[Field.Gate]}", of(Field.Gate, Field.Gates))
                all += Triple("PENALTY", "${if (v[Field.StuntmanPenalty] > 0) "-" else ""}${v[Field.StuntmanPenalty]}''", "")
            }
            LAPS -> {
                all += Triple("LAP", "${v[Field.Lap]}", of(Field.Lap, Field.Laps))
                all += Triple("GATE", "${v[Field.Gate]}", of(Field.Gate, Field.Gates))
            }
        }
        val lap = v[Field.Event] == LAPS
        val high = if (lap) (h - GAP) / 2 else h
        val w = (EDGE - LEFT - GAP * (all.size - 1)) / all.size
        all.forEachIndexed { i, (name, value, of) ->
            val x = LEFT + i * (w + GAP)
            plate(x, y, w, high)
            write(LETTERS, name, x + 24f, y + 54f, 44f, GOLD)
            val size = min((high - 84f) * 1.3f, 270f)
            val room = w - 48f
            val wide = write(LETTERS, value, x + 24f, y + high - 22f, size, if (value[0] == '-') RED else TEXT, width = if (of.isEmpty()) room else room * .6f)
            if (of.isNotEmpty()) write(LETTERS, of, x + 34f + wide, y + high - 22f, size * .6f, DIM, width = room * .35f)
        }
        if (!lap) return
        val low = y + high + GAP
        val half = (EDGE - LEFT - GAP) / 2
        for ((i, name) in listOf("THIS LAP", "FAST LAP").withIndex()) {
            val x = LEFT + i * (half + GAP)
            plate(x, low, half, high)
            write(LETTERS, name, x + 24f, low + 54f, 44f, if (i == 0) GOLD else LIME)
            val value = v[if (i == 0) Field.StuntmanLap else Field.BestLap] / 10
            if (i == 0 || value > 0) write(CLOCKS, time(value), x + half - 24f, low + high - 24f, high * .5f, TEXT, RIGHT, half - 48f)
            else write(LETTERS, "--", x + half - 24f, low + high - 24f, high * .5f, DIM, RIGHT)
        }
    }

    // ---- The car -------------------------------------------------------------------------------------------------------

    /** The dial of the game: the needle goes by the speed up to 90, and the two bows inside are the gas and the brake. */
    private fun Pen.dial(v: GamePanelFrame, left: Float, y: Float, w: Float, h: Float) {
        plate(left, y, w, h)
        val outer = min(h - 40f, w * .52f)
        val x = left + outer + 26f
        val base = y + h - 30f
        fun across(degrees: Float, r: Float) = x - r * cos(degrees * RADIAN)
        fun up(degrees: Float, r: Float) = base - r * sin(degrees * RADIAN)
        for (i in 0..TICKS) {
            val degrees = i * SCALE_END / TICKS
            val long = i % 10 == 0
            val inner = outer * if (long) .87f else if (i % 5 == 0) .91f else .95f
            line(across(degrees, outer), up(degrees, outer), across(degrees, inner), up(degrees, inner), TEXT, if (long) 9f else if (i % 5 == 0) 6f else 3f)
        }
        for ((r, pedal) in listOf(.72f to Field.Throttle, .63f to Field.Brake)) {
            for (i in 0 until PIECES) {
                val start = BOW_END * i / PIECES
                val end = BOW_END * (i + 1) / PIECES - 1.5f
                bow(x, base, outer * r, start, end, FAINT, outer * .06f)
                bow(x, base, outer * r, start, min(end, BOW_END * v[pedal] / 1000), YELLOW, outer * .06f)
            }
        }
        val at = v[Field.Speed].coerceIn(0, 90).toFloat()
        line(across(at, outer * .66f), up(at, outer * .66f), across(at, outer * 1.02f), up(at, outer * 1.02f), NEEDLE, 11f)
        val number = "%03d".format(Locale.ROOT, v[Field.Speed].coerceIn(0, 999))
        val size = outer * .56f
        val end = left + w - 26f
        write(DIGITS, number, end, base, size, TEXT, RIGHT, w * .62f)
        write(LETTERS, "MPH", end, y + 58f, 46f, DIM, RIGHT)
    }

    private fun Pen.bow(x: Float, y: Float, radius: Float, from: Float, to: Float, color: Int, width: Float) {
        if (to <= from) return
        path.rewind()
        val steps = ((to - from) / 3).toInt() + 1
        for (i in 0..steps) {
            val degrees = (from + (to - from) * i / steps) * RADIAN
            if (i == 0) path.moveTo(x - radius * cos(degrees), y - radius * sin(degrees)) else path.lineTo(x - radius * cos(degrees), y - radius * sin(degrees))
        }
        stroke(color, width)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    /** The sign that the game has in its corner, which stays there too. */
    private fun Pen.sign(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        plate(x, y, w, h)
        val sign = Stunt(v[Field.StuntmanSign])
        write(LETTERS, "STUNT", x + 22f, y + 50f, 40f, DIM)
        if (sign.icon < 0) return
        val side = min(w - 40f, h - 76f)
        if (!picture(sign, x + (w - side) / 2, y + 62f, side)) disc(x + w / 2, y + 62f + side / 2, side * .3f, sign.color)
    }

    /** The car from above, which fills with red from its nose on. */
    private fun Pen.car(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        plate(x, y, w, h)
        write(LETTERS, "DAMAGE", x + 22f, y + 50f, 40f, DIM)
        val damage = (1000 - v[Field.Condition]).coerceIn(0, 1000) / 1000f
        // The car is in the middle of its picture.
        val k = min((w - 44f) / CAR_LONG, (h - 80f) / CAR_WIDE)
        val high = CAR_WIDE * k
        val top = y + 62f + (h - 76f - high) / 2
        val left = x + (w - CAR_LONG * k) / 2
        val split = (CAR_LONG * damage).toInt()
        fun part(name: String, from: Int, to: Int) = from == to ||
            pictures.part(canvas, name, CAR_LEFT + from, CAR_TOP, CAR_LEFT + to, CAR_TOP + CAR_WIDE, left + from * k, top, (to - from) * k, high)
        if (part("wreck", 0, split) && part("car", split, CAR_LONG)) return
        box(left, top, w - 44f, high, FRAME, 12f)
        box(left + 5f, top + 5f, w - 54f, high - 10f, EMPTY, 10f)
        if (damage > 0) box(left + 5f, top + 5f, (w - 54f) * damage, high - 10f, RED, 10f)
    }

    internal companion object {
        // STUNTMAN_LETTERS, and the pictures as Stuntman.cpp makes them.
        val LETTERS = RoadLettering("letters", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,:-'!/%&", 45, 48, 64, top = 2, base = 52, gap = 2, space = 14, loose = true)
        val CLOCKS = RoadLettering("clock", "0123456789:", 11, 64, 88, top = 2, base = 84, gap = 14)
        val DIGITS = RoadLettering("digits", "0123456789", 10, 128, 144, top = 4, base = 132, gap = 18)
        private const val SIGN = 128

        // StuntmanDisplay and StuntmanTest.
        const val CLOCK = 1
        const val COUNTDOWN = 2
        const val DAMAGE = 4
        const val TOKENS = 1
        const val GATES = 2
        const val LAPS = 3

        // The bits of a stunt.
        const val MIRRORED = 1 shl 16
        const val UPRIGHT = 1 shl 17
        const val ACTIVE = 1
        const val DONE = 2
        const val MISSED = 3
        const val STUNTS = 24
        const val NAME_AT = 32
        const val NAME_SIZE = 8

        /** StuntmanPoster: the films by their number, then the arena shows, the driving games and what a player has built. */
        private val FILMS = listOf(
            "", "TOOTHLESS IN WAPPING", "THE SCARAB OF LOST SOULS", "CONSPIRACY", "BLOOD OATH", "LIVE TWICE FOR TOMORROW", "A WHOOPIN' AND A HOLLERIN'",
        )
        private val SHOWS = 7..11
        private const val GAMES = 12

        /** What the game marks on its bar for all scenes, in percent. */
        private val MARKS = listOf(75, 85, 95)

        /** How many stunts fit into a row. */
        private const val ROW = 10

        // The car in the pictures "car" and "wreck".
        private const val CAR_LEFT = 96
        private const val CAR_TOP = 48
        private const val CAR_LONG = 312
        private const val CAR_WIDE = 152

        private const val RADIAN = 0.017453292f
        private const val TICKS = 42
        private const val SCALE_END = 115f
        private const val BOW_END = 108f
        private const val PIECES = 7

        private const val LEFT = 24f
        private const val EDGE = 1256f
        private const val GAP = 14f
        private const val DIAL = 520f
        private const val CAR = 380f

        private const val GROUND = 0xff0c0b0a.toInt()
        private const val SHADE = 0xb4080706.toInt()
        private const val PLATE = 0xb0050505.toInt()
        private const val TEXT = 0xfff4f2ec.toInt()
        private const val DIM = 0xffb0aca0.toInt()
        private const val GOLD = 0xffe2b21c.toInt()
        private const val YELLOW = 0xfff2dc18.toInt()
        private const val LIME = 0xff9cf01c.toInt()
        private const val GREEN = 0xff12a01c.toInt()
        private const val RED = 0xffe02a18.toInt()
        private const val NEEDLE = 0xfff01c14.toInt()
        private const val FRAME = 0xffd8d6d0.toInt()
        private const val EMPTY = 0xff2b2a28.toInt()
        private const val FAINT = 0xff4c4a46.toInt()
        private const val DARK_GREEN = 0xff0b3d10.toInt()
        private const val DARK_RED = 0xff4d120c.toInt()
        private const val DARK_YELLOW = 0xff4a4208.toInt()

        fun time(hundredths: Int): String = "%02d:%02d:%02d".format(Locale.ROOT, hundredths / 6000 % 100, hundredths / 100 % 60, hundredths % 100)
    }
}
