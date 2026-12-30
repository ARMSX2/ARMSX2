// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import android.graphics.Path
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * True Crime: New York City: at the left all of Manhattan with the crime in each precinct, beside it the streets around him, both as in the
 * pause menu, and then what the game has around its screen or in that menu: his badge with the rank, his money, his health or that of the
 * car, his weapon or the way he fights, how good a cop he is, and his task.
 */
internal class TrueCrimeGauges : GameGauges() {
    /** Whether the streets around him are shown larger. */
    private var near = false
    private val turn = MapTurn()

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        turn.sample(v)
        return false
    }

    private var task = ""
    private var rows = listOf<String>()

    /** The game keeps its small map until the city is on the panel. Its street signs stay, since they point at the next crossing. */
    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Weapon, Item.Health, Item.Money, Item.Stamina, Item.Rank, Item.Energy) + if ("city" in pictures) setOf(Item.Map) else emptySet()

    override val bar = BarColours(GROUND, INK, TITLE)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val high = bottom - top
        val long = high * CITY_WIDTH / CITY_HEIGHT
        val split = pick(SPLIT, 780f)
        map(v, left, long, 0f)
        map(v, left + long + 5f, split - left - long - 5f, if (near) CLOSE else WIDE)
        box(left + long, top, 5f, high, LINE, 0f)
        box(split, top, 5f, high, LINE, 0f)

        val x = split + 32f
        val w = right - 30f - x
        rank(v, x, at(20f))
        val money = v[Field.Money]
        write((if (money < 0) "-$" else "$") + "%,d".format(java.util.Locale.ROOT, if (money < 0) -money else money), x + w, at(98f), 64f, INK, RIGHT, w - 150f, PLAIN)
        val middle = at(172f)
        body(v, x, middle, 232f * tall)
        arms(v, x + 176f, middle, w - 176f, 232f * tall)
        ethics(v, x, at(436f), w)
        task(v, x, at(560f), w)
    }

    // ---- The strip -----------------------------------------------------------------------------

    /** Writes with one of the game's own fonts, on the baseline [y] and as high as [label] would, or with that one without them. */
    private fun Pen.write(
        s: String, x: Float, y: Float, size: Float, color: Int = INK, align: Paint.Align = Paint.Align.LEFT, width: Float = Float.MAX_VALUE, font: Sheet = BOLD,
    ) {
        val wide = pictures.width(font, s)
        if (wide > 0) {
            val k = min(size * .72f / CAPITAL, width / wide)
            val from = when (align) { RIGHT -> x - wide * k; CENTER -> x - wide * k / 2; else -> x }
            if (pictures.text(canvas, font, s, from, y - BASELINE * k, font.width * k, font.height * k, color)) return
        }
        label(s, x, y, size, color, align, bold = true, width = width)
    }

    /** The badge fills up on the way to the next rank, and the ring around it with the complaints about him. */
    private fun Pen.rank(v: GamePanelFrame, x: Float, y: Float) {
        val k = 1.9f
        val complaints = v[Field.Wanted]
        picture("ring", x, y, 64f * k, 66f * k)
        if (complaints > 0) {
            // It is open at the right. It fills up from its lower end, round by the left, to the upper one.
            canvas.save()
            path.rewind()
            val cx = x + 36f * k
            val cy = y + 32f * k
            path.moveTo(cx, cy)
            for (i in 0..ROUND * complaints / 1000) {
                val angle = (.375 + .75 * i / ROUND) * 2 * PI
                path.lineTo(cx + 64f * k * sin(angle).toFloat(), cy - 64f * k * cos(angle).toFloat())
            }
            path.close()
            canvas.clipPath(path)
            picture("complaint", x + 4f * k, y, 64f * k, 64f * k)
            canvas.restore()
        }
        val bx = x + 17f * k
        val by = y + 15f * k
        picture("badge", bx, by, 40f * k, 39f * k)
        rising("progress", 32, 31, v[Field.Progress], bx + 4f * k, by + 4f * k, k)
        val rank = v[Field.Rank]
        if (rank > 0 && !picture("rank$rank", bx + 9f * k, by + 10f * k, 24f * k, 24f * k)) write("$rank", bx + 20f * k, by + 28f * k, 44f, INK, CENTER)
    }

    /** The lower part of a picture, as much of it as [level] says, with each of its pixels [k] units large. */
    private fun Pen.rising(name: String, wide: Int, high: Int, level: Int, x: Float, y: Float, k: Float, color: Int = 0) {
        val from = high - (high * level.coerceIn(0, 1000) + 500) / 1000
        if (from < high) pictures.part(canvas, name, 0, from, wide, high, x, y + from * k, wide * k, (high - from) * k, color)
    }

    /** He and how long he can fight on, or in his place the car seen from above with its damage on each side. */
    private fun Pen.body(v: GamePanelFrame, x: Float, y: Float, h: Float) {
        val k = h / 81f
        if (v[Field.Vehicle] != 0) {
            val car = v[Field.Vehicle] == 1
            if (!picture(if (car) "car" else "bike", x, y, 40f * k, 80f * k)) box(x, y, 40f * k, 80f * k, SHADE, 12f)
            for (side in if (car) CAR else BIKE) {
                val part = (v[Field.TrueCrimeSides] ushr side.shift and 255).coerceAtMost(250) / 250f
                if (part <= 0f) continue
                // From the outside to the middle.
                var (l, t, r, b) = listOf(side.left, side.top, side.right, side.bottom)
                when (side.shift) {
                    0 -> b = t + max(1, ((b - t) * part).toInt())
                    8 -> t = b - max(1, ((b - t) * part).toInt())
                    16 -> r = l + max(1, ((r - l) * part).toInt())
                    else -> l = r - max(1, ((r - l) * part).toInt())
                }
                val name = if (car) "cardamage" else "bikedamage"
                if (!pictures.part(canvas, name, l, t, r, b, x + (l + 4) * k, y + (t + 4) * k, (r - l) * k, (b - t) * k)) {
                    box(x + (l + 4) * k, y + (t + 4) * k, (r - l) * k, (b - t) * k, RED, 0f)
                }
            }
            return
        }
        val health = v[Field.Health]
        val color = healthColor(health / 1000f)
        if (picture("person", x, y, 40f * k, 81f * k)) {
            rising("health", 32, 73, health, x + 4f * k, y + 4f * k, k, color)
        } else {
            box(x, y, 34f * k, 81f * k, SHADE, 12f)
            box(x, y + 81f * k * (1 - health / 1000f), 34f * k, 81f * k * health / 1000f, color, 0f)
        }
        val ax = x + 36f * k
        val ay = y + 14f * k
        picture("arc", ax, ay, 24f * k, 48f * k)
        rising("stamina", 16, 40, v[Field.Stamina], ax + 2f * k, ay + 4f * k, k, strengthColor(v[Field.Stamina] / 1000f))
    }

    /** What he has in his hands with the arc of its rounds, or the way he fights. */
    private fun Pen.arms(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val held = listOfNotNull(
            Arm(v[Field.Held], v[Field.Clip], v[Field.Magazine]).takeIf { it.held > 0 },
            Arm(v[Field.TrueCrimeLeft], v[Field.TrueCrimeLeftClip], v[Field.TrueCrimeLeftRoom]).takeIf { it.held > 0 },
        )
        if (held.isEmpty()) {
            val stance = v[Field.TrueCrimeStance]
            if (stance in 1..WAYS) arm(stance - 1, x, y, w, h)
            return
        }
        val row = h / held.size
        for ((i, arm) in held.withIndex()) {
            val ry = y + i * row
            val k = min(row / 64f, 2.6f)
            val ax = x + w - 24f * k
            arm(WAYS + arm.held - 1, x, ry, w - 28f * k, if (held.size == 1) row * .62f else row)
            if (picture("magazine", ax, ry, 24f * k, 58f * k)) {
                val part = if (arm.room > 0) arm.rounds * 1000 / arm.room else 0
                rising("rounds", 16, 48, part, ax + 7f * k, ry + 4f * k, k)
            }
            if (arm.room > 0) write("${arm.rounds}", ax - 14f, ry + row * .84f, if (held.size == 1) 76f else 60f, INK, RIGHT, w - 40f * k, PLAIN)
        }
        val name = v.text(WEAPON, WEAPON_SIZE)
        if (name.isNotEmpty() && held.size == 1) write(name, x + w, y + h, 38f, INK, RIGHT, w, PLAIN)
    }

    private class Arm(val held: Int, val rounds: Int, val room: Int)

    private fun Pen.arm(cell: Int, x: Float, y: Float, w: Float, h: Float) {
        val k = min(w / 104f, h / 60f)
        pictures.cell(canvas, "arms", cell, ARM_COLUMNS, 104, 60, x + (w - 104f * k) / 2, y + (h - 60f * k) / 2, 104f * k, 60f * k)
    }

    /** The scale of the pause menu between a bad cop and a good one, with the points for each. */
    private fun Pen.ethics(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        val good = v[Field.TrueCrimeGood]
        val bad = v[Field.TrueCrimeBad]
        write("Bad Cop", x, y + 28f, 36f, BAD, width = w * .45f, font = PLAIN)
        write("Good Cop", x + w, y + 28f, 36f, GOOD, RIGHT, w * .45f, PLAIN)
        box(x, y + 42f, w, 26f, SHADE, 13f)
        for (i in 0 until SHADES) box(x + 9f + i * (w - 18f) / SHADES, y + 49f, (w - 18f) / SHADES + 1f, 12f, DriverGauges.between(GROUND, INK, i / (SHADES - 1f)), 0f)
        if (good + bad > 0) {
            val at = x + 9f + (w - 18f) * good / (good + bad)
            path.rewind()
            path.moveTo(at, y + 41f)
            path.lineTo(at + 14f, y + 55f)
            path.lineTo(at, y + 69f)
            path.lineTo(at - 14f, y + 55f)
            path.close()
            fill(BAD)
            canvas.drawPath(path, paint)
        }
        write("$bad", x, y + 110f, 44f, INK, width = w * .45f, font = PLAIN)
        write("$good", x + w, y + 110f, 44f, INK, RIGHT, w * .45f, PLAIN)
    }

    private fun Pen.task(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        val now = v.text(TASK, TASK_SIZE)
        if (now.isEmpty()) return
        if (now != task) {
            task = now
            rows = DutyGauges.wrapped(now, w) { s ->
                val wide = pictures.width(PLAIN, s)
                if (wide > 0) wide * TASK_LETTERS * .72f / CAPITAL else s.length * TASK_LETTERS * .55f
            }
        }
        write("OBJECTIVE", x, y + 40f, 44f, TITLE, width = w)
        val room = ((bottom - 14f - y - 40f) / 48f).toInt()
        for ((i, row) in rows.take(room).withIndex()) write(row, x, y + 40f + (i + 1) * 48f, TASK_LETTERS, INK, width = w, font = PLAIN)
    }

    // ---- The map -------------------------------------------------------------------------------

    /**
     * A part of the map from [x0] on that is [w] wide: all of Manhattan with a [scale] of 0, which stands still, or else the streets around
     * him, which turn like the game's small map.
     */
    private fun Pen.map(v: GamePanelFrame, x0: Float, w: Float, scale: Float) {
        val y0 = top
        val h = bottom - top
        val whole = scale == 0f
        val k = if (whole) h / CITY_HEIGHT else scale
        val there = v[Field.East] >= 0
        val east = if (there) v[Field.East] / 16f else CITY_WIDTH / 2f
        val south = if (there) v[Field.North] / 16f else CITY_HEIGHT / 2f
        val view = if (whole) MapView(x0, y0, 0f, 0f, k, 0f) else MapView(x0 + w / 2, y0 + h / 2, east, -south, k, turn.degrees)
        canvas.save()
        canvas.clipRect(x0, y0, x0 + w, y0 + h)
        box(x0, y0, w, h, WATER, 0f)
        rotated(view.turn, view.x, view.y) {
            if (!picture("city", view.x - view.east * k, view.y + view.north * k, CITY_WIDTH * k, CITY_HEIGHT * k)) {
                for (i in 0..12) line(x0, y0 + i * 90f, x0 + w, y0 + i * 90f, Pen.RULE)
            }
        }
        if (whole) {
            for ((i, at) in PRECINCTS.withIndex()) {
                val crime = v[if (i < 10) Field.TrueCrimeSouth else Field.TrueCrimeNorth] ushr i % 10 * 2 and 3
                val name = "precinct$i"
                val wide = pictures.widthOf(name) ?: continue
                picture(name, x0 + (at.x * PRECINCT + PRECINCTS_LEFT) * k, y0 + (at.y * PRECINCT + PRECINCTS_TOP) * k, wide * PRECINCT * k, at.high * PRECINCT * k, CRIME[crime])
            }
        }
        val places = pictures.numbers("places")
        fun mark(icon: Int, at: Int, k2: Float) {
            val px = view.across((at ushr 16) / 16f, (at and 0xffff) / -16f)
            val py = view.down((at ushr 16) / 16f, (at and 0xffff) / -16f)
            if (px < x0 - 40f || px > x0 + w + 40f || py < y0 - 40f || py > y0 + h + 40f) return
            if (!pictures.around(canvas, "mark$icon", px, py, k2)) disc(px, py, 6f * k2, if (icon == 3 || icon == 7) RED else GREEN)
        }
        val marks = List(v[Field.Nearby].coerceIn(0, MARKS)) { v.values[Field.Points.ordinal + it * 2 + 1] to v.values[Field.Points.ordinal + it * 2] }
        val size = if (whole) 1.6f else 2.4f
        // The one that he has set himself is a disc below whatever is at the place.
        for ((icon, at) in marks) if (icon == OWN) mark(icon, at, size)
        // On the whole city there is only room for what is on right now.
        if (places != null && !whole) {
            for (i in 0..places.size - 2 step 2) mark(places[i + 1].toRawBits(), places[i].toRawBits(), 2f)
        }
        for ((icon, at) in marks) if (icon != OWN) mark(icon, at, size)
        if (there) player(view.across(east, -south), view.down(east, -south), if (v[Field.Indoors] == 0) v[Field.Facing] + view.turn else 0f, if (whole) .8f else 1f)
        canvas.restore()
        onTap(x0, y0, w, h) { near = !near }
        if (whole) return
        box(x0, y0 + h - 62f, w, 62f, 0xb0000000.toInt(), 0f)
        northAtEdge(view.further(NORTH), w, h, below = 62f)
        label(I18n.get("secondScreen.gauges.tapZoom"), x0 + 20f, y0 + h - 24f, 28f, INK, bold = true, width = w - 40f)
    }

    /** The game's mark for him, an arrow, [degrees] from the top of the page. In a building it says nothing about a direction. */
    private fun Pen.player(x: Float, y: Float, degrees: Float, k: Float) = rotated(degrees, x, y) {
        if (!pictures.around(canvas, "mark0", x, y, 1.7f * k)) {
            path.rewind()
            path.moveTo(x, y - 26f * k)
            path.lineTo(x + 18f * k, y + 20f * k)
            path.lineTo(x - 18f * k, y + 20f * k)
            path.close()
            fill(INK)
            canvas.drawPath(path, paint)
        }
    }

    /** A side of the car in the picture of its damage, and where its number is in [Field.TrueCrimeSides]. */
    private class Side(val shift: Int, val left: Int, val top: Int, val right: Int, val bottom: Int)

    /** Where a precinct is in the game's small overview, and how high its picture is. */
    private class Precinct(val x: Int, val y: Int, val high: Int)

    internal companion object {
        const val GROUND = 0xff000000.toInt()
        const val LINE = 0xff8f8f8f.toInt()
        const val WATER = 0xff000612.toInt()
        const val SHADE = 0xff2a2a2a.toInt()
        const val TITLE = 0xff38f820.toInt()
        const val GOOD = 0xff5a5af0.toInt()
        const val BAD = 0xffc02828.toInt()
        const val RED = 0xff931010.toInt()
        const val GREEN = 0xff30c040.toInt()

        /** Where the maps end and the strip begins. */
        const val SPLIT = 810f

        /** Units to a pixel of the map, for the streets around him. */
        const val WIDE = 2f
        const val CLOSE = 4f

        /** Where the game's sign for the north is, in degrees from the top of the map's picture. The city lies askew on that. */
        const val NORTH = -28.2f

        /** The size of the map's picture. */
        const val CITY_WIDTH = 436
        const val CITY_HEIGHT = 1475

        /** What the game makes of its grey while a part [p] of his health is left, up to a red, and of his strength, up to a blue. */
        fun healthColor(p: Float) = ((112 * p * p + 10 * (1 - p)).toInt() * 0x101) or ((135 - 115 * p + 92 * p * p).toInt() shl 16) or GROUND
        fun strengthColor(p: Float) = ((112 * p * p + 40 * (1 - p)).toInt() * 0x10100) or (210 - 160 * p + 62 * p * p).toInt() or GROUND

        /** The parts of the scale between a bad cop and a good one, each a little brighter. */
        const val SHADES = 24

        /** The precincts from the south to the north. One pixel of theirs is so many of the map, whose first one is here. */
        private val PRECINCTS = listOf(
            Precinct(529, 333, 32), Precinct(541, 334, 28), Precinct(547, 339, 12), Precinct(528, 327, 11), Precinct(549, 327, 18), Precinct(518, 301, 27),
            Precinct(542, 316, 10), Precinct(517, 278, 22), Precinct(528, 293, 24), Precinct(546, 278, 37), Precinct(517, 267, 10), Precinct(530, 232, 48),
            Precinct(541, 245, 32), Precinct(517, 232, 34), Precinct(544, 232, 12), Precinct(517, 212, 19), Precinct(514, 200, 31), Precinct(544, 202, 29),
            Precinct(510, 168, 31), Precinct(509, 130, 37),
        )
        const val PRECINCT = 6.08f
        const val PRECINCTS_LEFT = -3077f
        const val PRECINCTS_TOP = -751f

        /** The colours of the game for little and for much crime, here with the streets showing through. */
        val CRIME = intArrayOf(0x8000a000.toInt(), 0x80a0a000.toInt(), 0x80a05000.toInt(), 0x80a00000.toInt())

        /** The ways to fight come before the weapons in the picture "arms". */
        const val WAYS = 5
        const val ARM_COLUMNS = 8

        /** The corners of the part of the ring that shows, when it is full. */
        const val ROUND = 60

        /** The number of the mark that he sets himself. */
        const val OWN = 17

        /** The parts of Points: GamePanels::TRUE_CRIME_MARKS and those after it. */
        const val MARKS = 20
        const val TASK = MARKS * 2
        const val TASK_SIZE = 16
        const val WEAPON = TASK + TASK_SIZE
        const val WEAPON_SIZE = 5

        const val TASK_LETTERS = 38f

        private val CAR = listOf(Side(0, 0, 0, 32, 25), Side(8, 0, 55, 32, 72), Side(16, 4, 27, 16, 53), Side(24, 16, 27, 28, 53))
        private val BIKE = listOf(Side(0, 0, 0, 32, 26), Side(8, 0, 46, 32, 72), Side(16, 5, 26, 15, 44), Side(24, 15, 26, 24, 44))

        val PRINTED = (' '..'~').joinToString("")
        val BOLD = Sheet("bold", PRINTED, columns = 19, width = 32, height = 32, shaped = true, gap = -2, space = 7)
        val PLAIN = Sheet("plain", PRINTED, columns = 19, width = 32, height = 32, shaped = true, gap = 0, space = 7)

        /** In the pixels of the letters: how high a capital is, and where it stands. */
        const val CAPITAL = 21f
        const val BASELINE = 25f
    }
}
