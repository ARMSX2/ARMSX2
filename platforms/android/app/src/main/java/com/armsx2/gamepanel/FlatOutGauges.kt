// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/** One of the drivers of a race, as FlatOut2.cpp packs them into the values from [Field.Points] on. */
internal class FlatOutDriver(v: GamePanelFrame, index: Int) {
    private val at = index * SIZE
    val name = v.text(at, 4)
    private val place = v.values[Field.Points.ordinal + at + 4]
    private val look = v.values[Field.Points.ordinal + at + 5]
    private val state = v.values[Field.Points.ordinal + at + 6]

    /** On the game's map, from its upper left corner, 1 is all of it. */
    val east = (place ushr 16) / PLACE
    val south = (place and 0xffff) / PLACE
    val color = look ushr 8 or (0xff shl 24)

    /** In a stunt: what the two rounds before this one have brought, or -1. */
    val before = place
    val last = look

    /** What is left of the car, from 0 to 100. */
    val left = look and 0xff
    val own = state and 1 != 0
    val wrecked = state and 2 != 0
    val finished = state and 4 != 0

    /** Whether the game shows how the car is now. */
    val seen = state and 8 != 0
    val number = state shr 8 and 0xf
    val face = state shr 12 and 0xf

    companion object {
        const val SIZE = 7
        private const val PLACE = 65535f
    }
}

/**
 * FlatOut 2: the course with everybody on it, and beside it the position, the lap, the drivers in their order and the dial, in the
 * game's own letters and on dark plates like those of its display. A derby has who is left and the time for the next hit, and a
 * stunt the rounds so far and the angle of the throw.
 */
internal class FlatOutGauges : GameGauges() {
    /** Whether the map shows what is near the player and not all of the course. */
    private var near = false
    private val turn = MapTurn()

    /** What the game showed last of each driver's car, by the driver's number, or -1. It shows only the car that is in front of him. */
    private val known = IntArray(DRIVERS) { -1 }
    private var scene = 0
    private var clock = 0

    override fun draws(pictures: Pictures): Set<Item> =
        setOfNotNull(Item.Map.takeIf { "course" in pictures }, Item.Speed, Item.Rank, Item.Lap, Item.Foe)

    override val ofScene: Int get() = 1 shl 1
    override fun stays(name: String): Boolean = name != "course" && name != "frame"

    override val bar = BarColours(GROUND, TEXT, GOLD)

