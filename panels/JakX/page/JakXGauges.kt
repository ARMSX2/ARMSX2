// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Jak X, in the letters and with the round displays of the game: the course from above with everybody on it, and beside it the place,
 * the lap and the clock, all drivers in their order, and both weapons with the eco around them.
 *
 * A tap on the course changes between all of it and the part ahead of the car.
 */
internal class JakXGauges : GameGauges() {
    /** The course and the faces of those who drive on it are the first two. */
    override val ofScene: Int get() = GamePanelNative.DISC_PART or (GamePanelNative.DISC_PART shl 1) or (GamePanelNative.DISC_PART shl 2)

    override fun stays(name: String): Boolean = name != "course" && name != "ground" && !name.startsWith("face")

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        val small = textures[LETTERS] ?: return textures
        val pixels = IntArray(small.width * small.height)
        small.getPixels(pixels, 0, small.width, 0, 0, small.width, small.height)
        val large = enlarged(pixels, small.width, small.height)
        return textures - LETTERS + (SHEET.name to
            Bitmap.createBitmap(large, small.width * LARGER, small.height / ROW * HIGHER * LARGER, Bitmap.Config.ARGB_8888))
    }

    private var close = false

    /** Whether the player has changed the view already and knows how. */
    private var tapped = false

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        addAll(listOf(Item.Rank, Item.Lap, Item.Clock, Item.Score, Item.Party, Item.Goal))
        if ("course" in pictures && "ground" in pictures) add(Item.Map)
        if ("field" in pictures) addAll(listOf(Item.Health, Item.Energy, Item.Magic, Item.Weapon, Item.Ammunition))
    }

    override val bar = BarColours(GROUND, SILVER, GOLD)

    /** Dark steel, with the slanted stripes of the game's menus in its corners. */
    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        var y = top - 200f
        while (y < bottom) {
            path.rewind()
            path.moveTo(left, y + 40)
            path.lineTo(left + 40, y)
            path.lineTo(left + 40, y + 34)
            path.lineTo(left, y + 74)
            path.close()
            path.moveTo(right, y + 40)
            path.lineTo(right - 40, y + 80)
            path.lineTo(right - 40, y + 46)
            path.lineTo(right, y + 6)
            path.close()
            fill(STRIPE)
            canvas.drawPath(path, paint)
            y += 74f
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val first = at(0f) + EDGE
        val last = at(800f) - EDGE
        course(v, EDGE, first, MAP_RIGHT, last)

        val x = MAP_RIGHT + GAP
        val x2 = WIDE - EDGE
        // Against a boss the game has nothing of this, only the boss's own display, which stays on its screen.
        if (v[Field.Shown] and NUMBERS == 0 && v[Field.Aim] == 0) return displays(v, x, first, x2, last)
        val head = grow(162f, 190f)
        val dials = grow(236f, 300f)
        header(v, x, first, x2, first + head)
        val table = first + head + GAP
        drivers(v, x, table, x2, last - dials - GAP)
        displays(v, x, last - dials, x2, last)
    }

    // ---- Lettering --------------------------------------------------------------------------------

    /**
     * Text on the baseline [y] in the game's letters, whose capitals are [size] high, with a dark edge as the game has it. It is smaller
     * where it would be wider than [width], and [slanted] like the game's large numbers. A [steady] number stays in place while it
     * runs. Returns how wide it is.
     */
    private fun Pen.say(
        s: String, x: Float, y: Float, size: Float, color: Int, align: Paint.Align = Paint.Align.LEFT, width: Float = Float.MAX_VALUE,
        slanted: Boolean = false, steady: Boolean = false,
    ): Float {
        if (s.isEmpty()) return 0f
        val sheet = if (steady) STEADY else SHEET
        val pixels = pictures.width(sheet, s).toFloat()
        if (pixels <= 0 || s.any { it != ' ' && it !in sheet.characters }) {
            label(s, x, y, size * 1.38f, color, align, bold = true, width = width)
            return min(width, paint.measureText(s))
        }
        val k = min(size / (CAPITAL * LARGER), width / pixels)
        val from = when (align) {
            RIGHT -> x - pixels * k
            CENTER -> x - pixels * k / 2
            else -> x
        }
        val cell = SHEET.width * k
        val high = SHEET.height * k
        val up = y - BASE * LARGER * k
        canvas.save()
        if (slanted) {
            // Turned, stretched and turned back it leans to the right.
            canvas.translate(from, y)
            canvas.rotate(-41.86f)
            canvas.scale(1.1160f, 0.8960f)
            canvas.rotate(48.14f)
            canvas.translate(-from, -y)
        }
        val edge = max(2f, size * .06f)
        pictures.text(canvas, sheet, s, from + edge, up + edge, cell, high, SHADE)
        pictures.text(canvas, sheet, s, from, up, cell, high, color)
        canvas.restore()
        return pixels * k
    }

    /** How wide [say] writes a text. */
    private fun Pen.wide(s: String, size: Float): Float {
        val pixels = pictures.width(SHEET, s)
        if (pixels > 0 && s.all { it == ' ' || it in SHEET.characters }) return pixels * size / (CAPITAL * LARGER)
        paint.textSize = size * 1.38f
        return paint.measureText(s)
    }

    // ---- The course -------------------------------------------------------------------------------

    private fun Pen.pane(x: Float, y: Float, x2: Float, y2: Float) {
        box(x, y, x2 - x, y2 - y, PANE, 26f)
        stroke(COPPER, 4f)
        canvas.drawRoundRect(x + 2, y + 2, x2 - 2, y2 - 2, 26f, 26f, paint)
    }

    private fun Pen.course(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        pane(x, y, x2, y2)
        val ground = pictures.numbers("ground")
        if (v[Field.Scene] == 0 || ground == null || ground.size < 4 || "course" !in pictures) {
            if (v[Field.Scene] == 0) say("No map", (x + x2) / 2, (y + y2) / 2, 30f, SILVER, CENTER)
            return
        }
        onTap(x, y, x2 - x, y2 - y) {
            close = !close
            tapped = true
        }
        canvas.save()
        canvas.clipRect(x + 8, y + 8, x2 - 8, y2 - 8) // the corners of the pane are round
        val whole = fit(ground, x2 - x - 2 * RIM, y2 - y - 2 * RIM)
        val own = List(min(v[Field.Nearby], CARS)) { Car(v, it) }.firstOrNull { it.own }
        if (close && own != null && own.shown) ahead(v, own, ground, max(CLOSE * v[Field.MapSide] / PICTURE, whole * 1.8f), x, y, x2, y2)
        else {
            val left = (x + x2 - (2 * ground[0] + ground[2]) * whole) / 2
            val up = (y + y2 - (2 * ground[1] + ground[3]) * whole) / 2
            course(v, ground, whole, left, up)
            everybody(v, 1f, 0f) { px, py -> left + px * whole to up + py * whole }
        }
        canvas.restore()
        if (!tapped) label(I18n.get("secondScreen.gauges.tapZoom"), x2 - 26, y2 - 24, 27f, SILVER, RIGHT, width = 330f)
    }

    /** The picture with its upper left corner there. That of a road is just as large as the road, and that of an arena is a square. */
    private fun Pen.course(v: GamePanelFrame, ground: FloatArray, k: Float, left: Float, up: Float) {
        val road = v[Field.Scene] and ROAD != 0
        picture("course", left, up, (if (road) ground[2] else PICTURE) * k, (if (road) ground[3] else PICTURE) * k)
    }

    /** What is ahead of the car, which stands low in the picture and points up. */
    private fun Pen.ahead(v: GamePanelFrame, own: Car, ground: FloatArray, k: Float, x: Float, y: Float, x2: Float, y2: Float) {
        val cx = (x + x2) / 2
        val cy = y + (y2 - y) * .7f
        val turn = Math.toRadians(own.heading.toDouble())
        val across = cos(turn).toFloat()
        val along = sin(turn).toFloat()
        canvas.save()
        canvas.rotate(-own.heading.toFloat(), cx, cy)
        course(v, ground, k, cx - own.x * k, cy - own.y * k)
        canvas.restore()
        everybody(v, 1.35f, -own.heading.toFloat()) { px, py ->
            val dx = (px - own.x) * k
            val dy = (py - own.y) * k
            cx + dx * across + dy * along to cy - dx * along + dy * across
        }
    }

    /** The arrows and dots that the game has on its own map, each where [at] puts it. */
    private inline fun Pen.everybody(v: GamePanelFrame, k: Float, turned: Float, at: (Float, Float) -> Pair<Float, Float>) {
        for (i in 0 until min(v[Field.Others], MARKS)) {
            val mark = v.values[Field.Points.ordinal + MARKS_AT + i]
            val (x, y) = at((mark shr 12 and 0xfff).toFloat(), (mark and 0xfff).toFloat())
            val kind = mark shr 24 and 15
            val color = COLOURS.getOrElse(kind) { SILVER }
            if (kind <= RACERS_COLOURS) {
                arrow(x, y, (mark ushr 28) * 22.5f + turned, .9f * k, color)
                continue
            }
            // What is not a car has a dot in a ring, as on the game's map.
            for ((radius, ring) in listOf(14f to SHADE, 10f to color, 7f to SHADE, 3.5f to color)) disc(x, y, radius * k, ring)
        }
        // The first in the race lies above those behind, and the player above all.
        val cars = List(min(v[Field.Nearby], CARS)) { Car(v, it) }.filter { it.shown }
        for (car in cars.reversed().sortedBy { it.own }) {
            val (x, y) = at(car.x, car.y)
            arrow(x, y, car.heading + turned, (if (car.own) 1.25f else .9f) * k, car.color)
        }
    }

    /** A car on the course, which looks to where it goes. */
    private fun Pen.arrow(x: Float, y: Float, heading: Float, size: Float, color: Int) {
        canvas.save()
        canvas.rotate(heading, x, y)
        for ((more, tone) in listOf(7f to SHADE, 0f to color)) {
            path.rewind()
            path.moveTo(x, y - (22 + more * 1.7f) * size)
            path.lineTo(x + (15 + more) * size, y + (16 + more) * size)
            path.lineTo(x - (15 + more) * size, y + (16 + more) * size)
            path.close()
            fill(tone)
            canvas.drawPath(path, paint)
        }
        canvas.restore()
    }

    // ---- Place, lap and time ----------------------------------------------------------------------

    private fun Pen.header(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        pane(x, y, x2, y2)
        val high = y2 - y
        val from = x + 24
        val until = x2 - 22
        val shown = v[Field.Shown]
        val clock = shown and CLOCK != 0
        val bonus = shown and BONUS != 0
        val lap = bonus || shown and LAP != 0
        val laps = if (v[Field.Laps] > 0) "/${v[Field.Laps]}" else ""
        // On the left is what counts in this event, and on the right the lap above the time.
        val first = if (shown and RANK != 0) RANK else if (shown and POINTS != 0) POINTS else if (lap) LAP else 0
        val low = y2 - high * .2f
        when (first) {
            RANK -> {
                val size = high * .56f
                val wide = say("${v[Field.Rank]}", from + 4, low, size, ORANGE, slanted = true)
                say(suffix(v[Field.Rank]), from + wide + size * .22f, y + high * .24f + size * .36f, size * .36f, ORANGE, slanted = true)
            }
            POINTS -> {
                say("Score", from, y + 40, CAPTION, GOLD)
                say("${v[Field.Score]}", from, low, high * .36f, RED, width = if (clock) LEFT else until - from)
            }
            LAP -> {
                say("Lap", from, y + 40, CAPTION, GOLD)
                val wide = say("${v[Field.Lap]}", from, low, high * .36f, GREEN, width = LEFT - 60)
                say(laps, from + wide + 6, low, high * .24f, GREEN, width = LEFT - wide - 6)
            }
        }
        val above = lap && first != LAP
        if (above) {
            val base = y + 18 + high * .22f
            val rest = say(laps, until, base, high * .17f, GREEN, RIGHT)
            val wide = say((if (bonus) "x" else "") + v[Field.Lap], until - rest - 4, base, high * .22f, GREEN, RIGHT)
            say(if (bonus) "Lap Bonus" else "Lap", until - rest - wide - 18, base, CAPTION, GOLD, RIGHT)
        }
        if (clock) {
            val ms = v[Field.LapTime]
            val size = high * if (above) .2f else if (first != 0) .27f else .36f
            val base = if (above) y2 - high * .13f else low
            val color = if (shown and LAST_SECONDS != 0) RED else INK
            val rest = say(hundredths(ms), until, base, size * .72f, color, RIGHT, steady = true) + 4
            say(minutes(ms), until - rest, base, size, color, RIGHT, until - rest - from - if (first != 0) LEFT + 12 else 0f, steady = true)
            if (first != 0) say("Time", until, base - size - 13, CAPTION, GOLD, RIGHT) else say("Time", from, y + 40, CAPTION, GOLD)
        }
    }

    // ---- The drivers ------------------------------------------------------------------------------

    private fun Pen.drivers(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        val listed = v[Field.Shown] and (SCORES or RACERS) != 0
        val cars = if (listed) List(min(v[Field.Nearby], CARS)) { Car(v, it) } else emptyList()
        val medal = v[Field.Aim] != 0
        val step = min((y2 - y) / CARS, 82f)
        val until = if (medal && listed) y + step * cars.size + 8 else y2
        if (medal) aim(v, x, if (listed) until + GAP else y, x2, y2)
        if (!listed) {
            if (!medal) pane(x, y, x2, y2)
            return
        }
        pane(x, y, x2, until)
        val room = (until - y - 12) / max(cars.size, if (medal) 1 else CARS)
        val scores = v[Field.Shown] and SCORES != 0
        cars.forEachIndexed { i, car ->
            val top = y + 6 + room * i
            val base = top + room / 2 + 12
            if (car.own) box(x + 8, top + 2, x2 - x - 16, room - 4, OWN, 18f)
            say("${car.rank}", x + 24, base + 3, 30f, ORANGE, slanted = true)
            val face = min(room + 6, 76f)
            val wide = face * FACE
            if (!picture("face${car.driver}", x + 58, top + (room - face) / 2, wide, face)) disc(x + 58 + wide / 2, top + room / 2, 18f, car.color)
            val from = x + 66 + wide
            val end = if (scores) x2 - 24 - say("${car.score}", x2 - 24, base, 26f, INK, RIGHT) - 12 else x2 - 24
            disc(from + 8, top + room / 2, 10f, SHADE)
            disc(from + 8, top + room / 2, 8f, if (car.out) DIM else car.color)
            val name = shortened(car.name, end - from - 26) { wide(it, 25f) }
            say(name, from + 26, base, 25f, if (car.out) DIM else INK)
        }
    }

    /** What the next medal takes, in points or in seconds, or how many points the best of the others has. */
    private fun Pen.aim(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        if (y2 - y < 90) return
        pane(x, y, x2, y2)
        val aim = v[Field.Aim]
        if (aim == TEAMS) return teams(v, x, y, x2, y2)
        val medal = v[Field.Medal].coerceIn(MEDALS.indices)
        val high = min(y2 - y - 30, 210f)
        val drawn = aim <= SECONDS && picture("medal$medal", x + 14, (y + y2 - high) / 2, high, high)
        val from = if (drawn) x + high + 24 else x + 30
        val until = x2 - 24
        val middle = (y + y2) / 2
        val (name, color) = if (aim <= SECONDS) MEDALS[medal] else (if (aim == LEADER) "Leader" else "2nd Place") to GOLD
        val count = v[Field.AimCount]
        val large = if (drawn) 1f else 1.5f
        say(name, from, middle - 16 * large, 32f * large, color, width = until - from)
        val number = if (aim <= SECONDS) INK else COLOURS.getOrElse(v[Field.Medal]) { INK }
        say(if (aim == SECONDS) minutes(count * 1000) else "$count", from, middle + 60 * large, 56f * large, number, width = until - from)
    }

    /** The points of both teams, each in a frame of its colour. As in the game's display the player's own is the larger one on the right. */
    private fun Pen.teams(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        val middle = (y + y2) / 2
        val split = x + (x2 - x) * .43f
        fun team(points: Int, first: Boolean, left: Float, right: Float, high: Float) {
            val color = if (first) RED else COLOURS[2]
            stroke(color, 5f)
            canvas.drawRoundRect(left, middle - high / 2, right, middle + high / 2, 22f, 22f, paint)
            say("$points", (left + right) / 2, middle + high * .22f, high * .55f, color, CENTER, width = right - left - 20)
        }
        val high = min(y2 - y - 40, 190f)
        val first = v[Field.Medal] == 1
        team(v[Field.AimCount], !first, x + 24, split - 10, high * .72f)
        team(v[Field.Score], first, split + 10, x2 - 24, high)
    }

    // ---- The weapons and the eco ------------------------------------------------------------------

    private fun Pen.displays(v: GamePanelFrame, x: Float, y: Float, x2: Float, y2: Float) {
        pane(x, y, x2, y2)
        val above = y2 - y > x2 - x // one above the other where there is room for it
        val middle = (x + x2) / 2
        val half = (y + y2) / 2
        val dark = v[Field.DarkEco]
        display(v[Field.Held], v[Field.Clip], "Health", v[Field.Health], GREEN, dark, x + 6, if (above) y + 14 else y, if (above) x2 - 6 else middle, if (above) half else y2)
        display(v[Field.Equipped], v[Field.Reserve], "Turbo", v[Field.Boost], BLUE, dark, if (above) x + 6 else middle, if (above) half else y, x2 - 6, y2)
    }

    /** One of the game's round displays: the weapon in the middle, around it the dark eco and then the display's own [share]. */
    private fun Pen.display(
        held: Int, rounds: Int, name: String, share: Int, color: Int, dark: Int, x: Float, y: Float, x2: Float, y2: Float,
    ) {
        val cx = (x + x2) / 2
        val radius = min((x2 - x) / 2 - 16, (y2 - y - 52) / 2)
        val cy = y + (y2 - y - 40) / 2
        val charged = dark >= 1000
        ring(cx, cy, radius - 9, 18f, share, color)
        ring(cx, cy, radius - 29, 12f, dark, if (charged) GLOW else PURPLE)
        val size = (radius - 38) * 2
        val inner = size * 64 / 54 // the texture has a rim without anything
        val field = if (held and YELLOW != 0) "yellow" else if (held and RED_ECO != 0) "red" else "field"
        if (!picture(field, cx - inner / 2, cy - inner / 2, inner, inner)) disc(cx, cy, size / 2, SHADE)
        picture("weapon${held and 0xff}", cx - size * .62f, cy - size * .62f, size * 1.24f, size * 1.24f)
        // In the opening of the ring.
        if (rounds >= 0) {
            box(cx - 36, cy + radius - 36, 72f, 42f, SHADE, 20f)
            say("$rounds", cx, cy + radius - 3, 25f, GREEN, CENTER)
        }
        say(name, cx, y2 - 16, 21f, GOLD, CENTER)
    }

    /** A gauge around a point that begins at the bottom and is open there. */
    private fun Pen.ring(x: Float, y: Float, radius: Float, width: Float, share: Int, color: Int) {
        val part = share.coerceIn(0, 1000) / 1000f
        arc(x, y, radius, 1f, SHADE, width + 4)
        arc(x, y, radius, 1f, EMPTY, width)
        if (part > .01f) arc(x, y, radius, part, color, width)
    }

    private fun Pen.arc(x: Float, y: Float, radius: Float, part: Float, color: Int, width: Float) {
        path.rewind()
        val pieces = max(2, (ARC * part).toInt())
        for (i in 0..pieces) {
            val a = Math.toRadians(130.0 + 280.0 * part * i / pieces)
            val px = x + radius * cos(a).toFloat()
            val py = y + radius * sin(a).toFloat()
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        stroke(color, width)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    /** One of the drivers, by the place in the race. */
    internal class Car(v: GamePanelFrame, index: Int) {
        private val at = Field.Points.ordinal + index * CAR_SIZE
        private val place = v.values[at]
        private val who = v.values[at + 1]
        val shown = place >= 0
        val x = (place ushr 16) / PIXEL
        val y = (place and 0xffff) / PIXEL
        val rank = who and 31
        val driver = who shr 5 and 31
        val own = who and 0x400 != 0
        val out = who and 0x800 != 0
        val color = COLOURS.getOrElse(who shr 12 and 15) { SILVER }
        val heading = who shr 16 and 0x1ff
        val score = v.values[at + 2]
        val name = (0 until NAME * 4).map { v.values[at + 3 + it / 4] ushr it % 4 * 8 and 255 }.takeWhile { it != 0 }.joinToString("") { it.toChar().toString() }
    }

    internal companion object {
        const val WIDE = GamePanelFit.WIDTH.toFloat()
        const val EDGE = 14f
        const val GAP = 10f
        const val MAP_RIGHT = 806f
        const val RIM = 34f
        const val CAPTION = 20f
        const val ARC = 56 // pieces of a whole one

        /** Units of the page to a metre in the near view, and the pixels that Field.MapSide is for. */
        const val CLOSE = 1.15f
        const val PICTURE = 1024f

        /** A face is as wide as this times its height, by which the game makes its pixels wider. */
        const val FACE = 1.4f

        // As in GamePanels.h.
        const val ROAD = 0x80 // in Scene
        const val RANK = 1
        const val LAP = 2
        const val CLOCK = 4
        const val POINTS = 32
        const val RACERS = 128
        const val SCORES = 256
        const val LAST_SECONDS = 512
        const val LEFT = 172f // how wide the left part of the header can be
        const val BONUS = 1024
        const val NUMBERS = RANK or LAP or CLOCK or POINTS or RACERS or SCORES or BONUS
        const val SECONDS = 2 // of what Aim is
        const val LEADER = 3
        const val TEAMS = 5
        const val YELLOW = 0x100
        const val RED_ECO = 0x200
        const val CARS = 6
        const val CAR_SIZE = 6
        const val NAME = 3
        const val PIXEL = 16f
        const val MARKS_AT = CARS * CAR_SIZE
        const val MARKS = 28

        const val GROUND = 0xff0d1013.toInt()
        const val STRIPE = 0xff17150f.toInt()
        const val PANE = 0xff181d22.toInt()
        const val COPPER = 0xffa8692c.toInt()
        const val GOLD = 0xffe8d23a.toInt()
        const val SILVER = 0xffb4bcc6.toInt()
        const val INK = 0xfff2f3f5.toInt()
        const val DIM = 0xff6b737c.toInt()
        const val SHADE = 0xff050608.toInt()
        const val EMPTY = 0xff2b3238.toInt()
        const val OWN = 0xff3b2a17.toInt()
        const val ORANGE = 0xffff7a1a.toInt()
        const val GREEN = 0xff33cf4e.toInt()
        const val RED = 0xffff3a24.toInt()
        const val BLUE = 0xff2f9cff.toInt()
        const val PURPLE = 0xff8a45e0.toInt()
        const val GLOW = 0xffd9a4ff.toInt()

        /** By the game's own numbers for what is on its map, in the colours that it gives them there: the drivers and then the rest. */
        const val RACERS_COLOURS = 7
        val COLOURS = intArrayOf(
            SILVER, 0xffff6a18.toInt(), 0xff2080ff.toInt(), 0xff80ff80.toInt(), 0xff00e8e8.toInt(), 0xffffffff.toInt(), 0xffffe400.toInt(), 0xffe6e6e6.toInt(),
            0xff4ce64c.toInt(), 0xff4ce64c.toInt(), 0xffe60000.toInt(), 0xff3050ff.toInt(), 0xffe6e6e6.toInt(), 0xff4a4ae0.toInt(), 0xffe60000.toInt(),
        )

        val MEDALS = listOf("Bronze" to 0xffd98a4a.toInt(), "Silver" to 0xffd3dde8.toInt(), "Gold" to 0xffffcf3a.toInt())

        // ---- The game's letters ----

        const val LETTERS = "letters"
        const val LARGER = 3
        const val CELL = 24
        const val ROW = 32
        const val COLUMNS = 10

        /** The height of a capital and where the letters stand in a cell, in pixels of the game's own sheet. */
        const val CAPITAL = 22f
        const val BASE = 27f

        /** The sheet begins with the sign of number 6. Those that are no letters or are something else there have no place in it. */
        val SHEET = Sheet(
            "large letters",
            String(CharArray(COLUMNS * 13) { i -> (i + 6).toChar().let { if (it in " !(),-./:?+%" || it.isLetterOrDigit() && it.code < 0x7f) it else '\u0000' } }),
            COLUMNS, CELL * LARGER, HIGHER * LARGER, shaped = true, gap = 2 * LARGER, space = 9 * LARGER, loose = true,
        )

        /** The same with one width for all digits. */
        val STEADY = Sheet(SHEET.name, SHEET.characters, COLUMNS, SHEET.width, SHEET.height, shaped = true, gap = SHEET.gap, space = SHEET.space)

        /** These four are higher in their cells than they stand in a line. The larger sheet has them in their places, and higher cells. */
        private const val LOWER = "gpqy"
        private const val LOWERED = 7
        const val HIGHER = 40

        /** The sheet [LARGER] times as large with sharp edges, as the page shows its letters several times as large as the game. */
        fun enlarged(pixels: IntArray, width: Int, height: Int): IntArray {
            val rows = height / ROW * HIGHER
            val shapes = IntArray(width * rows)
            for (y in 0 until height / ROW * ROW) for (x in 0 until width) {
                val lower = (y / ROW * COLUMNS + x / CELL + 6).toChar() in LOWER && x < COLUMNS * CELL
                shapes[(y / ROW * HIGHER + y % ROW + if (lower) LOWERED else 0) * width + x] = pixels[y * width + x] ushr 24
            }
            val made = IntArray(shapes.size * LARGER * LARGER)
            for (y in 0 until rows * LARGER) for (x in 0 until width * LARGER) {
                // Between the middles of four pixels.
                val fx = ((x + .5f) / LARGER - .5f).coerceIn(0f, width - 1.001f)
                val fy = ((y + .5f) / LARGER - .5f).coerceIn(0f, rows - 1.001f)
                val at = fy.toInt() * width + fx.toInt()
                val right = fx - fx.toInt()
                val down = fy - fy.toInt()
                val upper = shapes[at] + (shapes[at + 1] - shapes[at]) * right
                val under = shapes[at + width] + (shapes[at + width + 1] - shapes[at + width]) * right
                val alpha = ((upper + (under - upper) * down - 110) * 2.2f + 128).toInt().coerceIn(0, 255)
                made[y * width * LARGER + x] = alpha shl 24 or 0xffffff
            }
            return made
        }

        /** As much of a name as there is room for. Smaller letters could not be read. */
        fun shortened(name: String, width: Float, measure: (String) -> Float): String {
            val size = (name.length downTo 1).firstOrNull { measure(name.take(it)) <= width } ?: 0
            return name.take(size).trimEnd()
        }

        fun suffix(rank: Int): String = listOf("ST", "ND", "RD").getOrElse(rank - 1) { "TH" }

        /** The game's clock, cut off and not rounded: minutes and seconds, and the rest that it writes smaller. */
        fun minutes(ms: Int): String = String.format(Locale.ROOT, "%d:%02d", ms / 60000, ms / 1000 % 60)

        fun hundredths(ms: Int): String = String.format(Locale.ROOT, ":%02d", ms / 10 % 100)

        /** How large a pixel of the picture can be for the part [ground] of it to fit in. */
        fun fit(ground: FloatArray, width: Float, height: Float): Float = min(width / max(1f, ground[2]), height / max(1f, ground[3]))
    }
}
