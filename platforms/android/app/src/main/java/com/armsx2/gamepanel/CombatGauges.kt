// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Shader
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Battlefield 2: Modern Combat. The map of the mission with the game's own radar on it, which a tap makes as large as the map, and
 * beside it the soldier or his vehicle, the weapon in hand and the others, the score and the clock. Below the map stand the
 * goals from the pause menu. The page never knows more than the radar shows: what is beyond its reach is on its edge.
 */
internal class CombatGauges : GameGauges() {
    override val bar = BarColours(GROUND, INK, TEAL)

    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Health, Item.Weapon, Item.Ammunition, Item.Score, Item.Clock, Item.Rank) + if ("map" in pictures) setOf(Item.Map) else emptySet()

    /** The texts and the areas to look at come again when the mission has other goals. The emulator's side has them as its second picture. */
    override val changing: Int get() = GamePanelNative.DISC_PART shl 2
    override fun painted(v: GamePanelFrame): Int = v[Field.Goals]

    /** Whether the radar has the room of the map. */
    private var near = false

    /** Whether all goals are shown instead of the first ones. */
    private var listed = false

    override fun reset() {
        listed = false
    }

    private var from: FloatArray? = null
    private var lines = emptyList<String>()
    private val outline = Path()

    private fun read(pictures: Pictures) {
        val rows = pictures.numbers("lines")
        if (rows === from) return
        from = rows
        lines = List((rows?.size ?: 0) / LINE) { row ->
            String(CharArray(LINE * 4) { (rows!![row * LINE + it / 4].toRawBits() ushr it % 4 * 8 and 0xff).toChar() }).substringBefore('\u0000').trim()
        }
    }

    // ---- The ground, the letters and the frames ----

    override fun Pen.ground() {
        fill(0xffffffff.toInt())
        paint.shader = LinearGradient(0f, top, 0f, bottom, 0xff0a1a24.toInt(), 0xff050b10.toInt(), Shader.TileMode.CLAMP)
        canvas.drawRect(left, top, right, bottom, paint)
        paint.shader = null
        var x = 0f
        while (x < right) {
            line(x, top, x, bottom, 0x12a0e0f0, 2f)
            x += 40f
        }
        var y = 0f
        while (y > top) y -= 40f
        while (y < bottom) {
            line(left, y, right, y, 0x12a0e0f0, 2f)
            y += 40f
        }
    }

    /** Writes in the game's letters. [y] is the line they stand on and [h] the height of a capital. Returns how wide the text is. */
    private fun Pen.write(
        text: String, x: Float, y: Float, h: Float, color: Int = INK, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
    ): Float {
        val wide = pictures.numbers("wide")
        if (wide == null || "letters" !in pictures || text.any { it.code !in FIRST until FIRST + wide.size }) {
            label(text, x, y, h * 1.4f, color, align, width = room)
            return min(room, paint.measureText(text))
        }
        val k = h / CAPITAL
        val natural = text.sumOf { wide[it.code - FIRST].toDouble() }.toFloat() * k
        val slim = min(1f, room / max(natural, 1f))
        var at = x - when (align) {
            RIGHT -> natural * slim
            CENTER -> natural * slim / 2
            else -> 0f
        }
        for (letter in text) {
            val cell = letter.code - FIRST
            val left = cell % LETTERS * LETTER_WIDTH
            val top = cell / LETTERS * LETTER_HEIGHT
            if (letter != ' ') {
                pictures.part(
                    canvas, "letters", left, top, left + LETTER_WIDTH, top + LETTER_HEIGHT,
                    at - k * slim, y - LETTER_LINE * k, LETTER_WIDTH * k * slim, LETTER_HEIGHT * k, color,
                )
            }
            at += wide[cell] * k * slim
        }
        return natural * slim
    }

    /** A plate like those of the game's menus. */
    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float, title: String = "") {
        box(x, y, w, h, 0xd00a2830.toInt(), 0f)
        stroke(0xff1c6a74.toInt(), 2f)
        canvas.drawRect(x + 1f, y + 1f, x + w - 1f, y + h - 1f, paint)
        box(x, y, w, 5f, TEAL, 0f)
        box(x + w - 34f, y + 12f, 22f, 5f, TEAL, 0f)
        if (title.isNotEmpty()) write(title, x + 16f, y + 36f, 19f, PALE)
    }

    /** One of the game's signs around a point, [k] units for each of its pixels. */
    private fun Pen.sign(number: Int, x: Float, y: Float, k: Float, color: Int = 0): Boolean {
        val left = number % SIGNS * SIGN
        val top = number / SIGNS * SIGN
        val there = pictures.part(canvas, "signs", left, top, left + SIGN, top + SIGN, x - SIGN * k / 2, y - SIGN * k / 2, SIGN * k, SIGN * k)
        // The colour goes over the light part, and the dark edge stays.
        if (color != 0) pictures.part(canvas, "fills", left, top, left + SIGN, top + SIGN, x - SIGN * k / 2, y - SIGN * k / 2, SIGN * k, SIGN * k, color)
        return there
    }

    // ---- The page ----

    override fun Pen.draw(v: GamePanelFrame) {
        read(pictures)
        val height = bottom - top - 2 * EDGE
        val goals = grow(130f, 236f)
        val side = height - goals - GAP
        val y = top + EDGE
        val high = bottom - EDGE
        val goalLines = lines.drop(2)
        if (listed && goalLines.isNotEmpty()) {
            goals(v, goalLines, EDGE, y, side, height)
        } else {
            map(v, EDGE, y, side)
            goals(v, goalLines, EDGE, y + side + GAP, side, goals)
        }

        val x = EDGE + side + GAP
        val w = WIDTH - EDGE - x
        val head = grow(112f, 124f)
        heading(x, y, w, head, v)
        val score = grow(136f, 158f)
        score(v, x, y + head + GAP, w, score)
        val from = y + head + score + 2 * GAP
        if (v[Field.Vehicle] != 0) {
            val gun = if (v[Field.Held] >= 0) grow(250f, 310f) else 0f
            ride(v, x, from, w, high - from - gun - if (gun > 0) GAP else 0f)
            if (gun > 0) {
                plate(x, high - gun, w, gun)
                hand(v[Field.Held], v[Field.Clip], -1, x, high - gun, w, gun)
            }
            return
        }
        val soldier = grow(172f, 204f)
        soldier(v, x, from, w, soldier)
        val carried = List(v[Field.Weapons].coerceIn(0, CARRIED)) { Carried(v.values[Field.Points.ordinal + it]) }
        val others = carried.filterIndexed { i, _ -> i != v[Field.Selected] }
        val row = if (others.isEmpty()) 0f else grow(130f, 160f)
        val gun = from + soldier + GAP
        val room = high - gun - row - if (row > 0) GAP else 0f
        plate(x, gun, w, room)
        if (v[Field.Held] >= 0) {
            hand(v[Field.Held], v[Field.Clip], -1, x, gun, w, room) // of a fixed gun, at which he has none of his own
        } else {
            carried.getOrNull(v[Field.Selected])?.let { hand(it.picture, it.loaded, it.spare, x, gun, w, room) }
        }
        if (row > 0) others(others, x, high - row, w, row)
    }

    /** A weapon as the reading has it, with -1 for rounds that it does not need. */
    private class Carried(value: Int) {
        val picture = value and 0x3f
        val loaded = (value ushr 6 and 0x3ff).let { if (it == 0x3ff) -1 else it }
        val spare = (value ushr 16 and 0x3fff).let { if (it == 0x3fff) -1 else it }
    }

    /** His rank and name before the picture that the game has below its menus, and the clock. */
    private fun Pen.heading(x: Float, y: Float, w: Float, h: Float, v: GamePanelFrame) {
        val rows = (BAND_WIDTH * h / w).roundToInt().coerceAtMost(BAND_HEIGHT)
        if (!pictures.part(canvas, "band", 0, BAND_HEIGHT - rows, BAND_WIDTH, BAND_HEIGHT, x, y, w, h)) box(x, y, w, h, 0xff2a2210.toInt(), 0f)
        box(x, y, w, h, 0x70000000, 0f)
        val side = 168f
        box(x + w - side - 12f, y + 14f, side, h - 28f, 0xb0000000.toInt(), 0f)
        stroke(0xff8a8a80.toInt(), 3f)
        canvas.drawRect(x + w - side - 12f, y + 14f, x + w - 12f, y + h - 14f, paint)
        val middle = x + w - 12f - side / 2
        val left = v[Field.TimeLeft] / 100
        if (left > 0) {
            // What a mission counts down, above the time that he has played.
            write(time(left), middle, y + h / 2 - 2f, 30f, GOLD, CENTER, side - 20f)
            write(time(v[Field.Played]), middle, y + h - 22f, 23f, PALE, CENTER, side - 20f)
        } else {
            write(time(v[Field.Played]), middle, y + h / 2 + 20f, 40f, INK, CENTER, side - 20f)
        }
        val room = w - side - 44f
        write(lines.getOrElse(0) { "" }, x + 16f, y + h * .42f, 24f, GOLD, room = room)
        write(lines.getOrElse(1) { "" }, x + 16f, y + h * .82f, 30f, INK, room = room)
    }

    private fun time(seconds: Int): String = String.format(Locale.ROOT, "%02d:%02d", seconds / 60, seconds % 60)

    /** The points, how many times they count, and the ring of the radar that fills while he shoots well, as a bar. */
    private fun Pen.score(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        plate(x, y, w, h, "SCORE")
        val effort = v[Field.Effort]
        val right = if (effort != 0) x + w - h - 6f else x + w - 16f
        if (effort != 0) effort(effort, x + w - h / 2 - 4f, y + h / 2 + 2f, h * .43f)
        val factor = v[Field.Factor]
        val line = y + h * .66f
        val size = write(String.format(Locale.ROOT, "%06d", v[Field.Score]), x + 16f, line, h * .3f, INK, room = right - x - if (factor > 1) 112f else 20f)
        if (factor > 1) {
            val at = x + 16f + size + 22f
            if (!sign(MULTIPLY, at, line - h * .15f, 1.7f) || !sign(MULTIPLY + factor, at + 42f, line - h * .15f, 1.9f)) {
                label("x$factor", at - 8f, line, h * .4f, GOLD, bold = true, width = 80f)
            }
        }
        val bar = y + h - 34f
        write("BOOST", x + 16f, bar + 19f, 19f, PALE)
        val step = (right - x - 108f) / BOOSTS
        for (i in 0 until BOOSTS) {
            val part = ((v[Field.Boost] - i * 1000) / 1000f).coerceIn(0f, 1f)
            box(x + 108f + i * step, bar, step - 6f, 18f, 0xff20343c.toInt(), 0f)
            if (part > 0) box(x + 108f + i * step, bar, (step - 6f) * part, 18f, if (part == 1f) INK else 0xffa8d8e0.toInt(), 0f)
        }
    }

    /** The game's gauge of the battle: a ring of 20 parts that fills from below, and the wedges in it. */
    private fun Pen.effort(value: Int, x: Float, y: Float, radius: Float) {
        val width = radius * .22f
        if (value and EFFORT_RING != 0) {
            val lit = ((value ushr 8) * 10 / 100f).roundToInt()
            val rest = if (value and EFFORT_FOES != 0) FOE else 0xff4a4a46.toInt()
            // From the lowest point to both sides.
            for (i in 0 until 20) arc(x, y, radius - width / 2, 180f + i * 18f + 3f, 12f, width, if ((if (i < 10) i else 19 - i) < lit) FRIEND else rest)
        }
        if (value and EFFORT_WEDGES == 0) return
        val wedges = (value ushr 4 and 0xf).coerceAtMost(6)
        // The wedges take up 52 pixels in the middle of their picture.
        val k = radius * 1.3f / 52f
        val cell = WEDGES
        if (!pictures.part(canvas, "wedges", wedges * cell, 0, (wedges + 1) * cell, cell, x - cell * k / 2, y - cell * k / 2, cell * k, cell * k)) {
            write("$wedges", x, y + radius * .3f, radius * .6f, INK, CENTER)
        }
    }

    /** A part of a ring: degrees clockwise from its highest point. */
    private fun Pen.arc(x: Float, y: Float, radius: Float, from: Float, sweep: Float, width: Float, color: Int) {
        path.rewind()
        curve(x, y, radius, from, sweep, false)
        stroke(color, width)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    private fun Pen.curve(x: Float, y: Float, radius: Float, from: Float, sweep: Float, joined: Boolean) {
        val steps = max(2, (sweep / 5f).roundToInt())
        for (i in 0..steps) {
            val angle = Math.toRadians((from + sweep * i / steps).toDouble())
            val px = x + radius * Math.sin(angle).toFloat()
            val py = y - radius * Math.cos(angle).toFloat()
            if (i == 0 && !joined) path.moveTo(px, py) else path.lineTo(px, py)
        }
    }

    /** The parts of the game's health bar, which has as many whatever the most is. */
    private fun Pen.health(value: Int, x: Float, y: Float, w: Float, h: Float, lit: Int, off: Int) {
        val step = w / PARTS
        for (i in 0 until PARTS) {
            val part = (value * PARTS / 1000f - i).coerceIn(0f, 1f)
            box(x + i * step, y, step * .82f, h, off, 0f)
            if (part > 0) box(x + i * step, y, step * .82f * part, h, lit, 0f)
        }
    }

    private fun Pen.soldier(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        plate(x, y, w, h)
        // As the game has them: the pose above the kind of soldier, and the bar over a ruler.
        val k = h / 50f
        sign(v[Field.Kit] - 1, x + 20f + 14f * k, y + h - 16f * k, k)
        sign(POSES + v[Field.Pose], x + 20f + 14f * k, y + 12f * k, k)
        val left = x + 20f + 40f * k
        val right = x + w - 24f
        val (lit, off) = shades(v[Field.Health])
        health(v[Field.Health], left, y + h * .3f, right - left, h * .24f, lit, off)
        ruler(left, y + h * .62f, right - left, h * .2f)
    }

    private fun shades(health: Int): Pair<Int, Int> = when {
        health > 600 -> 0xff4eaf44.toInt() to 0xff0c3a0c.toInt()
        health > 300 -> 0xfff8e364.toInt() to 0xff50500a.toInt()
        else -> 0xffd82020.toInt() to 0xff500505.toInt()
    }

    private fun Pen.ruler(x: Float, y: Float, w: Float, h: Float) {
        line(x, y, x + w, y, INK, 3f)
        for (i in 0..PARTS * 2) line(x + w * i / (PARTS * 2), y, x + w * i / (PARTS * 2), y + if (i % 12 == 0) h else h * .55f, INK, 3f)
    }

    /** The vehicle he is in, how whole it and he are, and which of its seats are taken. */
    private fun Pen.ride(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        plate(x, y, w, h)
        val bars = min(h * .42f, 190f)
        val names = pictures.numbers("names")
        val row = names?.indexOfFirst { it.toRawBits() == v[Field.Vehicle] } ?: -1
        val seats = List(SEATS) { v[Field.Seats] ushr it * 2 and 3 }.filter { it != 0 }
        val room = h - bars - 24f
        val k = min((w - 150f) / CAR_WIDTH, room / CAR_HEIGHT)
        if (row >= 0) pictures.cell(canvas, "vehicles", row, 4, CAR_WIDTH, CAR_HEIGHT, x + 24f, y + 16f + (room - CAR_HEIGHT * k) / 2, CAR_WIDTH * k, CAR_HEIGHT * k)
        val columns = if (seats.size > 4) 2 else 1
        val step = min(room / ((seats.size + columns - 1) / columns).coerceAtLeast(1), 58f)
        for ((i, seat) in seats.withIndex()) {
            val sx = x + w - 34f - (columns - 1 - i % columns) * 52f
            val sy = y + 24f + step * (i / columns) + step / 2
            if (!sign(if (seat == 2) SEAT_TAKEN else SEAT_FREE, sx, sy, min(step / 13f, 4f), if (seat == 2) FRIEND else 0xff909090.toInt())) {
                box(sx - 18f, sy - 20f, 36f, 40f, if (seat == 2) FRIEND else 0xff506068.toInt(), 4f)
            }
        }
        val bar = (bars - 34f) / 2
        val left = x + 24f
        val from = y + h - bars
        val wide = w - 48f
        health(v[Field.Condition], left, from, wide, bar, 0xff5c74c4.toInt(), 0xff20263c.toInt())
        val (lit, off) = shades(v[Field.Health])
        // His own is the smaller one, with his sign before it.
        val sign = bar + 14f
        sign(v[Field.Kit] - 1, left + sign / 2, from + bar + 16f + bar / 2, sign / 30f)
        health(v[Field.Health], left + sign + 10f, from + bar + 16f, wide - sign - 10f, bar, lit, off)
    }

    /** The weapon in hand, or the vehicle's. */
    private fun Pen.hand(picture: Int, loaded: Int, spare: Int, x: Float, y: Float, w: Float, h: Float) {
        val numbers = if (loaded < 0) 0f else min(h * .4f, 112f)
        val k = min(w * .84f / GUN_WIDTH, (h - numbers * .85f - 30f) / GUN_HEIGHT)
        gun(picture, x + w * .46f, y + 16f + GUN_HEIGHT * k / 2, k)
        if (loaded < 0) return
        val line = y + h - 24f
        val color = if (loaded == 0) FOE else INK
        val size = numbers * .68f
        if (spare < 0) {
            write("$loaded", x + w - 24f, line, size, color, RIGHT)
        } else {
            val wide = write("$spare", x + w - 24f, line, size * .72f, PALE, RIGHT)
            line(x + w - 24f - wide - 18f, line - size, x + w - 24f - wide - 18f, line + 4f, PALE, 4f)
            write("$loaded", x + w - 24f - wide - 38f, line, size, color, RIGHT)
        }
    }

    private fun Pen.gun(picture: Int, x: Float, y: Float, k: Float): Boolean =
        pictures.cell(canvas, "weapons", picture, GUNS, GUN_WIDTH, GUN_HEIGHT, x - GUN_WIDTH * k / 2, y - GUN_HEIGHT * k / 2, GUN_WIDTH * k, GUN_HEIGHT * k)

    private fun Pen.others(all: List<Carried>, x: Float, y: Float, w: Float, h: Float) {
        val step = (w + 10f) / all.size.coerceAtLeast(2)
        for ((i, weapon) in all.withIndex()) {
            val left = x + i * step
            val wide = step - 10f
            plate(left, y, wide, h)
            val color = if (weapon.loaded == 0) FOE else INK
            val loaded = if (weapon.loaded < 0) "" else "${weapon.loaded}"
            // In a narrow place what he has in reserve is below what is loaded.
            val two = wide < 120f
            val under = if (two) 98f else 58f
            gun(weapon.picture, left + wide / 2, y + 12f + (h - under) / 2, min((wide - 20f) / GUN_WIDTH, (h - under - 8f) / GUN_HEIGHT))
            if (weapon.spare < 0) {
                write(loaded, left + wide - 12f, y + h - 14f, 26f, color, RIGHT, wide - 20f)
            } else if (two) {
                write(loaded, left + wide - 12f, y + h - 54f, 26f, color, RIGHT, wide - 20f)
                write("${weapon.spare}", left + wide - 12f, y + h - 14f, 26f, PALE, RIGHT, wide - 20f)
            } else {
                write("$loaded|${weapon.spare}", left + wide - 12f, y + h - 14f, 26f, color, RIGHT, wide - 20f)
            }
        }
    }

    /** The goals as the pause menu lists them, each with its box. */
    private fun Pen.goals(v: GamePanelFrame, all: List<String>, x: Float, y: Float, w: Float, h: Float) {
        plate(x, y, w, h, "MISSION OBJECTIVES")
        if (all.isEmpty()) return
        val done = v[Field.PrimaryDone]
        val whole = listed
        val step = if (whole) min(62f, (h - 70f) / all.size) else 38f
        val fit = ((h - 87f) / step).toInt() + 1
        // Those that are still to be done are what he has to see, and with room left also the others.
        val open = all.indices.filter { done ushr it and 1 == 0 }
        val rows = if (whole || all.size <= fit) all.indices.toList() else (open + (all.indices - open.toSet())).take(fit).sorted()
        if (all.size > rows.size || whole) write("${all.size - open.size}/${all.size}", x + w - 52f, y + 38f, 23f, PALE, RIGHT)
        val size = if (whole) min(26f, step * .5f) else 23f
        for ((i, goal) in rows.withIndex()) {
            val line = y + 46f + step * i + step * .7f
            val side = size * 1.15f
            stroke(TEAL, 3f)
            canvas.drawRect(x + 18f, line - side, x + 18f + side, line, paint)
            val finished = done ushr goal and 1 != 0
            if (finished) {
                line(x + 22f, line - side * .5f, x + 18f + side * .45f, line - 5f, GREEN, 5f)
                line(x + 18f + side * .45f, line - 5f, x + 14f + side, line - side + 5f, GREEN, 5f)
            }
            write(all[goal], x + 32f + side, line - 2f, size, if (finished) DIM else INK, room = w - side - 50f)
        }
        if (whole || rows.size < all.size) onTap(x, y, w, h) { listed = !listed }
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, side: Float) {
        box(x, y, side, side, 0xff071219.toInt(), 0f)
        val ground = pictures.numbers("ground")
        val whole = ground != null && "map" in pictures
        if (v[Field.Radar] > 0) {
            canvas.save()
            canvas.clipRect(x, y, x + side, y + side)
            if (whole && !near) whole(v, ground!!, x, y, side) else radar(v, x + side / 2, y + side / 2, side / 2)
            canvas.restore()
        }
        if (whole && v[Field.Radar] > 0) {
            onTap(x, y, side, side) { near = !near }
            write(I18n.get("secondScreen.gauges.tapZoom"), x + side - 16f, y + side - 16f, 19f, PALE, RIGHT)
        }
        stroke(0xff1c6a74.toInt(), 3f)
        canvas.drawRect(x + 1f, y + 1f, x + side - 1f, y + side - 1f, paint)
        for (cx in floatArrayOf(x, x + side)) for (cy in floatArrayOf(y, y + side)) {
            line(cx, cy, cx + if (cx == x) 44f else -44f, cy, TEAL, 8f)
            line(cx, cy, cx, cy + if (cy == y) 44f else -44f, TEAL, 8f)
        }
    }

    /** All of the ground that the mission is on, with the circle that the radar sees. */
    private fun Pen.whole(v: GamePanelFrame, ground: FloatArray, x: Float, y: Float, side: Float) {
        val wide = max(ground[2] - ground[0], ground[3] - ground[1]) + 10f
        val k = side / wide
        val left = x + side / 2 - (ground[0] + ground[2]) / 2 * k
        val top = y + side / 2 - (ground[1] + ground[3]) / 2 * k
        canvas.save()
        canvas.translate(left, top)
        canvas.scale(k, k)
        pictures.draw(canvas, "map", 0f, 0f, MAP, MAP)
        canvas.restore()
        // The game's radar has lines like these.
        val step = side / 12
        for (i in 1 until 12) {
            line(x + i * step, y, x + i * step, y + side, 0x16ffffff, 2f)
            line(x, y + i * step, x + side, y + i * step, 0x16ffffff, 2f)
        }
        val px = left + v[Field.East] / 16f * k
        val py = top + v[Field.North] / 16f * k
        val reach = v[Field.Radar] / 16f * k * RING
        disc(px, py, reach, 0x24c0e8ff)
        areas(px, py, reach) { mx, my, to -> to(left + mx * k, top + my * k) }
        cone(px, py, reach * .62f, v[Field.Facing].toFloat())
        stroke(0xffd8e8ec.toInt(), 4f)
        canvas.drawCircle(px, py, reach, paint)
        marks(v, (reach / 100f).coerceIn(.6f, 1f), 0f) { mx, my, to -> to(left + mx * k, top + my * k) }
        player(px, py, v[Field.Facing].toFloat(), (reach / 80f).coerceIn(.9f, 1.4f))
    }

    /** The game's own radar: what is ahead of him is up. */
    private fun Pen.radar(v: GamePanelFrame, x: Float, y: Float, half: Float) {
        val radius = half * .8f
        val k = radius / RING / (v[Field.Radar] / 16f)
        val turned = v[Field.Facing].toFloat()
        val angle = Math.toRadians(-turned.toDouble())
        val c = Math.cos(angle).toFloat()
        val s = Math.sin(angle).toFloat()
        val at = { mx: Float, my: Float, to: (Float, Float) -> Unit ->
            val dx = (mx - v[Field.East] / 16f) * k
            val dy = (my - v[Field.North] / 16f) * k
            to(x + dx * c - dy * s, y + dx * s + dy * c)
        }
        canvas.save()
        outline.rewind()
        outline.addCircle(x, y, radius, Path.Direction.CW)
        canvas.clipPath(outline)
        canvas.save()
        canvas.translate(x, y)
        canvas.rotate(-turned)
        canvas.scale(k, k)
        canvas.translate(-v[Field.East] / 16f, -v[Field.North] / 16f)
        pictures.draw(canvas, "map", 0f, 0f, MAP, MAP)
        canvas.restore()
        val step = radius / 7
        for (i in -6..6) {
            line(x + i * step, y - radius, x + i * step, y + radius, 0x30ffffff, 2f)
            line(x - radius, y + i * step, x + radius, y + i * step, 0x30ffffff, 2f)
        }
        areas(x, y, radius, at)
        cone(x, y, radius * .62f, 0f)
        canvas.restore()
        // The ring around it fills with the boost.
        val ring = half * .87f
        for (i in 0 until BOOSTS) {
            val part = ((v[Field.Boost] - i * 1000) / 1000f).coerceIn(0f, 1f)
            arc(x, y, ring, i * 72f + 2f, 68f, 16f, 0xff3a4a50.toInt())
            if (part > 0) arc(x, y, ring, i * 72f + 2f, 68f * part, 16f, INK)
        }
        stroke(0xffd8e8ec.toInt(), 5f)
        canvas.drawCircle(x, y, radius, paint)
        marks(v, 1.9f, -turned, at)
        player(x, y, 0f, 2.2f)
    }

    /** What he sees, as the game shows it: a quarter of a disc that points ahead. */
    private fun Pen.cone(x: Float, y: Float, radius: Float, facing: Float) {
        for ((part, color) in listOf(1f to 0x40e8f4ff, .5f to 0x50f4faff)) {
            path.rewind()
            path.moveTo(x, y)
            curve(x, y, radius * part, facing - 45f, 90f, true)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
    }

    private fun Pen.player(x: Float, y: Float, facing: Float, k: Float) {
        canvas.save()
        canvas.rotate(facing, x, y)
        outline.rewind()
        outline.moveTo(x, y - 15f * k)
        outline.lineTo(x + 11f * k, y + 11f * k)
        outline.lineTo(x, y + 5f * k)
        outline.lineTo(x - 11f * k, y + 11f * k)
        outline.close()
        fill(INK)
        canvas.drawPath(outline, paint)
        stroke(0xff102030.toInt(), 3f)
        canvas.drawPath(outline, paint)
        canvas.restore()
    }

    /** The outlines of the areas to look at, only as far as the radar sees. */
    private fun Pen.areas(x: Float, y: Float, reach: Float, at: (Float, Float, (Float, Float) -> Unit) -> Unit) {
        val corners = pictures.numbers("areas") ?: return
        canvas.save()
        outline.rewind()
        outline.addCircle(x, y, reach, Path.Direction.CW)
        canvas.clipPath(outline)
        path.rewind()
        var area = -1f
        for (i in 0 until corners.size / 3) {
            val number = corners[i * 3]
            if (number < 0) continue
            val first = number != area
            if (first && area >= 0) path.close()
            area = number
            at(corners[i * 3 + 1], corners[i * 3 + 2]) { px, py -> if (first) path.moveTo(px, py) else path.lineTo(px, py) }
        }
        if (area >= 0) {
            path.close()
            stroke(0xffff331a.toInt(), 6f)
            canvas.drawPath(path, paint)
        }
        canvas.restore()
    }

    /** Everything that the radar shows now. [turned] is by how much the map is, and [k] how large the signs are. */
    private fun Pen.marks(v: GamePanelFrame, k: Float, turned: Float, at: (Float, Float, (Float, Float) -> Unit) -> Unit) {
        // The goals lie over the others.
        for (goals in listOf(false, true)) for (i in 0 until v[Field.Nearby].coerceIn(0, MARKS)) {
            val place = v.values[Field.Points.ordinal + MARKS_AT + 2 * i]
            val look = v.values[Field.Points.ordinal + MARKS_AT + 2 * i + 1]
            val kind = look and 7
            if (kind >= ARROW != goals) continue
            val type = look ushr 3 and 15
            val beyond = look and 0x80 != 0
            val mx = (place ushr 16) / 16f
            val my = (place and 0xffff) / 16f
            val alpha = ((look ushr 8 and 15) * 17).coerceAtLeast(40) shl 24
            val side = SIDES[look ushr 12 and 3] and 0xffffff or alpha
            at(mx, my) { x, y ->
                when (kind) {
                    SOLDIER -> {
                        box(x - 8f * k, y - 8f * k, 16f * k, 16f * k, alpha, 0f)
                        box(x - 6f * k, y - 6f * k, 12f * k, 12f * k, side, 0f)
                    }
                    VEHICLE -> {
                        canvas.save()
                        canvas.rotate((look ushr 16 and 0x1ff) + turned, x, y)
                        if (!sign(CARS + type, x, y, 2.4f * k, side)) box(x - 8f * k, y - 14f * k, 16f * k, 28f * k, side, 0f)
                        canvas.restore()
                    }
                    ARROW -> {
                        val bits = look ushr 16
                        val color = (0xff shl 24) or ((bits ushr 8 and 15) * 17 shl 16) or ((bits ushr 4 and 15) * 17 shl 8) or (bits and 15) * 17
                        if (beyond) pointer(v, x, y, mx, my, turned, 1.1f * k, color) else {
                            box(x - 12f * k, y - 12f * k, 24f * k, 24f * k, 0xff000000.toInt(), 0f)
                            box(x - 9f * k, y - 9f * k, 18f * k, 18f * k, color, 0f)
                        }
                    }
                    BLIP -> for (ring in 1..3) {
                        stroke(0xffff3020.toInt(), 4f)
                        canvas.drawCircle(x, y, 8f * ring * k, paint)
                    }
                    GATE -> if (beyond) disc(x, y, 9f * k, 0xffffe040.toInt()) else {
                        if (!sign(GATES + type, x, y, 1.6f * k)) disc(x, y, 18f * k, 0xffffe040.toInt())
                    }
                }
            }
        }
    }

    /** The game's arrow on the radar's edge, for what is farther away. */
    private fun Pen.pointer(v: GamePanelFrame, x: Float, y: Float, mx: Float, my: Float, turned: Float, k: Float, color: Int) {
        val dx = mx - v[Field.East] / 16f
        val dy = my - v[Field.North] / 16f
        canvas.save()
        canvas.translate(x, y)
        canvas.rotate(Math.toDegrees(Math.atan2(dx.toDouble(), -dy.toDouble())).toFloat() + turned)
        // The game has it outside of the ring.
        outline.rewind()
        outline.moveTo(0f, -34f * k)
        outline.lineTo(16f * k, -4f * k)
        outline.lineTo(-16f * k, -4f * k)
        outline.close()
        fill(color)
        canvas.drawPath(outline, paint)
        stroke(0xff000000.toInt(), 3f)
        canvas.drawPath(outline, paint)
        canvas.restore()
    }

    private companion object {
        const val WIDTH = 1280f
        const val EDGE = 16f

        // Bits of CombatEffort.
        const val EFFORT_RING = 1
        const val EFFORT_FOES = 2
        const val EFFORT_WEDGES = 4
        const val GAP = 12f

        const val GROUND = 0xff0a1a24.toInt()
        const val TEAL = 0xff2ab4c0.toInt()
        const val PALE = 0xff9cc8cc.toInt()
        const val DIM = 0xff6c8c90.toInt()
        const val GOLD = 0xffe8c878.toInt()
        const val GREEN = 0xff58d048.toInt()
        const val FRIEND = 0xff6464ff.toInt()
        const val FOE = 0xffe04040.toInt()

        /** In the order of CombatSide. */
        val SIDES = intArrayOf(0xff7070ff.toInt(), 0xffe84848.toInt(), 0xffb0b0b0.toInt(), 0xff20f0f0.toInt())

        const val MAP = 256f

        // The picture "letters": ASCII from the space on, in cells, and the line the letters stand on.
        const val FIRST = 32
        const val LETTERS = 16
        const val LETTER_WIDTH = 24
        const val LETTER_HEIGHT = 26
        const val LETTER_LINE = 18f
        const val CAPITAL = 14f
        const val LINE = 16 // values in a line of the picture "lines", four characters to one

        // The picture "signs".
        const val SIGNS = 8
        const val SIGN = 36
        const val POSES = 5
        const val GATES = 10 // and the number of a gate's kind, from 1
        const val CARS = 16 // the same for a vehicle's
        const val SEAT_TAKEN = 32
        const val SEAT_FREE = 33
        const val MULTIPLY = 34

        const val GUNS = 8
        const val GUN_WIDTH = 80
        const val GUN_HEIGHT = 34
        const val CAR_WIDTH = 56
        const val CAR_HEIGHT = 30
        const val WEDGES = 128
        const val BAND_WIDTH = 512
        const val BAND_HEIGHT = 96

        /** How much larger the radar's ring is than the circle on whose edge it has what is far away. */
        const val RING = 47f / 42f

        const val PARTS = 18
        const val BOOSTS = 5
        const val CARRIED = 5
        const val SEATS = 8
        const val MARKS_AT = 5
        const val MARKS = 29
        const val SOLDIER = 1
        const val VEHICLE = 2
        const val ARROW = 3
        const val BLIP = 4
        const val GATE = 5
    }
}