    override fun reset() {
        known.fill(-1)
    }

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        turn.sample(v)
        // Another course, or the same race from the start.
        if (v[Field.Scene] != scene || v[Field.LapTime] < clock) reset()
        scene = v[Field.Scene]
        clock = v[Field.LapTime]
        for (driver in drivers(v)) if (driver.seen && driver.number < DRIVERS) known[driver.number] = driver.left
        return false
    }

    private fun drivers(v: GamePanelFrame) = List(v[Field.Cars].coerceIn(0, DRIVERS)) { FlatOutDriver(v, it) }

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        // The slanted stripes of the game's menus, just light enough to be seen.
        val h = bottom - top
        var x = left - h / 2
        while (x < right) {
            path.rewind()
            path.moveTo(x, bottom)
            path.lineTo(x + h / 2, top)
            path.lineTo(x + h / 2 + 70f, top)
            path.lineTo(x + 70f, bottom)
            path.close()
            fill(STRIPE)
            canvas.drawPath(path, paint)
            x += 140f
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val top = at(EDGE)
        val bottom = at(800f - EDGE)
        if (v[Field.Event] == STUNT) {
            stunt(v, top, bottom)
            return
        }
        map(v, top, bottom - top)
        val counts = grow(128f, 176f)
        counts(v, top, counts)
        val dial = grow(296f, 380f)
        table(v, top + counts + GAP, bottom - dial - GAP)
        dial(v, COLUMN, bottom - dial, WIDTH, dial)
    }

    // ---- Shapes and letters ------------------------------------------------------------------------------------------

    /** A plate with two corners cut off. */
    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float) {
        path.rewind()
        path.moveTo(x, y)
        path.lineTo(x + w - CORNER, y)
        path.lineTo(x + w, y + CORNER * 2)
        path.lineTo(x + w, y + h)
        path.lineTo(x + CORNER, y + h)
        path.lineTo(x, y + h - CORNER * 2)
        path.close()
        fill(PLATE)
        canvas.drawPath(path, paint)
    }

    /** The game's large letters in their own gold. Returns how wide it is. */
    private fun Pen.gold(s: String, x: Float, y: Float, size: Float, align: Paint.Align = Paint.Align.LEFT, width: Float = Float.MAX_VALUE): Float {
        val natural = pictures.width(DIGITS.sheet, s) * size * RoadLettering.CAPITALS / (DIGITS.base - DIGITS.top)
        if (natural > 0) {
            val fit = if (natural > width) width / natural else 1f
            val k = size * fit * RoadLettering.CAPITALS / (DIGITS.base - DIGITS.top)
            val from = when (align) {
                Paint.Align.LEFT -> x
                Paint.Align.CENTER -> x - natural * fit / 2
                Paint.Align.RIGHT -> x - natural * fit
            }
            if (pictures.text(canvas, DIGITS.sheet, s, from, y - DIGITS.base * k, DIGITS.sheet.width * k, DIGITS.sheet.height * k, 0)) return natural * fit
        }
        label(s, x, y, size, GOLD, align, bold = true, width = width)
        return paint.measureText(s)
    }

    /** What has been reached in a round, in white or, with GOLD, like the other numbers. The game's letters have no point, so that is a disc. */
    private fun Pen.reached(s: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align) {
        val font = if (color == GOLD) DIGITS else TEXTS
        val k = size * RoadLettering.CAPITALS / (font.base - font.top)
        fun part(text: String, at: Float, to: Paint.Align = Paint.Align.LEFT) {
            if (color == GOLD) gold(text, at, y, size, to) else write(font, text, at, y, size, color, to)
        }
        val before = pictures.width(font.sheet, s.substringBefore('.')) * k
        if ('.' !in s || before <= 0) {
            part(s, x, align)
            return
        }
        val gap = size * .2f
        val after = s.substringAfter('.')
        val left = if (align == RIGHT) x - before - gap - pictures.width(font.sheet, after) * k else x
        part(s.substringBefore('.'), left)
        disc(left + before + gap * .4f, y - size * .06f, size * .07f, color)
        part(after, left + before + gap)
    }

    // ---- The map -----------------------------------------------------------------------------------------------------

    private fun Pen.map(v: GamePanelFrame, y: Float, h: Float) {
        plate(LEFT, y, MAP_WIDTH, h)
        val drivers = drivers(v)
        if (v[Field.Scene] == 0) {
            write(TEXTS, "NO MAP", LEFT + MAP_WIDTH / 2, y + h / 2 + 16f, 44f, DIM, CENTER)
            return
        }
        // The part of the whole map that has the course in it: from the left, the top, to the right and the bottom.
        val frame = pictures.numbers("frame")?.takeIf { it.size >= 4 && it[2] > it[0] && it[3] > it[1] } ?: floatArrayOf(0f, 0f, 1f, 1f)
        val wide = frame[2] - frame[0]
        val high = frame[3] - frame[1]
        val room = 46f
        val inside = h - FOOT / 2
        val whole = min((MAP_WIDTH - 2 * room) / wide, (inside - 2 * room) / high)
        val me = drivers.firstOrNull { it.own }
        val here = if (near) me else null
        val middleX = LEFT + MAP_WIDTH / 2
        val middleY = y + inside / 2
        // All of the course stands still. What is near the player turns around him like the game's small map.
        val view = if (here != null) MapView(middleX, middleY, here.east, -here.south, whole * 2.6f, turn.degrees)
        else MapView(middleX, middleY, (frame[0] + frame[2]) / 2, (frame[1] + frame[3]) / -2, whole, 0f)
        val k = view.k

        canvas.save()
        canvas.clipRect(LEFT + 4f, y + 4f, LEFT + MAP_WIDTH - 4f, y + h - 4f)
        rotated(view.turn, middleX, middleY) {
            picture(
                "course", middleX + (frame[0] - view.east) * k, middleY + (frame[1] + view.north) * k, wide * k, high * k,
                if (v[Field.Event] == DERBY) ARENA else 0,
            )
        }
        val size = if (near) 1.35f else 1f
        for (driver in drivers.asReversed()) {
            if (driver.own) continue
            val x = view.across(driver.east, -driver.south)
            val down = view.down(driver.east, -driver.south)
            disc(x, down, 19f * size, Pen.BLACK)
            disc(x, down, 16f * size, TEXT)
            disc(x, down, 13f * size, if (driver.wrecked) PLATE else driver.color)
        }
        if (here != null) northAtEdge(view, MAP_WIDTH, inside, below = FOOT / 2)
        if (me != null) {
            val x = view.across(me.east, -me.south)
            val down = view.down(me.east, -me.south)
            enlarged(size, x, down) { arrow(x, down, v[Field.Facing] + view.turn) }
        }
        canvas.restore()
        if (near) box(LEFT + 4f, y + h - 56f, 258f, 52f, PLATE, 0f) // the road can be there
        write(TEXTS, I18n.get("secondScreen.gauges.tapZoom"), LEFT + 26f, y + h - 18f, 30f, DIM)
        onTap(LEFT, y, MAP_WIDTH, h) { near = !near }
    }

    /** The player, as on the game's map. */
    private fun Pen.arrow(x: Float, y: Float, degrees: Float) = rotated(degrees, x, y) {
        path.rewind()
        path.moveTo(x, y - 36f)
        path.lineTo(x + 23f, y + 26f)
        path.lineTo(x, y + 13f)
        path.lineTo(x - 23f, y + 26f)
        path.close()
        stroke(Pen.BLACK, 12f)
        paint.strokeJoin = Paint.Join.ROUND
        canvas.drawPath(path, paint)
        fill(GOLD)
        canvas.drawPath(path, paint)
    }

    // ---- The race ----------------------------------------------------------------------------------------------------

    private fun Pen.count(x: Float, y: Float, w: Float, h: Float, name: String, value: String, of: Int = 0, color: Int = TEXT) {
        plate(x, y, w, h)
        write(TEXTS, name, x + 22f, y + 38f, 34f, color, width = w - 44f)
        val base = y + h - 18f
        val size = h * .72f - 12f
        val wide = gold(value, x + 28f, base, size, width = if (of > 0) w * .56f else w - 56f)
        if (of > 0) gold("/$of", x + 30f + wide, base, size * .56f, width = w - wide - 48f)
    }

    private fun Pen.counts(v: GamePanelFrame, y: Float, h: Float) {
        if (v[Field.Event] == DERBY) {
            val w = 212f
            count(COLUMN, y, w, h, "REMAINING", "${drivers(v).count { !it.wrecked }}", v[Field.Cars])
            val left = v[Field.TimeLeft]
            // The game turns it red for the last ten seconds.
            count(COLUMN + w + GAP, y, WIDTH - w - GAP, h, "CONTACT TIMER", "${left / 1000}", color = if (left < 10000) RED else TEXT)
        } else {
            val w = (WIDTH - GAP) / 2
            val other = COLUMN + w + GAP
            count(COLUMN, y, w, h, "POSITION", "${v[Field.Rank]}", v[Field.Cars])
            count(other, y, w, h, "LAP", "${v[Field.Lap]}", v[Field.Laps])
        }
    }

    /** The drivers in their order: the colour on the map, the face, the name and what the game has shown of the car. */
    private fun Pen.table(v: GamePanelFrame, y: Float, end: Float) {
        val drivers = drivers(v)
        if (drivers.isEmpty()) return
        val h = ((end - y) / drivers.size).coerceAtMost(76f)
        drivers.forEachIndexed { i, driver ->
            val top = y + i * h
            val base = top + h / 2 + 12f
            if (driver.own) box(COLUMN, top + 1f, WIDTH, h - 2f, OWN, 0f) else box(COLUMN, top + 1f, WIDTH, h - 2f, PLATE, 0f)
            box(COLUMN, top + 1f, 10f, h - 2f, driver.color, 0f)
            gold("${i + 1}", COLUMN + 50f, base, 36f, RIGHT, width = 36f)
            val face = h - 4f
            if (driver.face in 1..FACES) {
                val at = driver.face - 1
                pictures.part(canvas, "faces", at % 4 * 64, at / 4 * 70, at % 4 * 64 + 64, at / 4 * 70 + 68, COLUMN + 62f, top + 2f, face * 64 / 68, face)
            }
            val x = COLUMN + 62f + face
            val room = COLUMN + WIDTH - 14f - x
            val left = if (driver.number < DRIVERS) known[driver.number] else -1
            when {
                driver.wrecked -> {
                    write(TEXTS, driver.name, x, base, 34f, DIM, width = room - 80f)
                    write(TEXTS, "OUT", COLUMN + WIDTH - 14f, base, 32f, RED, RIGHT)
                }
                left in 0..99 || driver.seen -> {
                    write(TEXTS, driver.name, x, base, 34f, if (driver.own) GOLD else TEXT, width = room - 98f)
                    damage(COLUMN + WIDTH - 14f - 84f, top + h / 2 - 9f, 84f, 18f, if (driver.seen) driver.left else left)
                }
                else -> write(TEXTS, driver.name, x, base, 34f, if (driver.own) GOLD else TEXT, width = room)
            }
        }
    }

    /** What is left of a car, in the game's own yellow and black bar. */
    private fun Pen.damage(x: Float, y: Float, w: Float, h: Float, left: Int) {
        box(x - 3f, y - 3f, w + 6f, h + 6f, Pen.BLACK, 0f)
        val part = left.coerceIn(0, 100) / 100f
        if (part <= 0) return
        val end = 10 + (180 * part).toInt().coerceAtLeast(1)
        if (!pictures.part(canvas, "faces", 10, 162, end, 176, x, y, w * part, h)) box(x, y, w * part, h, GOLD, 0f)
    }

    // ---- The dial ----------------------------------------------------------------------------------------------------

    private fun dialX(at: Float, radius: Float, x: Float) = x + radius * cos((135 + 225 * at) * RADIAN)
    private fun dialY(at: Float, radius: Float, y: Float) = y + radius * sin((135 + 225 * at) * RADIAN)

    private fun Pen.arc(x: Float, y: Float, radius: Float, from: Float, to: Float, color: Int, width: Float) {
        if (to <= from) return
        val steps = ((to - from) * 60).toInt() + 1
        path.rewind()
        for (i in 0..steps) {
            val at = from + (to - from) * i / steps
            if (i == 0) path.moveTo(dialX(at, radius, x), dialY(at, radius, y)) else path.lineTo(dialX(at, radius, x), dialY(at, radius, y))
        }
        stroke(color, width)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    /** The scale from 0 to 10, with the nitro as a ring around it, the gear and the speed. */
    private fun Pen.dial(v: GamePanelFrame, left: Float, y: Float, w: Float, h: Float) {
        plate(left, y, w, h)
        val derby = v[Field.Event] == DERBY
        val radius = min(h * .46f, w * if (derby) .28f else .34f) - 22f
        val x = left + radius + 44f
        val middle = y + h * .54f
        val revs = v[Field.Revs] / 10000f
        val right = left + w - 22f
        arc(x, middle, radius + 16f, 0f, 1f, EMPTY, 18f)
        arc(x, middle, radius + 16f, 0f, v[Field.Nitrous] / 1000f, NEEDLE, 18f)
        if (derby) {
            // There the game has no revs and no gear, but shows how his own car is.
            gold("${v[Field.Speed]}", x, middle + radius * .3f, radius * .9f, CENTER, width = radius * 1.5f)
            write(TEXTS, if (v[Field.Miles] != 0) "MPH" else "KPH", x, middle + radius * .75f, 34f, GOLD, CENTER)
            val bar = x + radius + 44f
            write(TEXTS, "DAMAGE", right, middle - 34f, 34f, TEXT, RIGHT, width = right - bar)
            damage(bar, middle - 14f, right - bar, 36f, drivers(v).firstOrNull { it.own }?.left ?: 0)
            return
        }
        arc(x, middle, radius - 2f, 0f, 1f, SCALE, 5f)
        arc(x, middle, radius - 6f, RED_FROM, 1f, RED, 12f)
        for (i in 0..20) {
            val at = i / 20f
            val length = if (i % 2 == 0) 22f else 13f
            val color = if (at > RED_FROM) RED else SCALE
            val inner = radius - length
            line(dialX(at, radius, x), dialY(at, radius, middle), dialX(at, inner, x), dialY(at, inner, middle), color, if (i % 2 == 0) 6f else 4f)
            if (i % 2 == 0) write(TEXTS, "${i / 2}", dialX(at, radius - 42f, x), dialY(at, radius - 42f, middle) + 11f, 32f, SCALE, CENTER)
        }
        val tipX = dialX(revs, radius - 14f, x)
        val tipY = dialY(revs, radius - 14f, middle)
        line(x, middle, tipX, tipY, Pen.BLACK, 16f)
        line(x, middle, tipX, tipY, NEEDLE, 9f)
        disc(x, middle, 22f, HUB)
        stroke(SCALE, 4f)
        canvas.drawCircle(x, middle, 22f, paint)

        write(TEXTS, NeedForSpeedGauges.gear(v[Field.Gear]), right, y + h * .3f, 72f * tall, TEXT, RIGHT)
        write(TEXTS, if (v[Field.Miles] != 0) "MPH" else "KPH", right, y + h * .3f + 44f, 34f, GOLD, RIGHT)
        gold("${v[Field.Speed]}", right, y + h - 24f, min(h * .42f, 170f), RIGHT, width = right - x - 10f)
    }

    // ---- A stunt -----------------------------------------------------------------------------------------------------

    private fun Pen.stunt(v: GamePanelFrame, top: Float, bottom: Float) {
        val whole = 1280f - 2 * LEFT
        val half = (whole - GAP) / 2
        val right = LEFT + half + GAP
        val counts = grow(128f, 176f)
        // The game lists what they have reached only after the first round.
        val drivers = drivers(v).filter { it.last >= 0 }
        val dials = if (drivers.isEmpty()) bottom - top - counts - GAP else grow(312f, 400f)
        val hundredths = v[Field.Aim] in listOf(HIGH_JUMP, FAR_JUMP, TIMED)
        fun number(value: Int) = if (hundredths) "%d.%02d".format(Locale.ROOT, value / 100, value % 100) else "$value"
        val name = when (v[Field.Aim]) {
            HIGH_JUMP -> "HEIGHT"
            FAR_JUMP -> "DISTANCE"
            TIMED -> "TIME"
            else -> "SCORE"
        }
        count(LEFT, top, half, counts, "ROUND", "${v[Field.Lap]}", v[Field.Laps])
        plate(right, top, half, counts)
        write(TEXTS, name, right + 22f, top + 38f, 34f, TEXT)
        reached(number(v[Field.Score]), right + 28f, top + counts - 18f, counts * .72f - 12f, GOLD, Paint.Align.LEFT)

        // Everybody in the order after the last round, as the game lists them then.
        val y = top + counts + GAP
        val h = ((bottom - dials - GAP - y) / drivers.size.coerceAtLeast(1)).coerceAtMost(64f)
        drivers.forEachIndexed { i, driver ->
            val line = y + i * h
            val base = line + h / 2 + 12f
            val color = if (driver.own) GOLD else TEXT
            box(LEFT, line + 1f, whole, h - 2f, if (driver.own) OWN else PLATE, 0f)
            gold("${i + 1}", LEFT + 50f, base, 34f, RIGHT, width = 36f)
            write(TEXTS, driver.name, LEFT + 76f, base, 34f, color, width = half - 90f)
            for ((back, value, x) in listOf(Triple(2, driver.before, right + half * .42f), Triple(1, driver.last, right + half - 20f))) {
                val round = v[Field.Lap] - back
                if (round < 1 || value < 0) continue
                reached(number(value), x, base, 34f, color, RIGHT)
                write(TEXTS, "R$round", x - 160f, base, 32f, DIM, RIGHT)
            }
        }
        angle(v[Field.Dial], LEFT, bottom - dials, half, dials)
        dial(v, right, bottom - dials, half, dials)
    }

    /** How steeply the driver will fly, as on the game's second dial: level on the left, and straight up at the top. */
    private fun Pen.angle(degrees: Int, left: Float, y: Float, w: Float, h: Float) {
        plate(left, y, w, h)
        val x = left + 60f
        val radius = min(h - 130f, w * .7f)
        val base = y + (h + radius) / 2 - 20f
        fun across(at: Float, r: Float) = x + r * cos(at * RADIAN)
        fun up(at: Float, r: Float) = base - r * sin(at * RADIAN)
        path.rewind()
        for (i in 0..30) if (i == 0) path.moveTo(across(0f, radius), up(0f, radius)) else path.lineTo(across(i * 3f, radius), up(i * 3f, radius))
        stroke(SCALE, 6f)
        canvas.drawPath(path, paint)
        for (i in 0..9) {
            val length = if (i % 2 == 0) 26f else 15f
            val inner = radius - length
            line(across(i * 10f, radius), up(i * 10f, radius), across(i * 10f, inner), up(i * 10f, inner), SCALE, if (i % 2 == 0) 6f else 4f)
            if (i % 2 == 0) write(TEXTS, "${i * 10}", across(i * 10f, radius - 54f), up(i * 10f, radius - 54f) + 12f, 32f, SCALE, CENTER)
        }
        val at = degrees.coerceIn(0, 90).toFloat()
        line(x, base, across(at, radius - 10f), up(at, radius - 10f), Pen.BLACK, 16f)
        line(x, base, across(at, radius - 10f), up(at, radius - 10f), NEEDLE, 9f)
        disc(x, base, 20f, HUB)
        gold("$degrees°", left + w - 24f, y + h - 24f, min(h * .3f, 130f), RIGHT)
        write(TEXTS, "ANGLE", left + w - 24f, y + 48f, 34f, TEXT, RIGHT)
    }

    companion object {
        // The fonts, as FlatOut2.cpp makes pictures of them.
        private const val CAPITALS = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ:/!-+'?°"
        val TEXTS = RoadLettering("capitals", CAPITALS, 11, 80, 102, top = 22, base = 74, gap = -2, space = 24, loose = true)
        val DIGITS = RoadLettering("gold", CAPITALS, 11, 120, 153, top = 33, base = 111, gap = -8, space = 36, loose = true)

        const val DRIVERS = 8

        // FlatOutEvent, and the stunts that the game measures.
        private const val STUNT = 2
        private const val DERBY = 3
        private const val HIGH_JUMP = 3
        private const val FAR_JUMP = 9
        private const val TIMED = 10
        private const val FACES = 7
        private const val RADIAN = 0.017453292f

        /** From where on the scale is red. */
        private const val RED_FROM = .8f

        private const val GROUND = 0xff15120d.toInt()
        private const val STRIPE = 0xff1c1811.toInt()
        private const val PLATE = 0xff2b261d.toInt()
        private const val OWN = 0xff544318.toInt()
        private const val TEXT = 0xfff6f2e6.toInt()
        private const val DIM = 0xffa89f8b.toInt()
        private const val GOLD = 0xffffb81c.toInt()
        private const val SCALE = 0xffd8d2c2.toInt()
        private const val HUB = 0xff3a3f4a.toInt()
        private const val NEEDLE = 0xffff8a1e.toInt()
        private const val RED = 0xfff0402a.toInt()
        private const val ARENA = 0xff6d675a.toInt()
        private const val EMPTY = 0xff4a4232.toInt()

        private const val EDGE = 18f
        private const val GAP = 12f
        private const val LEFT = 20f
        private const val MAP_WIDTH = 742f
        private const val FOOT = 52f
        private const val CORNER = 14f
        private const val COLUMN = LEFT + MAP_WIDTH + 14f
        private const val WIDTH = 1280f - 20f - COLUMN
    }
}
