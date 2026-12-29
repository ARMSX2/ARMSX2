// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import android.graphics.Path
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.max
import kotlin.math.min

/**
 * Digital Devil Saga 2: the party, and beside it the map with what the player has seen of it, or what each of the party learns. In a
 * fight it has those who fight large, with the turns that are left, and the skills of the one whose turn it is. A tap on the map
 * brings it near, and one on the party changes to what they learn and back. The map, its signs, the lettering and the pictures are
 * the game's own.
 */
internal class DevilSagaGauges : GameGauges() {
    /** A part of one of the game's pictures, from its left and upper edge to the right and the lower one. */
    private class Cut(val from: String, val left: Int, val top: Int, val right: Int, val bottom: Int)

    /** The map goes by the area, and what the player has seen of it changes as he walks. */
    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override val changing: Int get() = GamePanelNative.DISC_PART shl 1
    override fun painted(v: GamePanelFrame): Int = v[Field.Mapped]
    override fun stays(name: String): Boolean = name != "map" && name != "stops" && name != "seen"

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        for ((name, image) in textures) if (name !in SHEETS) put(name, image)
        for ((name, cut) in CUTS) textures[cut.from]?.let {
            put(name, Bitmap.createBitmap(it, cut.left, cut.top, cut.right - cut.left, cut.bottom - cut.top))
        }
    }

    override val bar = BarColours(GROUND, WHITE, GOLD)

    /** Whether the map shows what is around the player instead of the whole floor. */
    private var near = false

    /** Whether what the party learns has the room of the map or of the skills. */
    private var learns = false

    /** The floor that the map shows, or -1 for the one he is on. */
    private var chosen = -1
    private var place = 0
    private var mapped = 0
    private var storey = 0
    private var area = 0

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val before = Triple(place, mapped, storey)
        place = v[Field.SagaPlace]
        mapped = v[Field.Mapped]
        storey = v[Field.Storey]
        area = v[Field.Scene]
        if (storey != before.third || place != before.first) chosen = -1
        return before != Triple(place, mapped, storey)
    }

    override fun reset() {
        place = 0
        mapped = 0
        chosen = -1
    }

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if (place == 0) return@buildSet
        add(Item.Party)
        add(Item.Clock)
        if (place == FIGHT) add(Item.Turns)
        val seen = seen(pictures)
        if (place == DUNGEON && !learns && seen != null && floors.any { it.number == storey && drawn(pictures, seen, it) != null }) add(Item.Map)
    }

    // ---- What comes as numbers ----

    private fun GamePanelFrame.word(at: Int): Int = values[Field.Points.ordinal + at]

    private fun text(v: GamePanelFrame, at: Int, size: Int): String =
        String(CharArray(size * 4) { (v.word(at + it / 4) ushr it % 4 * 8 and 0xff).toChar() }).substringBefore('\u0000')

    private class Entry(val number: Int, val name: String)

    private val tables = HashMap<String, Pair<FloatArray, List<Entry>>>()

    /** What the game's tables have about a mantra or a skill. */
    private fun entry(pictures: Pictures, table: String, index: Int): Entry? {
        val from = pictures.numbers(table) ?: return null
        val known = tables[table]?.takeIf { it.first === from } ?: (from to List(from.size / ENTRY) { row ->
            Entry(from[row * ENTRY].toInt(), letters(from, row * ENTRY + 1, ENTRY - 1))
        }).also { tables[table] = it }
        return known.second.getOrNull(index)
    }

    /** A text with three characters to each number. */
    private fun letters(from: FloatArray, at: Int, size: Int): String =
        String(CharArray(size * 3) { (from[at + it / 3].toInt() ushr it % 3 * 8 and 0xff).toChar() }).substringBefore('\u0000')

    private class Member(v: IntArray) {
        val health = v[0] ushr 16
        val healthCap = v[0] and 0xffff
        val magic = v[1] ushr 16
        val magicCap = v[1] and 0xffff
        val states = v[2] and 0x7fff
        val who = v[2] ushr 16 and 15
        val face = "face${if (who == 9) 3 else who}" // Heat has two numbers and one face
        val level = v[2] ushr 20 and 0xff
        val fights = v[2] and FIGHTS != 0
        val order = v[2] ushr 29 and 3
        val missing = v[3]
        val mantra = v[4]
        val atma = v[5]
    }

    private fun members(v: GamePanelFrame): List<Member> =
        List(v[Field.Members].coerceIn(0, 5)) { i -> Member(IntArray(MEMBER) { v.word(i * MEMBER + it) }) }

    // ---- Shapes ----

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    /** The ground of everything that is written: a box without two of its corners, as in the game's menus. */
    private fun Pen.window(x: Float, y: Float, w: Float, h: Float, color: Int = WINDOW, cut: Float = 18f, edge: Int = EDGE_COLOR) {
        path.rewind()
        path.moveTo(x + cut, y)
        path.lineTo(x + w, y)
        path.lineTo(x + w, y + h - cut)
        path.lineTo(x + w - cut, y + h)
        path.lineTo(x, y + h)
        path.lineTo(x, y + cut)
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
        if (edge == 0) return
        stroke(edge, 2.5f)
        canvas.drawPath(path, paint)
    }

    /** Writes in the game's letters. [y] is the middle of the line and [h] the height of the capitals. Returns the width. */
    private fun Pen.write(
        text: String, x: Float, y: Float, h: Float, color: Int = WHITE, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
    ): Float {
        val scale = h / CAPITAL
        val natural = pictures.width(LETTERS, text) * scale
        if (natural > 0) {
            val k = min(1f, room / natural)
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

    /** A word or a sign out of the game's pictures, [h] high with its middle at [y]. Returns the width, or 0 when it is not there. */
    private fun Pen.sign(name: String, x: Float, y: Float, h: Float, align: Paint.Align = Paint.Align.LEFT, color: Int = 0): Float {
        val cut = CUTS[name] ?: return 0f
        val w = h * (cut.right - cut.left) / (cut.bottom - cut.top)
        val at = when (align) {
            RIGHT -> x - w
            CENTER -> x - w / 2
            else -> x
        }
        return if (picture(name, at, y - h / 2, w, h, color)) w else 0f
    }

    /** The game's line for HP or MP, which is as long as what is left of them. */
    private fun Pen.wave(name: String, x: Float, y: Float, w: Float, h: Float, now: Int, most: Int, color: Int) {
        val part = now.coerceIn(0, max(1, most)).toFloat() / max(1, most)
        box(x, y - 2f, w, 4f, TROUGH, 0f)
        val cut = CUTS.getValue(name)
        val until = cut.left + ((cut.right - cut.left) * part).toInt()
        if (part > 0 && !pictures.part(canvas, cut.from, cut.left, cut.top, until, cut.bottom, x, y - h / 2, w * (until - cut.left) / (cut.right - cut.left), h)) {
            box(x, y - h * .2f, w * part, h * .4f, color, 0f)
        }
    }

    private fun Pen.chevron(x: Float, y: Float, size: Float, down: Boolean, color: Int) {
        val d = if (down) -size else size
        path.rewind()
        path.moveTo(x - size, y + d * .5f)
        path.lineTo(x, y - d * .5f)
        path.lineTo(x + size, y + d * .5f)
        stroke(color, 9f)
        canvas.drawPath(path, paint)
    }

    // ---- The page ----

    override fun Pen.draw(v: GamePanelFrame) {
        val head = grow(92f, 112f)
        val from = top + head + 12f
        val until = bottom - 12f
        val party = members(v)
        if (v[Field.SagaPlace] == FIGHT) {
            turns(v[Field.TurnIcons], top + 8f, head - 8f)
            window(SIDE, top + 8f, WIDTH - EDGE - SIDE, head - 8f)
            noise(v[Field.SolarNoise], SIDE + 130f, top + 4f + head / 2, head - 8f)
            fight(v, party, from, until - from)
            return
        }
        head(v, top + 8f, head - 8f)
        party(party, SIDE, from, WIDTH - EDGE - SIDE, until - from)
        val w = SIDE - GAP - EDGE
        // Until the map has been loaded, and on a floor that the game has no map of, there is something else to see.
        val seen = seen(pictures)
        val mapped = v[Field.SagaPlace] == DUNGEON && seen != null && floors.any { it.number == v[Field.Storey] && drawn(pictures, seen, it) != null }
        if (mapped && !learns) map(v, EDGE, from, w, until - from) else learning(party, EDGE, from, w, until - from)
    }

    private fun Pen.head(v: GamePanelFrame, y: Float, h: Float) {
        val middle = y + h / 2
        val area = text(v, AREA, 6)
        val part = text(v, NAME, 7)
        window(EDGE, y, SIDE - GAP - EDGE, h)
        val room = SIDE - GAP - EDGE - 60f
        val size = min(32f, h * .36f)
        val named = write(area, EDGE + 28f, middle, size, SOFT, room = if (part.isEmpty() || part == area) room else room * .66f)
        if (part.isNotEmpty() && part != area) write(part, EDGE + 28f + named + 24f, middle, size, WHITE, room = room - named - 24f)

        val x = SIDE
        window(x, y, WIDTH - EDGE - x, h)
        noise(v[Field.SolarNoise], x + 18f, middle, h)
        val right = WIDTH - EDGE - 20f
        val macca = write("%,d".format(Locale.US, v[Field.Money]), right, middle, size, align = RIGHT, room = 190f)
        sign("macca", right - macca - 8f, middle, h * .44f, RIGHT, GOLD)
    }

    /** The solar noise, in the words and with the ring of the game's own display. */
    private fun Pen.noise(noise: Int, x: Float, y: Float, h: Float) {
        val steps = if (noise > 8) 16 - noise else noise
        val size = h * .74f
        val cx = x + size / 2
        if (!picture("ring", x, y - size / 2, size, size)) disc(cx, y, size * .4f, GOLD)
        disc(cx, y, size * .3f * steps / 8, if (steps == 8) GOLD else EMBER)
        val at = x + size + 8f
        val word = when (steps) { 0 -> "noise0"; 4 -> "noise4"; 8 -> "noise8"; else -> null }
        if (word != null) {
            if (sign(word, at, y, h * .28f) == 0f) write(if (steps == 0) "MIN" else if (steps == 4) "HALF" else "MAX", at, y, h * .3f, GOLD)
            return
        }
        val digit = sign("noise$steps", at, y, h * .42f)
        if (digit == 0f || sign("noiseof", at + digit + 2f, y + h * .06f, h * .34f) == 0f) write("$steps/8", at, y, h * .3f, GOLD)
    }

    // ---- The party ----

    private fun Pen.party(members: List<Member>, x: Float, y: Float, w: Float, h: Float) {
        val each = h / max(TEAM, members.size)
        for (i in 0 until max(TEAM, members.size)) {
            val member = members.getOrNull(i)
            if (member != null) card(member, x, y + i * each, w, each - 10f) else window(x, y + i * each, w, each - 10f, BACK)
        }
        onTap(x, y, w, h, holds = false) { learns = !learns }
    }

    private fun Pen.face(member: Member, x: Float, y: Float, h: Float) {
        val w = h * FACE_WIDTH / FACE_HEIGHT
        val fallen = member.health == 0
        if (!pictures.part(canvas, member.face, 0, 0, FACE_WIDTH, FACE_HEIGHT, x, y, w, h, 0)) {
            disc(x + w / 2, y + h / 2, h * .36f, if (fallen) TROUGH else EDGE_COLOR)
            write(NAMES.getOrElse(member.who) { "" }.take(2), x + w / 2, y + h / 2, h * .22f, align = CENTER)
        } else if (fallen) {
            pictures.part(canvas, member.face, 0, 0, FACE_WIDTH, FACE_HEIGHT, x, y, w, h, FALLEN)
        }
    }

    private fun Pen.card(member: Member, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h, if (member.fights) WINDOW else BACK)
        val size = min(h - 8f, 150f)
        face(member, x + 4f, y + h - size - 2f, size)
        val from = x + 24f + size * FACE_WIDTH / FACE_HEIGHT
        val until = x + w - 22f
        val first = y + h * .16f + 6f
        val level = write("${member.level}", until, first, 24f, align = RIGHT)
        if (sign("lv", until - level - 6f, first + 3f, 20f, RIGHT) == 0f) write("LV", until - level - 6f, first + 2f, 19.5f, SOFT, RIGHT)
        // The face says who it is when something is the matter.
        val states = STATES.filterKeys { member.states ushr it and 1 != 0 }.values.joinToString(" ")
        write(states.ifEmpty { NAMES.getOrElse(member.who) { "" } }, from, first, 23f, if (states.isEmpty()) SOFT else ALARM, room = until - level - 58f - from)
        val space = (h - (first - y) - 24f) / 2
        left(member, from, first + 20f, until - from, space, min(32f, space * .5f))
    }

    /** HP and MP, each with [space] for its line, and with the numbers [size] high. */
    private fun Pen.left(member: Member, x: Float, y: Float, w: Float, space: Float, size: Float) {
        for (i in 0..1) {
            val name = if (i == 0) "hp" else "mp"
            val now = if (i == 0) member.health else member.magic
            val most = if (i == 0) member.healthCap else member.magicCap
            val line = y + space * (i + .34f)
            // The game's own rule for the colour of a number.
            val color = when {
                now == 0 -> SOFT
                now * 4 < most -> ALARM
                now * 2 < most -> GOLD
                else -> WHITE
            }
            if (sign(name, x, line, size * .82f) == 0f) write(name.uppercase(Locale.US), x, line, max(19.5f, size * .6f), SOFT)
            val cap = write("/$most", x + w, line, max(23.6f, size * .7f), SOFT, RIGHT)
            write("$now", x + w - cap - 6f, line, size, color, RIGHT)
            wave(name + "wave", x, line + space * .42f, w, space * .19f, now, most, if (i == 0) GOLD else BLUE)
        }
    }

    /** What is the matter with somebody, one below the other. */
    private fun Pen.states(member: Member, x: Float, y: Float, h: Float, w: Float) {
        var line = y
        for ((bit, name) in STATES) if (member.states ushr bit and 1 != 0) {
            write(name, x + 8f, line, h, ALARM, room = w)
            line += h * 1.6f
        }
    }

    // ---- What they learn ----

    private fun Pen.learning(members: List<Member>, x: Float, y: Float, w: Float, h: Float) {
        val each = h / max(TEAM, members.size)
        for (i in 0 until max(TEAM, members.size)) {
            val at = y + i * each
            val member = members.getOrNull(i)
            window(x, at, w, each - 10f, if (member?.fights == true) WINDOW else BACK)
            if (member == null) continue
            val size = min(each - 18f, 200f)
            face(member, x + 6f, at + each - 12f - size, size)
            val from = x + 30f + size * FACE_WIDTH / FACE_HEIGHT
            val until = x + w - 28f
            val first = at + (each - 10f) * .27f
            val second = at + (each - 10f) * .64f
            write("LV ${member.level}", from, first, 26f)
            val next = write("%,d".format(Locale.US, member.missing), until, first, 26f, align = RIGHT)
            write("NEXT LV", until - next - 14f, first, 20f, SOFT, RIGHT)
            val mantra = entry(pictures, "mantras", member.mantra)
            if (member.mantra == 0 || mantra == null) continue
            val whole = mantra.number
            val done = write("%,d/%,d".format(Locale.US, member.atma, whole), until, second, 25f, align = RIGHT)
            write(mantra.name, from, second, 28f, GOLD, room = until - from - done - 24f)
            val line = second + (each - 10f) * .2f
            box(from, line, until - from, 9f, TROUGH, 0f)
            box(from, line, (until - from) * min(1f, member.atma.toFloat() / max(1, whole)), 9f, VIOLET, 0f)
        }
    }

    // ---- The map ----

    private class Floor(val number: Int, val name: String, val x: Float, val z: Float, val cell: Float, val columns: Int, val rows: Int, val first: Int)

    /** One floor of the map, made of what the player has seen: in the game's unit, with the south below. */
    private class Drawn(val land: Path, val colors: Map<Int, Path>, val cells: Path, val left: Float, val top: Float, val right: Float, val bottom: Float)

    private var floorsOf: FloatArray? = null
    private var floors: List<Floor> = emptyList()
    private val drawn = HashMap<Int, Drawn?>()
    private var drawnWith: FloatArray? = null

    /** The picture "seen" as long as it is that of the reading, and what it says about the floors. */
    private fun seen(pictures: Pictures): FloatArray? {
        val numbers = pictures.numbers("seen")?.takeIf { it.size > 2 && it[2].toInt() == area } ?: return null
        if (numbers !== floorsOf) {
            floorsOf = numbers
            drawn.clear()
            val count = numbers[1].toInt().coerceIn(0, MOST_FLOORS)
            var first = (1 + GROUPS + count * 3) * ROW
            floors = List(count) { i ->
                val at = (1 + GROUPS + i * 3) * ROW
                Floor(i, letters(numbers, at + ROW, 2 * ROW), numbers[at], numbers[at + 1], numbers[at + 2], numbers[at + 3].toInt(), numbers[at + 4].toInt(), first)
                    .also { first += it.rows * ROW }
            }
            if (first > numbers.size) floors = emptyList()
        }
        return numbers
    }

    /** Whether the player has been in a part of the area. */
    private fun known(seen: FloatArray, group: Int, part: Int): Boolean =
        group in 0 until GROUPS && part in 0 until 64 && seen[(1 + group) * ROW + part / 16].toInt() ushr part % 16 and 1 != 0

    private fun uncovered(seen: FloatArray, floor: Floor, column: Int, row: Int): Boolean =
        column in 0 until min(floor.columns, 80) && row in 0 until floor.rows && seen[floor.first + row * ROW + column / 16].toInt() ushr column % 16 and 1 != 0

    private fun drawn(pictures: Pictures, seen: FloatArray, floor: Floor): Drawn? {
        val map = pictures.numbers("map")?.takeIf { it.isNotEmpty() && it[0].toInt() == area } ?: return null
        if (map !== drawnWith) {
            drawnWith = map
            drawn.clear()
        }
        return drawn.getOrPut(floor.number) {
            val cells = Path()
            var left = Float.MAX_VALUE
            var top = Float.MAX_VALUE
            var right = -Float.MAX_VALUE
            var bottom = -Float.MAX_VALUE
            for (row in 0 until floor.rows) {
                var column = 0
                while (column < floor.columns) {
                    val start = column
                    while (uncovered(seen, floor, column, row)) column++
                    if (column > start) {
                        val x = floor.x + start * floor.cell - MARGIN
                        val y = -floor.z + row * floor.cell - MARGIN
                        val x2 = floor.x + column * floor.cell + MARGIN
                        val y2 = y + floor.cell + 2 * MARGIN
                        cells.moveTo(x, y)
                        cells.lineTo(x2, y)
                        cells.lineTo(x2, y2)
                        cells.lineTo(x, y2)
                        cells.close()
                        left = min(left, x)
                        top = min(top, y)
                        right = max(right, x2)
                        bottom = max(bottom, y2)
                    }
                    column++
                }
            }
            // Each colour of the game's is one shape, and all of them together have an outline.
            val land = Path()
            val colors = LinkedHashMap<Int, Path>()
            for (at in TRIANGLE until map.size - TRIANGLE + 1 step TRIANGLE) {
                if (map[at + 2].toInt() != floor.number || !known(seen, map[at].toInt(), map[at + 1].toInt())) continue
                for (shape in listOf(land, colors.getOrPut(map[at + 3].toInt()) { Path() })) {
                    shape.moveTo(map[at + 4], -map[at + 5])
                    shape.lineTo(map[at + 6], -map[at + 7])
                    shape.lineTo(map[at + 8], -map[at + 9])
                    shape.close()
                }
            }
            if (right < left || colors.isEmpty()) null else Drawn(land, colors, cells, left, top, right, bottom)
        }
    }

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h, MAP)
        val seen = seen(pictures)
        val here = v[Field.Storey]
        val visited = if (seen == null) emptyList() else floors.filter { drawn(pictures, seen, it) != null }
        val floor = visited.firstOrNull { it.number == if (chosen >= 0) chosen else here }
        val drawing = if (seen == null || floor == null) null else drawn(pictures, seen, floor)
        if (seen == null || floor == null || drawing == null) return
        val onIt = floor.number == here
        val px = v[Field.East].toFloat()
        val py = -v[Field.North].toFloat()

        canvas.save()
        canvas.clipRect(x + 3f, y + 3f, x + w - 3f, y + h - 3f)
        val room = 24f
        // The buttons for the other floors are at the right.
        val wide = if (visited.size > 1) w - 118f else w
        val whole = min(MOST, min((wide - 2 * room) / (drawing.right - drawing.left), (h - 2 * room) / (drawing.bottom - drawing.top)))
        val close = near && onIt
        val k = if (close) max(NEAR, whole) else whole
        val ox = x + wide / 2 - (if (close) px else (drawing.left + drawing.right) / 2) * k
        val oy = y + h / 2 - (if (close) py else (drawing.top + drawing.bottom) / 2) * k
        canvas.save()
        canvas.translate(ox, oy)
        canvas.scale(k, k)
        canvas.clipPath(drawing.cells)
        stroke(LINES, 2 * MARGIN)
        canvas.drawPath(drawing.land, paint)
        for ((color, shape) in drawing.colors) {
            fill(LIGHTER[color] ?: (color or BLACK))
            canvas.drawPath(shape, paint)
        }
        canvas.restore()

        val stops = pictures.numbers("stops")
        val size = (k * 900f).coerceIn(46f, 70f)
        if (stops != null) for (at in 0 until stops.size - STOP + 1 step STOP) {
            if (stops[at + 2].toInt() != floor.number || !known(seen, stops[at].toInt(), stops[at + 1].toInt())) continue
            val column = ((stops[at + 4] - floor.x) / floor.cell).toInt()
            val row = ((floor.z - stops[at + 5]) / floor.cell).toInt()
            if (!uncovered(seen, floor, column, row)) continue
            val name = SIGNS[stops[at + 3].toInt()] ?: continue
            val cut = CUTS.getValue(name)
            val high = size * (cut.bottom - cut.top) / 24f
            sign(name, ox + stops[at + 4] * k, oy - stops[at + 5] * k, high, CENTER)
        }
        if (onIt) {
            // Which way the camera looks and which way he does, as on the game's own map.
            val hx = ox + px * k
            val hy = oy + py * k
            canvas.save()
            canvas.rotate(v[Field.View].toFloat(), hx, hy)
            picture("view", hx - 40f, hy - 70f, 80f, 70f)
            canvas.restore()
            canvas.save()
            canvas.rotate(v[Field.Facing].toFloat(), hx, hy)
            if (!picture("me", hx - 27f, hy - 30f, 54f, 60f)) arrow(hx, hy, 46f)
            canvas.restore()
        }
        canvas.restore()
        onTap(x, y, w, h, holds = false) { near = !near }

        if (!onIt) write(floor.name, x + 28f, y + 40f, 28f, GOLD, room = w * .6f)
        if (!close) write(I18n.get("secondScreen.gauges.tapZoom"), x + 28f, y + h - 32f, 19f, SOFT, room = w * .5f)
        // The other floors he has been on, with the higher ones above.
        val index = visited.indexOf(floor)
        for ((step, up) in listOf(1 to true, -1 to false)) {
            val other = visited.getOrNull(index + step) ?: continue
            val bx = x + w - 124f
            val by = if (up) y + 16f else y + h - 124f
            window(bx, by, 108f, 108f, WINDOW)
            val lines = lines(other.name)
            val less = 8f * (lines.size - 1)
            chevron(bx + 54f, by + if (up) 34f - less else 76f + less, 26f, !up, GOLD)
            for ((i, line) in lines.withIndex())
                write(line, bx + 54f, by + (if (up) 78f else 32f) - 14f * (lines.size - 1) + 28f * i, 20f, align = CENTER, room = 96f)
            onTap(bx, by, 108f, 108f, holds = false) { chosen = if (other.number == here) -1 else other.number }
        }
    }

    /** A name in two lines that are about as long, or in one if it has only one word. */
    private fun lines(name: String): List<String> {
        val words = name.split(' ')
        return (1 until words.size).map { listOf(words.take(it).joinToString(" "), words.drop(it).joinToString(" ")) }
            .minByOrNull { max(it[0].length, it[1].length) } ?: listOf(name)
    }

    private fun Pen.arrow(x: Float, y: Float, size: Float) {
        path.rewind()
        path.moveTo(x, y - size * .5f)
        path.lineTo(x + size * .36f, y + size * .42f)
        path.lineTo(x, y + size * .2f)
        path.lineTo(x - size * .36f, y + size * .42f)
        path.close()
        fill(RED)
        canvas.drawPath(path, paint)
        stroke(WHITE, 3f)
        canvas.drawPath(path, paint)
    }

    // ---- A fight ----

    /** The game's icons for the turns that are left, in the colour of the side they belong to. Of a half one the right half is dark. */
    private fun Pen.turns(icons: Int, y: Float, h: Float) {
        window(EDGE, y, SIDE - GAP - EDGE, h)
        val enemies = icons and ENEMIES_TURN != 0
        val high = min(h - 16f, 80f)
        val step = (SIDE - GAP - EDGE - 30f) / TURNS
        for (i in 0 until TURNS) {
            val left = icons ushr i * 2 and 3
            if (left == 0) continue
            val x = EDGE + 15f + (i + .5f) * step
            val name = if (enemies) "red" else "blue"
            val w = sign(name, x, y + h / 2, high, CENTER, if (left == 1) EDGE_COLOR else 0)
            if (w > 0 && left == 1) pictures.part(canvas, name, 0, 0, HALF_ICON, ICON_HEIGHT, x - w / 2, y + (h - high) / 2, w / 2, high)
            if (w == 0f) disc(x, y + h / 2, high * .4f, if (left == 1) EDGE_COLOR else if (enemies) RED else BLUE)
        }
    }

    private fun Pen.fight(v: GamePanelFrame, members: List<Member>, y: Float, h: Float) {
        val each = h / TEAM
        val w = SIDE - GAP - EDGE
        for (i in 0 until TEAM) {
            val member = members.getOrNull(i)?.takeIf { it.fights }
            if (member != null) fighter(member, v[Field.Selected] == i, EDGE, y + i * each, w, each - 10f) else window(EDGE, y + i * each, w, each - 10f, BACK)
        }

        val x = SIDE
        val right = WIDTH - EDGE - x
        val others = members.filterNot { it.fights }.take(2)
        val rest = others.size * 116f
        val acting = members.getOrNull(v[Field.Selected])
        if (acting != null) skills(v, acting, x, y, right, h - rest - 10f) else banner(v[Field.TurnIcons] and ENEMIES_TURN != 0, x, y, right, h - rest - 10f)
        for ((i, member) in others.withIndex()) {
            val at = y + h - rest + i * 116f
            window(x, at, right, 106f, BACK)
            face(member, x + 4f, at + 4f, 100f)
            left(member, x + 104f, at + 4f, right - 126f, 48f, 24f)
        }
    }

    /** One of the three who fight, with a number for when it is his turn, as in the game. */
    private fun Pen.fighter(member: Member, acts: Boolean, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h, if (acts) TURN else WINDOW, edge = if (acts) GOLD else EDGE_COLOR)
        val size = min(h - 6f, 246f)
        face(member, x + 4f, y + h - size - 2f, size)
        val from = x + 36f + size * FACE_WIDTH / FACE_HEIGHT
        if (member.order > 0) write("${member.order}", from, y + h * .3f, 44f, if (acts) WHITE else SOFT)
        states(member, from, y + h * .56f, 21f, 128f)
        left(member, from + 140f, y + h * .06f, x + w - 26f - from - 140f, h * .46f, min(60f, h * .24f))
    }

    /** Whose turn it is, in the words of the game. */
    private fun Pen.banner(enemies: Boolean, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        val middle = x + w / 2
        val cut = CUTS.getValue(if (enemies) "enemy" else "player")
        val high = (w - 90f) * (cut.bottom - cut.top) / (cut.right - cut.left)
        if (sign(if (enemies) "enemy" else "player", middle, y + h * .44f, high, CENTER) == 0f) {
            write(if (enemies) "ENEMY" else "PLAYER", middle, y + h * .44f, 48f, if (enemies) ALARM else BLUE, CENTER)
        }
        if (sign("turn", middle, y + h * .44f + high, high * .7f, CENTER) == 0f) write("TURN", middle, y + h * .44f + 72f, 34f, WHITE, CENTER)
    }

    private fun Pen.skills(v: GamePanelFrame, member: Member, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        write(NAMES.getOrElse(member.who) { "" }, x + 28f, y + 38f, 28f, GOLD)
        val step = min((h - 74f) / SKILLS_COUNT, 92f)
        for (i in 0 until SKILLS_COUNT) {
            val word = v.word(SKILLS + i)
            val skill = entry(pictures, "skills", word and 0xffff)
            if (word == 0 || skill == null) continue
            val line = y + 66f + (i + .5f) * step
            window(x + 14f, line - step * .44f, w - 28f, step * .88f, BACK, 10f, 0)
            val cost = word ushr 16 and 0x3ff
            var room = w - 60f
            if (cost > 0) {
                val name = if (word and TAKES_HEALTH != 0) "hp" else "mp"
                if (sign(name, x + w - 26f, line + 2f, 20f, RIGHT) == 0f) write(name.uppercase(Locale.US), x + w - 26f, line, 19.5f, SOFT, RIGHT)
                room -= 72f + write("$cost", x + w - 72f, line, 25f, align = RIGHT)
            }
            write(skill.name, x + 30f, line, 25f, if (cost > 0) WHITE else SOFT, room = room)
        }
    }

    private companion object {
        const val WIDTH = GamePanelFit.WIDTH
        const val EDGE = 20f
        const val GAP = 14f

        /** Where the party's column begins. */
        const val SIDE = 806f

        /** So many of the party fight. */
        const val TEAM = 3

        const val DUNGEON = 2
        const val FIGHT = 3

        // Where things are in the frame's points; see GamePanels.h.
        const val MEMBER = 6
        const val AREA = 30
        const val NAME = 36
        const val SKILLS = 43
        const val SKILLS_COUNT = 8
        const val FIGHTS = 1 shl 28
        const val TAKES_HEALTH = 1 shl 30

        /** The icons in [Field.TurnIcons], and the bit there for the enemies' side. */
        const val TURNS = 8
        const val ENEMIES_TURN = 1 shl 16
        const val HALF_ICON = 19
        const val ICON_HEIGHT = 31

        /** The numbers of a row in the tables of names: one, and the name. */
        const val ENTRY = 8

        // The rows of the pictures "seen", "map" and "stops".
        const val ROW = 5
        const val GROUPS = 64
        const val MOST_FLOORS = 32
        const val TRIANGLE = 10
        const val STOP = 6

        /** What the game adds around each cell. */
        const val MARGIN = 50f

        /** The units to one of the game's in the near view, and the most in the whole one. */
        const val NEAR = .11f
        const val MOST = .09f

        /** The part of the picture that has the face. The rest has the sign of the one's first mantra. */
        const val FACE_WIDTH = 84
        const val FACE_HEIGHT = 100

        const val GROUND = 0xff120e18.toInt()
        const val WINDOW = 0xff241c32.toInt()
        const val BACK = 0xff1a1524.toInt()
        const val TURN = 0xff4a2f5e.toInt()
        const val EDGE_COLOR = 0xff5a4a78.toInt()
        const val MAP = 0xff16111d.toInt()
        const val LINES = 0xffc9b48a.toInt()
        const val BLACK = 0xff000000.toInt()
        const val TROUGH = 0xff41374f.toInt()
        const val WHITE = 0xfff6f1fb.toInt()
        const val SOFT = 0xffb6abc8.toInt()
        const val GOLD = 0xfff1cb86.toInt()
        const val EMBER = 0xffb8693a.toInt()
        const val BLUE = 0xff9c9ef8.toInt()
        const val VIOLET = 0xffb27cf0.toInt()
        const val RED = 0xffe0405a.toInt()
        const val ALARM = 0xffff7a6c.toInt()
        const val FALLEN = 0xb0401420.toInt()

        /** The game's lettering, and where its capitals are in their cells. */
        val LETTERS = Sheet("letters", String(CharArray(96) { ' ' + it }), 32, 24, 24, shaped = true, gap = 1, space = 7)
        const val CAPITAL = 17f
        const val MIDDLE = 11.5f

        val NAMES = listOf("", "Serph", "Sera", "Heat", "Argilla", "Gale", "Cielo", "Roland", "Seraph", "Heat")

        /** What each bit of somebody's states means, in the words of the game. */
        val STATES = mapOf(
            1 to "Shock", 2 to "Freeze", 3 to "Sleep", 4 to "Mute", 5 to "Panic", 7 to "Poison", 8 to "Stun", 9 to "Charm", 10 to "Curse", 11 to "Stone",
        )

        /** The game's colours of the map are for a dark screen. The land is lighter here, the doors keep theirs. */
        val LIGHTER = mapOf(0x3a3732 to 0xff5b5667.toInt(), 0x352121 to 0xff5a3a44.toInt(), 0x412350 to 0xff63407a.toInt())

        /** Which picture stands for each kind of sign on the map. */
        val SIGNS = mapOf(
            1 to "lift", 2 to "up", 3 to "down", 4 to "karma", 5 to "exit", 6 to "smallgreen", 7 to "ammo", 8 to "smallkarma",
            9 to "smallammo", 10 to "blade", 11 to "teeth", 12 to "hole",
        )

        val CUTS: Map<String, Cut> = buildMap {
            put("hp", Cut("gauges", 105, 3, 126, 14))
            put("mp", Cut("gauges", 105, 17, 126, 28))
            put("hpwave", Cut("gauges", 2, 2, 79, 15))
            put("mpwave", Cut("gauges", 2, 17, 79, 29))
            put("lv", Cut("gauges", 60, 47, 78, 57))
            put("macca", Cut("common", 28, 23, 54, 45))
            put("noise1", Cut("noise", 4, 2, 15, 19))
            put("noise2", Cut("noise", 1, 21, 16, 38))
            put("noise3", Cut("noise", 1, 40, 16, 57))
            put("noise5", Cut("noise", 54, 83, 69, 100))
            put("noise6", Cut("noise", 58, 111, 73, 128))
            put("noise7", Cut("noise", 74, 111, 89, 128))
            put("noiseof", Cut("noise", 72, 81, 88, 96))
            put("noise0", Cut("noise", 89, 81, 126, 96))
            put("noise4", Cut("noise", 79, 95, 127, 110))
            put("noise8", Cut("noise", 89, 109, 128, 124))
            put("ring", Cut("noise", 53, 0, 128, 81))
            put("view", Cut("field", 34, 36, 57, 56))
            put("me", Cut("field", 21, 37, 32, 49))
            put("red", Cut("turns", 3, 5, 41, 36))
            put("blue", Cut("turns", 3, 43, 41, 74))
            put("player", Cut("ours", 5, 2, 110, 21))
            put("turn", Cut("ours", 2, 80, 55, 92))
            put("enemy", Cut("enemies", 10, 2, 103, 21))
            put("exit", Cut("signs", 2, 2, 53, 27))
            put("blade", Cut("signs", 55, 2, 82, 26))
            put("teeth", Cut("signs", 84, 2, 103, 23))
            put("smallkarma", Cut("signs", 106, 2, 125, 23))
            put("lift", Cut("signs", 2, 29, 25, 60))
            put("hole", Cut("signs", 27, 29, 46, 52))
            put("down", Cut("signs", 48, 29, 63, 50))
            put("up", Cut("signs", 65, 29, 80, 50))
            put("smallammo", Cut("signs", 83, 28, 102, 49))
            put("smallgreen", Cut("signs", 106, 28, 125, 49))
            put("ammo", Cut("marks", 1, 2, 31, 35))
            put("karma", Cut("marks", 33, 2, 63, 35))
        }

        /** The pictures that only parts are taken from. */
        val SHEETS = setOf("signs", "marks", "noise", "common", "field", "turns", "ours", "enemies")
    }
}
