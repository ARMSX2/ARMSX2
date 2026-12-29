// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.max
import kotlin.math.min

/**
 * Persona 4: the party, and beside it the whole map of a dungeon's floor, what the analysis has about the enemies of a fight, or
 * the social links. A tap on the strip below it shows the hero's personas there. The lettering, the pictures and the words
 * are those of the game's own display and menus.
 */
internal class PersonaGauges : GameGauges() {
    /** A part of one of the game's pictures, from its left and upper edge to the right and the lower one. */
    private class Cut(val from: String, val left: Int, val top: Int, val right: Int, val bottom: Int)

    /** The pictures go by the hero's persona, because of the one of it, and the cells of the map by the floor. */
    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override val changing: Int get() = GamePanelNative.DISC_PART shl 1
    override fun painted(v: GamePanelFrame): Int = v[Field.Mapped]
    override fun stays(name: String): Boolean = name != "persona" && name != "cells"

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        for ((name, image) in textures) if (name !in SHEETS) put(name, image)
        for ((name, cut) in CUTS) textures[cut.from]?.let {
            put(name, Bitmap.createBitmap(it, cut.left, cut.top, cut.right - cut.left, cut.bottom - cut.top))
        }
        for (i in 0..4) this["weather$i"]?.let { put("weather$i", square(it)) }
    }

    /** Only the part that has something in it, as large in both directions. */
    private fun square(from: Bitmap): Bitmap {
        val pixels = IntArray(from.width * from.height)
        from.getPixels(pixels, 0, from.width, 0, 0, from.width, from.height)
        val inked = pixels.indices.filter { pixels[it] ushr 24 > 32 }
        if (inked.isEmpty()) return from
        val left = inked.minOf { it % from.width }
        val top = inked.first() / from.width
        val side = max(inked.maxOf { it % from.width } - left, inked.last() / from.width - top) + 1
        return if (left + side > from.width || top + side > from.height) from else Bitmap.createBitmap(from, left, top, side, side)
    }

    override val bar = BarColours(YELLOW, DARK, DARK)

    /** Whether the personas have the room of the map, the enemies or the social links. */
    private var personas = false

    /** Whether the map shows what is around him instead of all that he has seen. */
    private var near = false
    private var place = 0
    private var mapped = 0

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val before = place to mapped
        place = v[Field.PersonaPlace]
        mapped = v[Field.Mapped]
        return before != place to mapped
    }

    override fun reset() {
        place = 0
        mapped = 0
    }

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if (place == 0) return@buildSet
        add(Item.Party)
        add(Item.Clock)
        if (!personas && mapped != 0 && cells(pictures) != null) add(Item.Map)
    }

    // ---- What comes as numbers ----

    /** A row of the pictures "personas", "skills" and "foes": what the game's tables have about one of them. */
    private class Entry(val numbers: IntArray, val name: String)

    private val tables = HashMap<String, Pair<FloatArray, List<Entry>>>()

    private fun entry(pictures: Pictures, table: String, index: Int): Entry? {
        val from = pictures.numbers(table) ?: return null
        val known = tables[table]?.takeIf { it.first === from } ?: (from to List(from.size / ENTRY) { row ->
            val name = CharArray((ENTRY - 3) * 3) { (from[row * ENTRY + 3 + it / 3].toInt() ushr it % 3 * 8 and 0xff).toChar() }
            Entry(IntArray(3) { from[row * ENTRY + it].toInt() }, String(name).substringBefore('\u0000'))
        }).also { tables[table] = it }
        return known.second.getOrNull(index)
    }

    /** The cells of the floor he is on, or null as long as they are those of another one. */
    private fun cells(pictures: Pictures): FloatArray? =
        pictures.numbers("cells")?.takeIf { it.size == (1 + ROWS) * COLUMNS && it[0].toInt() == mapped }

    private fun GamePanelFrame.word(at: Int): Int = values[Field.Points.ordinal + at]
    private fun GamePanelFrame.half(at: Int, index: Int): Int = word(at + index / 2) ushr index % 2 * 16 and 0xffff

    private class Member(val who: Int, val level: Int, val health: Int, val healthCap: Int, val spirit: Int, val spiritCap: Int, val states: Int)

    private fun members(v: GamePanelFrame): List<Member> = List(v[Field.Members].coerceIn(0, 4)) {
        val states = v.word(it * 3 + 2)
        Member(
            states ushr 21 and 15, states ushr 25, v.word(it * 3) ushr 16, v.word(it * 3) and 0xffff,
            v.word(it * 3 + 1) ushr 16, v.word(it * 3 + 1) and 0xffff, states and 0x1fffff,
        )
    }

    private fun place(v: GamePanelFrame): String =
        String(CharArray(28) { (v.word(PLACE + it / 4) ushr it % 4 * 8 and 0xff).toChar() }).substringBefore('\u0000')

    // ---- Shapes ----

    override fun Pen.ground() {
        canvas.drawColor(YELLOW)
        if (bottom <= 0f) return // the bar above the page: its text would stand on the stripes
        // The game's menu has a band of stripes in many colours on it.
        var x = BAND
        for ((width, color) in STRIPES) {
            box(x, top, width, bottom - top, color, 0f)
            x += width
        }
    }

    /** A box whose upper edge is [lean] farther to the right than the lower one. */
    private fun Pen.shape(x: Float, y: Float, w: Float, h: Float, lean: Float, color: Int) {
        path.rewind()
        path.moveTo(x + lean, y)
        path.lineTo(x + w + lean, y)
        path.lineTo(x + w, y + h)
        path.lineTo(x, y + h)
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    /** The ground of everything that is written, black at a slant like the game's own on yellow. */
    private fun Pen.window(x: Float, y: Float, w: Float, h: Float, color: Int = DARK) {
        shape(x, y, w - LEAN, h, LEAN, color)
    }

    /**
     * Writes in the game's letters. [y] is the middle of the line and [h] the height of the capitals. Returns the width.
     */
    private fun Pen.write(
        text: String, x: Float, y: Float, h: Float, color: Int = WHITE, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
    ): Float {
        val scale = h / CAPITAL
        val natural = pictures.width(LETTERS, text) * scale
        if (natural > 0) {
            // The letters are very wide, so all of them are a little narrower here.
            val k = min(NARROW, room / natural)
            val w = natural * k
            val at = when (align) {
                RIGHT -> x - w
                CENTER -> x - w / 2
                else -> x
            }
            if (pictures.text(canvas, LETTERS, text, at, y - MIDDLE * scale, LETTERS.width * scale * k, LETTERS.height * scale, color)) return w
        }
        label(text, x, y + h * .5f, h * 1.36f, color, align, bold = true, width = room)
        return min(room, paint.measureText(text))
    }

    /** A word or a sign out of the game's menus, [h] high with its middle at [y]. Returns the width, or 0 when it is not there. */
    private fun Pen.sign(
        name: String, x: Float, y: Float, h: Float, color: Int = 0, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
    ): Float {
        val cut = CUTS[name] ?: return 0f
        val w = min(room, h * (cut.right - cut.left) / (cut.bottom - cut.top))
        val at = when (align) {
            RIGHT -> x - w
            CENTER -> x - w / 2
            else -> x
        }
        return if (picture(name, at, y - h / 2, w, h, color)) w else 0f
    }

    private fun Pen.gauge(x: Float, y: Float, w: Float, h: Float, now: Int, most: Int, color: Int) {
        shape(x, y, w, h, h * .8f, TROUGH)
        val part = w * now.coerceIn(0, max(1, most)) / max(1, most)
        if (part > 0) shape(x, y, part, h, h * .8f, color)
    }

    // ---- The page ----

    override fun Pen.draw(v: GamePanelFrame) {
        val head = grow(84f, 104f)
        val strip = grow(108f, 124f)
        head(v, top + 8f, head - 8f)
        val from = top + head + 10f
        val until = bottom - 10f
        val side = SIDE
        val party = members(v)
        val town = v[Field.PersonaPlace] == TOWN
        if (town) {
            val rows = min(party.size * grow(94f, 110f), (until - from) * .5f)
            virtues(v, side, from, WIDTH - EDGE - side, until - from - rows - 10f)
            party(v, party, side, until - rows, WIDTH - EDGE - side, rows, small = true)
        } else {
            party(v, party, side, from, WIDTH - EDGE - side, until - from, small = false)
        }

        val w = side - GAP - EDGE
        val open = personas || (v[Field.PersonaPlace] == DUNGEON && v[Field.Mapped] == 0) || (town && links(v).isEmpty())
        // Without a map and without links there is nothing else to show, and so no way back. And with few enemies there is room for
        // what the hero's persona can do, which then is the way to the others.
        val few = v[Field.PersonaPlace] == FIGHT && v[Field.Nearby] <= 2 && !open
        val only = (open && !personas) || few
        val h = until - from - if (only) 0f else strip + 10f
        when {
            open -> personas(v, EDGE, from, w, h, stock = true)
            town -> links(v, EDGE, from, w, h)
            v[Field.PersonaPlace] == FIGHT -> foes(v, EDGE, from, w, h)
            else -> map(v, EDGE, from, w, h)
        }
        if (only) return
        strip(v, EDGE, until - strip, w, strip, if (!open) null else if (town) "slink" else if (v[Field.PersonaPlace] == FIGHT) "ENEMIES" else "MAP")
    }

    private fun Pen.head(v: GamePanelFrame, y: Float, h: Float) {
        val middle = y + h / 2
        // The name of the place, on the game's plate. On the map of the town there is none.
        val place = place(v)
        if (place.isNotEmpty()) {
            shape(EDGE, y + h * .6f, 474f, h * .4f, 10f, WHITE)
            window(EDGE, y, 514f, h * .86f)
            write(place, EDGE + 34f, y + h * .43f, h * .38f, room = 446f)
        }

        window(EDGE + 526f, y, 240f, h)
        val yen = sign("yen", EDGE + 544f, middle, h * .56f, YELLOW)
        if (yen == 0f) write("Y", EDGE + 548f, middle, h * .34f, YELLOW)
        write("%,d".format(Locale.US, v[Field.Money]), EDGE + 744f, middle, h * .38f, align = RIGHT, room = 152f)

        val x = SIDE - 26f
        window(x, y, WIDTH - EDGE - x, h)
        var right = WIDTH - EDGE - 24f
        val weather = v[Field.Weather]
        if (weather >= 0) {
            val size = h * .78f
            if (picture("weather$weather", right - size, middle - size / 2, size, size)) right -= size + 10f
        }
        val day = v[Field.Day]
        if (day < 0) return
        val (month, date, weekday) = calendar(day and 0x1ff)
        val color = if (day and HOLIDAY != 0) PINK else if (weekday == 6) SKY else WHITE
        val wrote = write("%d/%d".format(Locale.US, month, date), x + 32f, middle, h * .38f)
        val at = x + 32f + wrote + 10f
        val named = sign("day$weekday", at, middle, h * .5f, color, room = 72f)
        if (named == 0f) write(WEEKDAYS[weekday], at, middle, h * .32f, color)
        val time = v[Field.TimeOfDay]
        if (time < 0) return
        val room = right - at - 58f
        val cut = CUTS.getValue("time$time")
        val height = min(h * .56f, room * (cut.bottom - cut.top) / (cut.right - cut.left))
        if (sign("time$time", right, middle, height, 0, RIGHT, room) == 0f) write(TIMES[time], right, middle, h * .28f, align = RIGHT, room = room)
    }

    /** The month, the day of it and the day of the week, from 0 for Sunday, of a day counted from the 1st of April 2011. */
    private fun calendar(day: Int): Triple<Int, Int, Int> {
        var left = day
        var month = 3
        while (left >= MONTHS[month % 12]) left -= MONTHS[month++ % 12]
        return Triple(month % 12 + 1, left + 1, (day + 5) % 7)
    }

    // ---- The party ----

    private fun Pen.party(v: GamePanelFrame, members: List<Member>, x: Float, y: Float, w: Float, h: Float, small: Boolean) {
        val each = min(h / max(1, members.size), if (small) h else grow(200f, 236f))
        for ((i, member) in members.withIndex()) {
            val at = y + i * each
            // Whose turn it is stands out, where the game has a ring around the face.
            val turn = v[Field.PersonaPlace] == FIGHT && v[Field.Selected] == i
            if (small) row(member, x, at, w, each - 8f) else card(member, x, at, w, each - 10f, turn)
        }
    }

    private fun Pen.face(member: Member, x: Float, y: Float, size: Float) {
        val fallen = member.health == 0
        if (!picture("face${member.who}", x, y, size, size, if (fallen) FALLEN else 0)) {
            disc(x + size / 2, y + size / 2, size * .42f, if (fallen) FALLEN else YELLOW)
            write(NAMES.getOrElse(member.who) { "" }.take(1), x + size / 2, y + size / 2, size * .3f, DARK, CENTER)
        }
    }

    private fun Pen.row(member: Member, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        face(member, x + 14f, y + 2f, h - 4f)
        val from = x + 20f + h
        val each = (x + w - 34f - from) / 2
        for ((i, value) in listOf(Triple("HP", member.health, GOLD), Triple("SP", member.spirit, GREEN)).withIndex()) {
            val at = from + i * (each + 8f)
            val named = write(value.first, at, y + h * .38f, h * .23f, value.third)
            write("${value.second}", at + each - 6f, y + h * .36f, h * .34f, align = RIGHT, room = each - named - 14f)
            gauge(at, y + h * .68f, each - 10f, h * .12f, value.second, if (i == 0) member.healthCap else member.spiritCap, value.third)
        }
    }

    private fun Pen.card(member: Member, x: Float, y: Float, w: Float, h: Float, turn: Boolean) {
        if (turn) shape(x - 12f, y - 4f, w - LEAN + 20f, h + 8f, LEAN, WHITE)
        window(x, y, w, h, if (turn) RED else DARK)
        val size = min(h - 34f, 150f)
        face(member, x + 10f, y + 2f, size)
        write("Lv", x + 24f, y + h - 21f, 20f, YELLOW)
        write("${member.level}", x + 62f, y + h - 22f, 26f)

        val states = STATES.filter { member.states ushr it.bit and 1 != 0 }
        val from = x + size + 22f
        val until = x + w - 36f
        val low = member.health * 4 < member.healthCap
        val space = if (states.isEmpty()) h / 2 else (h - 46f) / 2
        for ((i, name) in listOf("HP", "SP").withIndex()) {
            val color = if (i == 0) GOLD else GREEN
            val now = if (i == 0) member.health else member.spirit
            val most = if (i == 0) member.healthCap else member.spiritCap
            val line = y + space * i + space * .43f
            val named = write(name, from + 12f - i * 6f, line + 4f, 21f, color)
            val cap = write("/$most", until, line + 5f, 23.6f, SOFT, RIGHT)
            val room = until - cap - 6f - from - 22f - named
            write("$now", until - cap - 6f, line, min(38f, space * .46f), if (i == 0 && low) (if (turn) YELLOW else ALARM) else WHITE, RIGHT, room)
            gauge(from, line + space * .32f, until - from, 13f, now, most, color)
        }
        states(states, x + 114f, y + h - 44f, until - x - 92f, 38f)
    }

    /** What is the matter with somebody, side by side. */
    private fun Pen.states(states: List<State>, x: Float, y: Float, w: Float, h: Float) {
        val each = min(w / max(1, states.size), 210f)
        for ((i, state) in states.withIndex()) {
            val at = x + i * each
            shape(at, y, each - 10f, h, 8f, state.color)
            write(state.name, at + (each - 2f) / 2, y + h / 2, 21f, DARK, CENTER, each - 18f)
        }
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        tile(x, y, w, h, DARK)
        canvas.save()
        canvas.clipRect(x, y, x + w, y + h)
        val cells = cells(pictures)
        fun seen(column: Int, row: Int) = column in 0 until COLUMNS && row in 0 until ROWS &&
            v.word(EXPLORED + row / 2) ushr (row % 2 * 16 + column) and 1 != 0
        fun ways(column: Int, row: Int) = cells?.get((1 + row) * COLUMNS + column)?.toInt()
            ?: STEPS.foldIndexed(0) { i, all, step -> if (seen(column + step.first, row + step.second)) all or (1 shl i) else all }

        // All that he has seen, and some room around it.
        val px = v[Field.East] / 100f
        val py = -v[Field.North] / 100f
        var left = px
        var right = px
        var upper = py
        var lower = py
        for (row in 0 until ROWS) for (column in 0 until COLUMNS) if (seen(column, row) && ways(column, row) != 0) {
            val wide = if (slant(ways(column, row)) != 0) 2f else 1f
            left = min(left, column.toFloat())
            right = max(right, column + wide)
            upper = min(upper, row.toFloat())
            lower = max(lower, row + wide)
        }
        val k = if (near) NEAR else min(MOST, min(w / (right - left + 1.2f), h / (lower - upper + 1.2f)))
        val ox = x + w / 2 - (if (near) px else (left + right) / 2) * k
        val oy = y + h / 2 - (if (near) py else (upper + lower) / 2) * k
        checkers(x, y, w, h, ox, oy, k)

        val gap = k * .1f
        for (row in 0 until ROWS) for (column in 0 until COLUMNS) {
            if (!seen(column, row)) continue
            val ways = ways(column, row)
            val cx = ox + column * k
            val cy = oy + row * k
            slant(slant(ways), cx, cy, k, gap)
            if (ways and 15 == 0) continue
            tile(cx + gap, cy + gap, k - 2 * gap, k - 2 * gap, FLOOR)
            if (ways and UP != 0) tile(cx + gap, cy, k - 2 * gap, gap + 1f, FLOOR)
            if (ways and LEFT != 0) tile(cx, cy + gap, gap + 1f, k - 2 * gap, FLOOR)
            if (ways and DOWN != 0) tile(cx + gap, cy + k - gap - 1f, k - 2 * gap, gap + 1f, FLOOR)
            if (ways and TO_RIGHT != 0) tile(cx + k - gap - 1f, cy + gap, gap + 1f, k - 2 * gap, FLOOR)
            // Four cells of a room that all go into each other have no pillar in their middle.
            if (ways and DOWN != 0 && ways and TO_RIGHT != 0 && seen(column + 1, row + 1) && seen(column, row + 1) && seen(column + 1, row) &&
                ways(column + 1, row + 1) and (UP or LEFT) == UP or LEFT
            ) tile(cx + k - gap - 1f, cy + k - gap - 1f, 2 * gap + 2f, 2 * gap + 2f, FLOOR)
        }
        for (row in 0 until ROWS) for (column in 0 until COLUMNS) {
            if (seen(column, row) && ways(column, row) and ENTRANCE != 0) {
                // Steps at the end from which he has come.
                canvas.save()
                canvas.rotate(when (ways(column, row) and 15) { UP -> 270f; LEFT -> 180f; DOWN -> 90f; else -> 0f }, ox + (column + .5f) * k, oy + (row + .5f) * k)
                for (step in 0..2) tile(ox + column * k + gap + step * k * .13f, oy + row * k + gap, k * .05f, k - 2 * gap, WHITE)
                canvas.restore()
            }
            val doors = ways(column, row) ushr 4 and 15
            val cx = ox + column * k
            val cy = oy + row * k
            // Two bars, as the game has them.
            val wide = max(5f, k * .11f)
            for (bar in listOf(-1.6f * wide, .6f * wide)) {
                if (doors and DOWN != 0 && (seen(column, row) || seen(column, row + 1))) tile(cx + k * .22f, cy + k + bar, k * .56f, wide, WHITE)
                if (doors and TO_RIGHT != 0 && (seen(column, row) || seen(column + 1, row))) tile(cx + k + bar, cy + k * .22f, wide, k * .56f, WHITE)
            }
        }

        val size = (k * 1.15f).coerceIn(48f, 72f)
        if (cells != null && cells[1] > 0 && seen(cells[1].toInt() - 1, cells[2].toInt() - 1)) mark("stairs", ox + cells[1] * k, oy + cells[2] * k, size, WHITE)
        fun each(at: Int, count: Int, name: String, color: Int) {
            for (i in 0 until count) {
                val packed = v.half(at, i) - 1
                if (packed < 0) continue
                val row = COLUMNS * PARTS
                mark(name, ox + (packed % row + .5f) / PARTS * k, oy + (packed / row + .5f) / PARTS * k, size, color)
            }
        }
        each(CHESTS, 8, "chest", GOLD)
        each(PEOPLE, 2, "person", GREEN)
        each(SHADOWS, 15, "shadow", RED)
        canvas.save()
        canvas.rotate(v[Field.Facing].toFloat(), ox + px * k, oy + py * k)
        if (!mark("hero", ox + px * k, oy + py * k, size * 1.25f, 0)) arrow(ox + px * k, oy + py * k, size)
        canvas.restore()
        canvas.restore()
        onTap(x, y, w, h, holds = false) { near = !near }
    }

    /** Which slant starts in a cell, or 0. */
    private fun slant(ways: Int) = ways ushr 8 and 7

    /** A piece of two by two cells that goes at a slant, as P4Slant in GamePanels.h has them. */
    private fun Pen.slant(kind: Int, x: Float, y: Float, k: Float, gap: Float) {
        if (kind !in 1..4) return
        val across = kind <= 2
        val from = if (kind == 1 || kind == 3) 0f else k
        val to = k - from
        path.rewind()
        for ((i, corner) in listOf(0f to from + gap, 2 * k to to + gap, 2 * k to to + k - gap, 0f to from + k - gap).withIndex()) {
            val (along, side) = corner
            val px = x + if (across) along else side
            val py = y + if (across) side else along
            if (i == 0) path.moveTo(px, py) else path.lineTo(px, py)
        }
        path.close()
        fill(FLOOR)
        canvas.drawPath(path, paint)
    }

    private fun Pen.checkers(x: Float, y: Float, w: Float, h: Float, ox: Float, oy: Float, k: Float) {
        // Without them the edge of what he has seen would be hard to place.
        val firstColumn = ((x - ox) / k).toInt() - 1
        val firstRow = ((y - oy) / k).toInt() - 1
        var row = firstRow
        while (oy + row * k < y + h) {
            var column = firstColumn
            while (ox + column * k < x + w) {
                if ((row + column) and 1 == 0) tile(ox + column * k, oy + row * k, k, k, CHECKER)
                column++
            }
            row++
        }
    }

    /** A box of the map, which can go over its edge. */
    private fun Pen.tile(x: Float, y: Float, w: Float, h: Float, color: Int) {
        fill(color)
        canvas.drawRect(x, y, x + w, y + h, paint)
    }

    private fun Pen.mark(name: String, x: Float, y: Float, size: Float, color: Int): Boolean {
        val cut = CUTS.getValue(name)
        val h = size * (cut.bottom - cut.top) / (cut.right - cut.left)
        if (picture(name, x - size / 2, y - h / 2, size, h)) return true
        if (color != 0) disc(x, y, size * .3f, color)
        return false
    }

    private fun Pen.arrow(x: Float, y: Float, size: Float) {
        path.rewind()
        path.moveTo(x, y - size * .55f)
        path.lineTo(x + size * .4f, y + size * .4f)
        path.lineTo(x, y + size * .2f)
        path.lineTo(x - size * .4f, y + size * .4f)
        path.close()
        fill(GREEN)
        canvas.drawPath(path, paint)
    }

    // ---- The enemies ----

    private fun Pen.foes(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val count = v[Field.Nearby].coerceIn(0, 8)
        // With one or two enemies there is also room for what the hero's persona can do.
        val each = if (count > 2) min(h / count, grow(214f, 240f)) else min((h - grow(400f, 470f)) / max(1, count), grow(240f, 300f))
        if (count <= 2) {
            val from = y + count * each
            personas(v, x, from, w, y + h - from, stock = false)
            shape(x + w - 122f, y + h - 96f, 74f, 84f, 13f, YELLOW)
            chevron(x + w - 78f, y + h - 54f, 20f, back = false)
            onTap(x, from, w, y + h - from, holds = false) { personas = true }
        }
        for (i in 0 until count) {
            val word = v.word(FOES + i * 3)
            val affinities = v.word(FOES + i * 3 + 1)
            val at = y + i * each
            val high = each - 10f
            window(x, at, w, high)
            val foe = entry(pictures, "foes", word and 0x1ff)
            val level = word ushr 9 and 0x7f
            // Half of it for the name and the other for the elements, as long as there is room for both.
            val flat = each < 130f
            val line = at + if (flat) high / 2 else high * .2f
            val capital = min(30f, high * .3f)
            val named = write(foe?.name.orEmpty(), x + 44f, line, capital, room = if (flat) 236f else 400f)
            val states = STATES.filter { v.word(FOES + i * 3 + 2) ushr it.bit and 1 != 0 }
            val right = x + w - 44f
            if (!flat) {
                val number = write(if (level > 0) "$level" else "?", right, line, capital, align = RIGHT)
                write("Lv", right - number - 8f, line, capital * .76f, YELLOW, RIGHT)
                var tag = x + 44f + named + 26f
                for (state in states) {
                    val wide = 128f
                    if (tag + wide > right - 110f) break
                    shape(tag, line - 19f, wide, 38f, 8f, state.color)
                    write(state.name, tag + wide / 2 + 4f, line, 21f, DARK, CENTER, wide - 16f)
                    tag += wide + 14f
                }
            }
            val from = if (flat) x + 292f else x + 40f
            val step = (right + 6f - from) / ELEMENTS.size
            val middle = if (flat) at + high * .5f else at + high * .7f
            val size = min(step * .52f, high * if (flat) .42f else .28f)
            for ((e, element) in ELEMENTS.withIndex()) {
                val affinity = AFFINITIES[(affinities ushr e * 3 and 7).coerceAtMost(6)]
                val cx = from + (e + .5f) * step
                if (affinity.box != 0) shape(cx - step * .46f, middle - size * 1.05f, step * .88f, size * 2.1f, 6f, affinity.box)
                if (sign(element, cx, middle - size * .48f, size, affinity.ink, CENTER) == 0f) {
                    write(element.take(2), cx, middle - size * .48f, max(20f, size * .5f), affinity.ink, CENTER)
                }
                val known = affinity.sign != null && sign(affinity.sign, cx, middle + size * .5f, size * .9f, affinity.ink, CENTER) > 0f
                if (!known) write(affinity.text, cx, middle + size * .5f, max(20f, size * .5f), affinity.ink, CENTER)
            }
        }
    }

    // ---- The hero's personas ----

    private fun arcana(number: Int): String = "arcana$number"

    /** What the hero's persona can do, and with [stock] the others that he carries. */
    private fun Pen.personas(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float, stock: Boolean) {
        window(x, y, w, h)
        val others = if (stock) List(12) { v.word(STOCK + it) }.filter { it != 0 } else emptyList()
        val rows = (others.size + 1) / 2
        val row = grow(52f, 60f)
        val below = y + h - rows * row - if (stock) 16f else 6f
        val upper = below - y

        // One column leaves the persona's picture free, but many others take the height for it.
        val columns = if (stock && rows <= 3) 1 else 2
        val current = entry(pictures, "personas", v[Field.Scene])
        val picture = min(upper * .98f, w * .56f)
        picture("persona", x + w - picture - 12f, y + (upper - picture) / 2, picture, picture)
        val head = if (columns == 1) grow(146f, 170f) else grow(118f, 140f)
        write(current?.name.orEmpty(), x + 44f, y + head * .3f, 36f, room = w * .5f)
        var at = x + 42f
        val middle = y + head * .72f
        val arcana = sign(arcana(current?.numbers?.get(0) ?: 0), at, middle, 30f)
        if (arcana > 0f) at += arcana + 22f
        at += write("Lv", at, middle + 2f, 21f, YELLOW) + 8f
        at += write("${v[Field.PersonaLevel]}", at, middle, 28f) + 24f
        at += write("NEXT", at, middle + 2f, 20f, YELLOW) + 8f
        write("${v[Field.Missing]}", at, middle + 1f, 25f)

        val skills = List(8) { v.half(SKILLS, it) }.filter { it != 0 }
        val lines = 8 / columns
        val step = min(grow(50f, 60f), (upper - head - 4f) / lines)
        val wide = if (columns == 1) w * .56f else (w - 52f) / 2
        for ((i, skill) in skills.withIndex()) {
            val px = x + 24f + i / lines * (wide + 6f)
            val line = y + head + (i % lines + .5f) * step
            val known = entry(pictures, "skills", skill) ?: continue
            shape(px, line - step * .43f, wide - 6f, step * .86f, 6f, ROW)
            val cost = when (known.numbers[0]) {
                1 -> "${known.numbers[1]}% HP"
                2 -> "${known.numbers[1]} SP"
                else -> ""
            }
            val taken = if (cost.isEmpty()) 0f else write(cost, px + wide - 22f, line, step * .47f, if (known.numbers[0] == 1) GOLD else GREEN, RIGHT)
            write(known.name, px + 22f, line, step * .47f, room = wide - 60f - taken)
        }

        val half = (w - 60f) / 2
        for ((i, persona) in others.withIndex()) {
            val px = x + 20f + i % 2 * (half + 6f)
            val line = below + (i / 2 + .5f) * row
            val used = persona and IN_USE != 0
            shape(px, line - row * .43f, half - 6f, row * .86f, 6f, if (used) YELLOW else ROW)
            write("${persona ushr 9 and 0x7f}", px + 66f, line, row * .46f, if (used) DARK else YELLOW, RIGHT)
            write(entry(pictures, "personas", persona and 0x1ff)?.name.orEmpty(), px + 84f, line, row * .46f, if (used) DARK else WHITE, room = half - 112f)
        }
    }

    /** The persona he has now, and a way to all that the game has about it. With [closes] it leads back to what was there before. */
    private fun Pen.strip(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float, closes: String?) {
        window(x, y, w, h)
        onTap(x, y, w, h, holds = false) { personas = !personas }
        val middle = y + h / 2
        shape(x + w - 122f, y + 10f, 74f, h - 20f, LEAN * .8f, YELLOW)
        chevron(x + w - 78f, middle, 20f, closes != null)
        if (closes != null) {
            if (sign(closes, x + 40f, middle, h * .5f) == 0f) write(if (closes == "slink") "S.LINK" else closes, x + 44f, middle, h * .32f)
            return
        }
        val current = entry(pictures, "personas", v[Field.Scene])
        val word = sign("wordpersona", x + 34f, middle, h * .34f)
        val at = x + 52f + if (word > 0f) word else write("PERSONA", x + 34f, middle, h * .22f)
        write(current?.name.orEmpty(), at, y + h * .3f, h * .25f, room = w - 190f - (at - x))
        val lv = write("Lv", at, y + h * .72f, h * .2f, YELLOW) + 8f
        val level = write("${v[Field.PersonaLevel]}", at + lv, y + h * .72f, h * .25f)
        val next = at + lv + level + 24f
        val wrote = write("NEXT", next, y + h * .72f, h * .19f, YELLOW) + 8f
        write("${v[Field.Missing]}", next + wrote, y + h * .72f, h * .24f, room = x + w - 140f - next - wrote)
    }

    private fun Pen.chevron(x: Float, y: Float, size: Float, back: Boolean) {
        val d = if (back) -size else size
        path.rewind()
        path.moveTo(x - d * .6f, y - size)
        path.lineTo(x + d * .6f, y)
        path.lineTo(x - d * .6f, y + size)
        stroke(DARK, 10f)
        canvas.drawPath(path, paint)
    }

    // ---- The social links and the virtues ----

    private class Link(val arcana: Int, val rank: Int, val reversed: Boolean, val broken: Boolean)

    private fun links(v: GamePanelFrame): List<Link> = List(21) { v.half(LINKS, it) }.filter { it != 0 }
        .map { Link(it and 31, it ushr 5 and 15, it and 0x200 != 0, it and 0x400 != 0) }.sortedBy { it.arcana }

    private fun Pen.links(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        val links = links(v)
        // As large as all of them fit.
        val below = 72f
        var columns = 1
        var card = 0f
        for (tried in 1..7) {
            val rows = (links.size + tried - 1) / tried
            val size = min((w - 70f) / tried - 18f, ((h - 24f) / rows - below - 10f) * .75f)
            if (size > card) {
                card = size
                columns = tried
            }
        }
        card = min(card, 190f)
        val rows = (links.size + columns - 1) / columns
        val step = (w - 60f) / columns
        val high = min((h - 24f) / rows, card / .75f + below + 80f)
        val from = y + max(16f, (h - rows * high) / 2 + (high - card / .75f - below) / 2)
        for ((i, link) in links.withIndex()) {
            val cx = x + 30f + (i % columns + .5f) * step
            val at = from + i / columns * high
            if (!picture("card${link.arcana}", cx - card / 2, at, card, card / .75f)) box(cx - card / 2, at, card, card / .75f, SKY, 6f)
            if (link.broken || link.reversed) box(cx - card / 2, at, card, card / .75f, if (link.broken) 0xa0b020a0.toInt() else 0xa0c02020.toInt(), 6f)
            val line = at + card / .75f
            if (sign(arcana(link.arcana), cx, line + 20f, 30f, 0, CENTER, step - 10f) == 0f) {
                write(ARCANA.getOrElse(link.arcana) { "" }, cx, line + 20f, 20f, align = CENTER, room = step - 10f)
            }
            val rank = when {
                link.broken -> "Broken"
                link.reversed -> "Reverse"
                link.rank >= 10 -> "MAX"
                else -> "Rank ${link.rank}"
            }
            write(rank, cx, line + 53f, 24f, YELLOW, CENTER, step - 10f)
        }
    }

    private fun Pen.virtues(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        val ranks = List(5) { v.word(VIRTUES) ushr it * 4 and 15 }
        val radius = min(h * .33f, w * .27f)
        val cx = x + w / 2
        val cy = y + h * .53f
        fun corner(i: Int, r: Float) = Math.toRadians(i * 72.0).let { cx + r * Math.sin(it).toFloat() to cy - r * Math.cos(it).toFloat() }
        fun five(color: Int, width: Float, at: (Int) -> Float) {
            path.rewind()
            for (i in 0 until 5) corner(i, at(i)).let { (px, py) -> if (i == 0) path.moveTo(px, py) else path.lineTo(px, py) }
            path.close()
            if (width > 0) stroke(color, width) else fill(color)
            canvas.drawPath(path, paint)
        }
        five(ROW, 0f) { radius }
        for (rank in 1..4) five(0x40ffffff, 1.5f) { radius * rank / 5 }
        // The corners go by the picture of the game's menu.
        five(YELLOW, 0f) { radius * ranks[AROUND[it]] / 5 }
        five(WHITE, 4f) { radius }
        for (i in 0 until 5) {
            val (px, py) = corner(i, radius)
            line(cx, cy, px, py, 0x60ffffff, 1.5f)
            val virtue = AROUND[i]
            val align = if (i == 0) CENTER else if (i < 3) Paint.Align.LEFT else RIGHT
            val tx = when (i) {
                0 -> px
                1 -> min(px + 6f, x + w - 134f)
                2 -> px - 16f
                3 -> px + 16f
                else -> max(px - 6f, x + 134f)
            }
            val ty = if (i == 0) py - 38f else if (i == 1 || i == 4) py - 32f else py + 28f
            val word = sign("virtue$virtue", tx, ty, 38f, 0, align, 124f)
            if (word == 0f) write(VIRTUE_NAMES[virtue], tx, ty, 20f, align = align, room = 124f)
            val (nx, ny) = corner(i, radius * .74f)
            disc(nx, ny, 19f, DARK)
            write("${ranks[virtue]}", nx, ny, 23.6f, align = CENTER)
        }
    }

    private class State(val bit: Int, val name: String, val color: Int)
    private class Affinity(val sign: String?, val text: String, val ink: Int, val box: Int)

    private companion object {
        const val WIDTH = GamePanelFit.WIDTH
        const val EDGE = 20f
        const val GAP = 16f

        /** Where the right column begins. */
        const val SIDE = 818f
        const val LEAN = 16f

        const val TOWN = 1
        const val DUNGEON = 2
        const val FIGHT = 3

        // Where things are in the frame's points; see GamePanels.h.
        const val SKILLS = 12
        const val STOCK = 16
        const val PLACE = 28
        const val REST = 35
        const val EXPLORED = REST
        const val CHESTS = REST + 12
        const val SHADOWS = CHESTS + 4
        const val PEOPLE = SHADOWS + 8
        const val FOES = REST
        const val VIRTUES = REST
        const val LINKS = REST + 1
        const val COLUMNS = 16
        const val ROWS = 24
        const val PARTS = 13
        const val HOLIDAY = 1 shl 9
        const val IN_USE = 1 shl 16

        /** The numbers of a row in the tables of names: three, and the name. */
        const val ENTRY = 10

        // The sides of a cell, as the game's bits.
        const val UP = 1
        const val LEFT = 2
        const val DOWN = 4
        const val TO_RIGHT = 8
        const val ENTRANCE = 1 shl 11
        val STEPS = listOf(0 to -1, -1 to 0, 0 to 1, 1 to 0)

        /** The units to a cell in the near view, and the most in the whole one. */
        const val NEAR = 112f
        const val MOST = 84f

        const val YELLOW = 0xffffe92c.toInt()
        const val DARK = 0xff15130f.toInt()
        const val ROW = 0xff37332a.toInt()
        const val TROUGH = 0xff57503c.toInt()
        const val WHITE = 0xffffffff.toInt()
        const val SOFT = 0xffcfcabb.toInt()
        const val GOLD = 0xfffade86.toInt()
        const val GREEN = 0xff9cf47c.toInt()
        const val RED = 0xffc4161c.toInt()
        const val ALARM = 0xffff6a5c.toInt()
        const val PINK = 0xffffac99.toInt()
        const val SKY = 0xff99a4ff.toInt()
        const val FALLEN = 0xff6a6458.toInt()
        const val FLOOR = 0xff77758c.toInt()
        const val CHECKER = 0xff24221f.toInt()

        /** The band of stripes on the ground: where it starts, and how wide each one is. */
        const val BAND = 754f
        val STRIPES = listOf(
            8f to 0xffffffff.toInt(), 10f to 0xffff7312.toInt(), 6f to 0xffcbf200.toInt(), 6f to 0xffffffff.toInt(), 12f to 0xffffae20.toInt(),
            8f to 0xfff12400.toInt(), 5f to 0xffffffff.toInt(), 9f to 0xff00a949.toInt(), 6f to 0xfffffa9e.toInt(), 12f to 0xff6ff5ff.toInt(),
            8f to 0xffc1eb00.toInt(), 5f to 0xffffffff.toInt(), 10f to 0xffff7312.toInt(), 6f to 0xff007712.toInt(), 6f to 0xffffffff.toInt(),
        )

        /** The game's lettering, and where its capitals are in their cells. */
        val LETTERS = Sheet("letters", String(CharArray(96) { ' ' + it }), 32, 32, 32, shaped = true, gap = 1, space = 8)
        const val CAPITAL = 17f
        const val NARROW = .84f
        const val MIDDLE = 18f

        val MONTHS = intArrayOf(31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31)
        val WEEKDAYS = listOf("Su", "M", "Tu", "W", "Th", "F", "Sa")
        val TIMES = listOf("Early Morning", "Morning", "Lunchtime", "Afternoon", "After School", "Evening", "Daytime")
        val NAMES = listOf("", "Hero", "Yosuke", "Chie", "Yukiko", "Rise", "Kanji", "Naoto", "Teddie")
        val ARCANA = listOf(
            "", "Fool", "Magician", "Priestess", "Empress", "Emperor", "Hierophant", "Lovers", "Chariot", "Justice", "Hermit", "Fortune",
            "Strength", "Hanged Man", "Death", "Temperance", "Devil", "Tower", "Star", "Moon", "Sun", "Judgement",
        )
        val VIRTUE_NAMES = listOf("Courage", "Knowl.", "Dilig.", "Underst.", "Express.")

        /** Which virtue is at each corner, clockwise from the top. */
        val AROUND = intArrayOf(0, 2, 3, 4, 1)

        val STATES = listOf(
            State(20, "Down", 0xffffffff.toInt()), State(5, "Poison", 0xffc58cff.toInt()), State(4, "Panic", 0xffffb060.toInt()),
            State(1, "Rage", 0xffff6a5c.toInt()), State(2, "Fear", 0xff9aa8ff.toInt()), State(3, "Silence", 0xffb8c4cc.toInt()),
            State(0, "Dizzy", 0xffffe26a.toInt()), State(6, "Exhaustion", 0xff8ce0c8.toInt()), State(7, "Enervation", 0xffd8c4a0.toInt()),
        )

        val ELEMENTS = listOf("physical", "fire", "ice", "elec", "wind", "light", "dark")
        val AFFINITIES = listOf(
            Affinity("usual", "-", 0xffcfcabb.toInt(), 0), Affinity("weak", "Wk", 0xff15130f.toInt(), 0xffffe21a.toInt()),
            Affinity("strong", "Str", 0xffffffff.toInt(), 0xff5a5442.toInt()), Affinity("null", "Nul", 0xffffffff.toInt(), 0xff2c4a86.toInt()),
            Affinity("repel", "Rpl", 0xffffffff.toInt(), 0xffa8181c.toInt()), Affinity("drain", "Drn", 0xffffffff.toInt(), 0xff27733a.toInt()),
            Affinity(null, "?", 0xff8f8979.toInt(), 0),
        )

        val CUTS: Map<String, Cut> = buildMap {
            put("yen", Cut("words", 345, 96, 385, 146))
            put("wordpersona", Cut("words", 115, 96, 344, 142))
            put("slink", Cut("words", 2, 49, 177, 95))
            listOf("physical", "fire", "ice", "elec", "wind", "light", "dark").forEachIndexed { i, name ->
                put(name, Cut("signs", 2 + i * 30, 191, 32 + i * 30, 214))
            }
            put("repel", Cut("signs", 2, 214, 32, 238))
            put("weak", Cut("signs", 32, 214, 62, 238))
            put("strong", Cut("signs", 61, 214, 91, 238))
            put("null", Cut("signs", 92, 214, 122, 238))
            put("drain", Cut("signs", 124, 214, 154, 238))
            put("usual", Cut("signs", 154, 214, 183, 237))
            put("virtue0", Cut("virtues", 1, 1, 67, 28))
            put("virtue1", Cut("virtues", 68, 1, 144, 29))
            put("virtue2", Cut("virtues", 1, 29, 68, 57))
            put("virtue3", Cut("virtues", 153, 1, 254, 29))
            put("virtue4", Cut("virtues", 71, 29, 153, 57))
            listOf(46 to 31, 1 to 1, 1 to 16, 1 to 31, 1 to 46, 46 to 2, 46 to 16).forEachIndexed { i, (x, y) -> put("day$i", Cut("days", x, y, x + 44, y + 14)) }
            put("time0", Cut("times", 1, 4, 128, 32))
            put("time1", Cut("times", 2, 40, 88, 68))
            put("time2", Cut("times", 1, 79, 108, 103))
            put("time3", Cut("times", 2, 143, 104, 167))
            put("time4", Cut("times", 2, 206, 125, 230))
            put("time5", Cut("times", 1, 111, 82, 139))
            put("time6", Cut("times", 3, 172, 86, 200))
            put("person", Cut("symbols", 43, 1, 62, 25))
            put("hero", Cut("symbols", 1, 1, 22, 23))
            put("shadow", Cut("symbols", 23, 1, 42, 19))
            put("chest", Cut("symbols", 1, 24, 24, 47))
            put("stairs", Cut("symbols", 25, 20, 41, 36))
            val arcana = listOf(
                Cut("arcana", 62, 59, 105, 77), Cut("arcana", 145, 0, 238, 20), Cut("arcana", 90, 94, 179, 111), Cut("arcana", 79, 39, 165, 59),
                Cut("arcana", 3, 94, 88, 114), Cut("arcana", 62, 77, 120, 94), Cut("arcana", 105, 59, 168, 77), Cut("arcana", 121, 77, 194, 95),
                Cut("arcana", 168, 40, 237, 58), Cut("arcana", 169, 59, 238, 77), Cut("words", 434, 149, 510, 167), Cut("words", 244, 220, 329, 241),
                Cut("arcana", 0, 0, 77, 20), Cut("words", 447, 173, 508, 191), Cut("arcana", 1, 39, 79, 59), Cut("arcana", 62, 21, 110, 39),
                Cut("arcana", 1, 77, 61, 95), Cut("arcana", 110, 21, 155, 39), Cut("arcana", 151, 111, 209, 128), Cut("arcana", 195, 77, 236, 94),
                Cut("arcana", 80, 0, 144, 20),
            )
            arcana.forEachIndexed { i, cut -> put("arcana${i + 1}", cut) }
        }

        /** The pictures that only parts are taken from. */
        val SHEETS = setOf("words", "signs", "titles", "arcana", "virtues", "star", "days", "times", "ring", "symbols", "ground")
    }
}
