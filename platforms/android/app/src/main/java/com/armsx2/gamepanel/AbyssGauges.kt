// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Tales of the Abyss: the game's own map of the world with the party's place on it, and beside it the party. In a fight it is
 * the fighters, the foe that is aimed at, the artes on the buttons and the items. The paper, the lettering, the faces and the
 * signs are those of the game's menus.
 */
internal class AbyssGauges : GameGauges() {
    /** A part of one of the game's pictures, from its left and upper edge to the right and the lower one. */
    private class Cut(val from: String, val left: Int, val top: Int, val right: Int, val bottom: Int)

    /** The pictures go by the map, which changes with the story, and the synopsis by its newest page. */
    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override val changing: Int get() = GamePanelNative.DISC_PART shl 1
    override fun painted(v: GamePanelFrame): Int = v[Field.AbyssDiary]
    override fun stays(name: String): Boolean = name != "map" && name != "diary"

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        for ((name, image) in textures) if (name !in SHEETS) put(name, image)
        for ((name, cut) in CUTS) textures[cut.from]?.let {
            put(name, Bitmap.createBitmap(it, cut.left, cut.top, cut.right - cut.left, cut.bottom - cut.top))
        }
    }

    override val bar = BarColours(WOOD, PAPER, YELLOW)

    /** Whether the map shows what is around the party instead of all of the world. */
    private var near = false

    /** What a tap has opened over the map or over the artes: a number of [Sheets], or 0. */
    private var open = 0

    /** Which part of the synopsis is open, from 0. */
    private var leaf = 0
    private var place = 0

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val before = place
        place = v[Field.AbyssPlace]
        // What was open in a fight is of no use after it.
        if (before != place && (before == FIGHT || place == FIGHT)) open = 0
        return before != place
    }

    override fun reset() {
        place = 0
        open = 0
    }

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if (place == FIGHT) add(Item.Party)
        if (place == WORLD && open == 0 && "map" in pictures) {
            add(Item.Map)
            add(Item.Compass)
        }
    }

    // ---- What comes as numbers ----

    /** A row of the pictures that stand for the game's tables: what they have about a place, an arte, an item or a recipe. */
    private class Entry(val numbers: IntArray, val name: String)

    private val tables = HashMap<String, Pair<FloatArray, List<Entry>>>()

    /** The text in numbers from [from] on, three characters to each. */
    private fun letters(numbers: FloatArray, from: Int, count: Int): String =
        String(CharArray(count * 3) { (numbers[from + it / 3].toInt() ushr it % 3 * 8 and 0xff).toChar() }).substringBefore('\u0000')

    private fun table(pictures: Pictures, name: String): List<Entry> {
        val from = pictures.numbers(name) ?: return emptyList()
        return (tables[name]?.takeIf { it.first === from } ?: (from to List(from.size / ENTRY) { row ->
            Entry(IntArray(NUMBERS) { from[row * ENTRY + it].toInt() }, letters(from, row * ENTRY + NUMBERS, ENTRY - NUMBERS))
        }).also { tables[name] = it }).second
    }

    private fun entry(pictures: Pictures, name: String, index: Int): Entry? = table(pictures, name).getOrNull(index)

    /** The title and the text of the newest page of the synopsis, or null as long as they are those of another one. */
    private fun diary(v: GamePanelFrame, pictures: Pictures): Pair<String, String>? {
        val from = pictures.numbers("diary")?.takeIf { it.size > 1 && it[0].toInt() == v[Field.AbyssDiary] } ?: return null
        if (written?.first !== from) written = from to letters(from, 1, from.size - 1)
        val all = written!!.second
        return all.substringBefore('\t') to all.substringAfter('\t', "")
    }

    private var written: Pair<FloatArray, String>? = null

    private fun GamePanelFrame.word(at: Int): Int = values[Field.Points.ordinal + at]

    private class Member(
        val who: Int, val level: Int, val health: Int, val healthCap: Int, val tech: Int, val techCap: Int, val next: Int, val limit: Int, val states: Int,
    )

    private fun members(v: GamePanelFrame): List<Member> = List(v[Field.Members].coerceIn(0, PARTY)) {
        val at = it * 4
        val states = v.word(at + 3)
        Member(
            states ushr 12 and 15, states ushr 16 and 0xff, v.word(at) ushr 16, v.word(at) and 0xffff, v.word(at + 1) ushr 16, v.word(at + 1) and 0xffff,
            v.word(at + 2), states ushr 24 and 0xff, states and 0xfff,
        )
    }

    /** How many there are of each item that is of use in a fight, by its number in the game. */
    private fun items(v: GamePanelFrame): List<Pair<Int, Int>> = List(ITEMS) {
        (if (it < FIRST_ITEMS) 1 + it else SECOND_ITEM + it - FIRST_ITEMS) to (v.word(BAG + it / 4) ushr it % 4 * 8 and 0xff)
    }

    // ---- Shapes ----

    override fun Pen.ground() {
        canvas.drawColor(WOOD)
    }

    /** A sheet of the menu's paper. */
    private fun Pen.sheet(x: Float, y: Float, w: Float, h: Float, light: Boolean = false) {
        box(x + 4f, y + 5f, w, h, SHADE, 5f)
        box(x, y, w, h, if (light) CREAM else PAPER, 5f)
    }

    /** The gold that the menu has at the side of everything that it names. */
    private fun Pen.gold(x: Float, y: Float, w: Float, h: Float) {
        if (!picture("gold", x, y, w, h)) box(x, y, w, h, GOLD, 0f)
    }

    /** How wide a text is in letters of the height [h]. */
    private fun Pen.wide(text: String, h: Float): Float {
        val w = pictures.width(LETTERS, text) * h / CAPITAL
        if (w > 0) return w
        paint.textSize = h * PLAIN
        return paint.measureText(text)
    }

    /**
     * Writes in the game's letters. [y] is the middle of the capitals and [h] their height. Returns the width.
     */
    private fun Pen.write(
        text: String, x: Float, y: Float, h: Float, color: Int = INK, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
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
        label(text, x, y + h * .5f, h * PLAIN, color, align, width = room)
        return min(room, paint.measureText(text))
    }

    /** A word or a sign out of the game's menus, [h] high with its middle at [y]. Returns the width, or 0 when it is not there. */
    private fun Pen.sign(name: String, x: Float, y: Float, h: Float, color: Int = 0, align: Paint.Align = Paint.Align.LEFT): Float {
        val cut = CUTS[name] ?: return 0f
        val w = h * (cut.right - cut.left) / (cut.bottom - cut.top)
        val at = when (align) {
            RIGHT -> x - w
            CENTER -> x - w / 2
            else -> x
        }
        return if (picture(name, at, y - h / 2, w, h, color)) w else 0f
    }

    /** One of the menu's own small captions, or the same word in letters. */
    private fun Pen.caption(name: String, x: Float, y: Float, h: Float, align: Paint.Align = Paint.Align.LEFT): Float {
        val w = sign("word$name", x, y, h, 0, align)
        return if (w > 0f) w else write(name, x, y, h * .8f, INK, align)
    }

    private fun Pen.gauge(x: Float, y: Float, w: Float, h: Float, now: Int, most: Int, color: Int) {
        box(x, y, w, h, TROUGH, 0f)
        val part = w * now.coerceIn(0, max(1, most)) / max(1, most)
        if (part > 0) {
            box(x, y, part, h, color, 0f)
            line(x, y + h * .28f, x + part, y + h * .28f, LIGHT, h * .2f)
        }
        line(x, y + h, x + w, y + h, INK, 2f)
    }

    // ---- The page ----

    override fun Pen.draw(v: GamePanelFrame) {
        if (v[Field.AbyssPlace] == FIGHT) fight(v) else journey(v)
    }

    private fun Pen.journey(v: GamePanelFrame) {
        val from = top + EDGE
        val until = bottom - EDGE
        // The map is a square. What a higher page has below it goes to the synopsis.
        val strip = max(96f, until - from - GAP - 792f)
        val side = min(until - from - GAP - strip, 792f)
        when (open) {
            DIARY -> pageOf(v, EDGE, from, side, side)
            BAG_OPEN -> bag(v, EDGE, from, side, side)
            else -> map(v, EDGE, from, side)
        }
        synopsis(v, EDGE, until - strip, side, strip)
        val x = EDGE + side + GAP
        val w = WIDTH - EDGE - x
        place(v, x, from, w)
        val party = members(v)
        val cook = v.word(COOK)
        val first = from + HEAD + GAP
        // With everybody there the kitchen is in the bag, which a tap opens.
        val kitchen = if (cook != 0 && party.size < PARTY) COOK_HEIGHT + GAP else 0f
        val each = min((until - kitchen - first + 8f) / max(1, party.size), 170f)
        for ((i, member) in party.withIndex()) row(member, x, first + i * each, w, each - 8f)
        if (kitchen > 0f) cooking(cook, x, until - COOK_HEIGHT, w, COOK_HEIGHT)
        onTap(x, first, w, until - first, holds = false) { open = if (open == BAG_OPEN) 0 else BAG_OPEN }
    }

    /** Where the party is, its money and the time, as at the foot of the menu. */
    private fun Pen.place(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        sheet(x, y, w, HEAD)
        gold(x, y, 14f, HEAD)
        val name = v.text(REST, 12)
        val lines = lines(name, w - 40f) { wide(it, 27f) }
        if (lines.size < 2) write(name.ifEmpty { "-" }, x + 28f, y + 31f, 27f, room = w - 40f)
        else for (i in 0..1) write(if (i == 0) lines[0] else name.substring(lines[0].length).trim(), x + 28f, y + 17f + i * 27f, 20f, room = w - 40f)
        gold(x + 14f, y + 58f, w - 14f, 4f)
        val middle = y + 84f
        val time = v[Field.Played]
        val clock = caption("Time", x + 28f, middle, 24f)
        write("%d:%02d".format(Locale.US, time / 3600, time / 60 % 60), x + 38f + clock, middle, 25f)
        val gald = caption("Gald", x + w - 14f, middle, 24f, RIGHT)
        write("%,d".format(Locale.US, v[Field.Money]), x + w - 24f - gald, middle, 25f, align = RIGHT, room = 190f)
    }

    private fun Pen.face(member: Member, x: Float, y: Float, w: Float) {
        val h = w * FACE_HEIGHT / FACE_WIDTH
        val fallen = member.health == 0
        if (!picture((if (fallen) "fallen" else "face") + member.who, x, y, w, h)) box(x, y, w, h, if (fallen) DIM else CREAM, 3f)
        // What is the matter stands on the picture, from its lower corner on.
        val size = max(30f, w * .23f)
        val columns = ((w - 4f) / (size + 2f)).toInt()
        for ((i, bit) in STATES.indices.filter { member.states ushr it and 1 != 0 }.withIndex()) {
            val left = x + 3f + i % columns * (size + 2f)
            val upper = y + h - 3f - size - i / columns * (size + 2f)
            if (!picture("state$bit", left, upper, size, size)) {
                box(left, upper, size, size, RED, 3f)
                write(STATES[bit].take(1), left + size / 2, upper + size / 2, size * .64f, CREAM, CENTER)
            }
        }
    }

    /** Somebody of the party, as the menu has them. */
    private fun Pen.row(member: Member, x: Float, y: Float, w: Float, h: Float) {
        sheet(x, y, w, h)
        gold(x, y, 8f, h)
        val wide = min((h - 12f) * FACE_WIDTH / FACE_HEIGHT, 138f)
        face(member, x + 14f, y + 6f, wide)
        val from = x + 24f + wide
        val until = x + w - 12f
        val first = y + h * .155f
        write(NAMES.getOrElse(member.who) { "" }, from, first, 24f)
        val level = write("${member.level}", until, first, 24f, align = RIGHT)
        caption("LV", until - level - 6f, first, 24f, RIGHT)

        val half = (until - from - 14f) / 2
        for (i in 0..1) {
            val at = from + i * (half + 14f)
            caption(if (i == 0) "HP" else "TP", at, y + h * .485f, 24f)
            val now = if (i == 0) member.health else member.tech
            val most = if (i == 0) member.healthCap else member.techCap
            write("$now", at + half, y + h * .475f, 24f, if (i == 0 && now * 4 < most) RED else INK, RIGHT)
            gauge(at, y + h * .63f, half, 8f, now, most, if (i == 0) HEALTH else TECH)
        }
        // The number needs more of the line than the gauge beside it.
        val last = y + h * .855f
        val part = (until - from) * .59f
        val next = caption("NEXT", from, last, 24f)
        write("${member.next}", from + part, last, 24f, align = RIGHT, room = part - next - 6f)
        val limit = caption("OL", from + part + 14f, last, 24f)
        gauge(from + part + 22f + limit, last - 4f, until - from - part - 22f - limit, 9f, member.limit, 100, LIMIT)
    }

    // ---- The map ----

    /** A place of the game's, by its row in the picture "places", and where it is on the page. */
    private class Mark(val row: Int, val name: String, val x: Float, val y: Float)

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, side: Float) {
        box(x + 4f, y + 5f, side, side, SHADE, 5f)
        box(x, y, side, side, SEA, 0f)
        val there = v[Field.East] >= 0
        val px = v[Field.East] / 100f
        val py = v[Field.North] / 100f
        val shown = if (near && there) NEAR else MAP
        val left = if (near && there) (px - shown / 2).coerceIn(0f, MAP - shown) else 0f
        val upper = if (near && there) (py - shown / 2).coerceIn(0f, MAP - shown) else 0f
        val k = side / shown
        canvas.save()
        canvas.clipRect(x, y, x + side, y + side)
        picture("map", x - left * k, y - upper * k, MAP * k, MAP * k)
        val marks = table(pictures, "places").withIndex().filter { (i, _) -> v.word(MARKS + i / 32) ushr i % 32 and 1 != 0 }.map { (i, spot) ->
            Mark(i, spot.name, x + (spot.numbers[0] - left) * k, y + (spot.numbers[1] - upper) * k)
        }.filter { it.x in x..x + side && it.y in y..y + side }
        val size = if (near) 13f else 9f
        if (near) {
            // No name covers another one or a mark. A town or a dungeon has its name all the same, a point to search only with room.
            val taken = ArrayList(marks.map { floatArrayOf(it.x - size, it.y - size, it.x + size, it.y + size) })
            if (there) taken += floatArrayOf(x + (px - left) * k - 26f, y + (py - upper) * k - 26f, x + (px - left) * k + 26f, y + (py - upper) * k + 26f)
            for (mark in marks) {
                val w = wide(mark.name, 22f) + 16f
                val at = (mark.x - w / 2).coerceIn(x + 2f, max(x + 2f, x + side - 2f - w))
                val free = listOf(33f, -33f, 60f, -60f).map { mark.y + it }.firstOrNull { line ->
                    line > y + 18f && line < y + side - 18f && taken.none { it[0] < at + w && at < it[2] && it[1] < line + 18f && line - 17f < it[3] }
                }
                val line = free ?: if (mark.row < TOWNS + CAVES) mark.y + 33f else continue
                taken += floatArrayOf(at, line - 17f, at + w, line + 18f)
                box(at, line - 16f, w, 34f, VEIL, 6f)
                write(mark.name, at + 8f, line, 22f, CREAM)
            }
        }
        for (mark in marks) {
            disc(mark.x, mark.y, size, INK)
            disc(mark.x, mark.y, size * .68f, if (mark.row < TOWNS) TOWN else if (mark.row < TOWNS + CAVES) CAVE else SEARCH)
        }
        val ship = v.word(SHIP)
        if (ship != 0) ship(x + ((ship ushr 16) / 100f - left) * k, y + ((ship and 0xffff) / 100f - upper) * k)
        if (there) party(v, x + (px - left) * k, y + (py - upper) * k)
        canvas.restore()
        onTap(x, y, side, side, holds = false) { near = !near }
    }

    /** The ship that flies: a pair of wings. */
    private fun Pen.ship(x: Float, y: Float) {
        for ((size, color) in listOf(24f to INK, 18f to YELLOW)) {
            path.rewind()
            path.moveTo(x, y - size)
            path.lineTo(x + size * 1.2f, y + size * .5f)
            path.lineTo(x, y + size * .1f)
            path.lineTo(x - size * 1.2f, y + size * .5f)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
    }

    /** The party on the map: a red needle in its direction, or a point in a place, where the map knows no direction. */
    private fun Pen.party(v: GamePanelFrame, x: Float, y: Float) {
        if (v[Field.AbyssPlace] != WORLD) {
            disc(x, y, 17f, INK)
            disc(x, y, 13f, CREAM)
            disc(x, y, 9f, RED)
            return
        }
        // Where the camera looks, as on the game's round map.
        val view = Math.toRadians(v[Field.View].toDouble())
        path.rewind()
        path.moveTo(x, y)
        for (side in listOf(-.45, -.15, .15, .45)) path.lineTo(x + (sin(view + side) * 96).toFloat(), y - (cos(view + side) * 96).toFloat())
        path.close()
        fill(SIGHT)
        canvas.drawPath(path, paint)
        val turned = Math.toRadians(v[Field.Facing].toDouble())
        val sine = sin(turned).toFloat()
        val cosine = cos(turned).toFloat()
        for ((size, color) in listOf(34f to INK, 27f to CREAM, 21f to RED)) {
            path.rewind()
            for ((i, point) in listOf(0f to -1.15f, .56f to .72f, 0f to .4f, -.56f to .72f).withIndex()) {
                val dx = (point.first * cosine - point.second * sine) * size
                val dy = (point.first * sine + point.second * cosine) * size
                if (i == 0) path.moveTo(x + dx, y + dy) else path.lineTo(x + dx, y + dy)
            }
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
    }

    // ---- The synopsis ----

    /** The newest title of the synopsis, and as much of its page as there is room for. A tap opens the page. */
    private fun Pen.synopsis(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        sheet(x, y, w, h, light = true)
        gold(x, y, 14f, h)
        val page = diary(v, pictures)
        val title = page?.first ?: return
        write(title, x + 30f, y + 23f, 24f, RED, room = w - 46f)
        val size = 20f
        val lines = lines(page.second, w - 46f) { wide(it, size) }
        val rows = ((h - 38f) / LINE).toInt()
        // What there is to do now stands at the end.
        val last = (if (rows > 2) lines else lines.takeLastWhile { it.isNotEmpty() }).takeLast(max(1, rows))
        for ((i, line) in last.withIndex()) write(line, x + 30f, y + 53f + i * LINE, size, room = w - 46f)
        onTap(x, y, w, h, holds = false) {
            open = if (open == DIARY) 0 else DIARY
            leaf = 0
        }
    }

    private fun Pen.pageOf(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        sheet(x, y, w, h, light = true)
        gold(x, y, w, 14f)
        val page = diary(v, pictures) ?: return
        write(page.first, x + 30f, y + 48f, 30f, RED, room = w - 140f)
        val lines = lines(page.second, w - 60f) { wide(it, TEXT) }
        // A page of the game's can be longer than this one. Then the next tap has the rest, and the last one closes it.
        val rows = max(1, ((h - 96f) / TEXT_LINE).toInt())
        val leaves = (lines.size + rows - 1) / rows
        val shown = min(leaf, leaves - 1)
        if (leaves > 1) write("${shown + 1}/$leaves", x + w - 24f, y + 48f, 24f, DIM, RIGHT)
        for ((i, line) in lines.drop(shown * rows).take(rows).withIndex()) write(line, x + 30f, y + 96f + i * TEXT_LINE, TEXT, room = w - 60f)
        onTap(x, y, w, h, holds = false) {
            leaf = shown + 1
            if (leaf >= leaves) open = 0
        }
    }

    // ---- Cooking and items ----

    /** The recipe that the menu of the kitchen has chosen, and which of its ingredients there are. */
    private fun Pen.cooking(cook: Int, x: Float, y: Float, w: Float, h: Float) {
        sheet(x, y, w, h, light = true)
        gold(x, y, 8f, h)
        val recipe = entry(pictures, "recipes", (cook and 0xff) - 1) ?: return
        val sated = cook and SATED != 0
        val by = NAMES.getOrElse(cook ushr 8 and 7) { "" }
        write(recipe.name, x + 24f, y + 26f, 24f, if (sated) DIM else INK, room = w * .56f)
        write(by, x + w - 14f, y + 26f, 21f, DIM, RIGHT, w * .3f)
        val needs = recipe.numbers.filter { it > 0 }
        val room = (w - 34f) / max(1, needs.size)
        for ((i, item) in needs.withIndex()) {
            val there = cook ushr 16 + i and 1 != 0
            val name = (if (item >= KIND) entry(pictures, "kinds", item - KIND) else entry(pictures, "items", item))?.name ?: ""
            val at = x + 24f + i * room
            write(name, at, y + 64f, 21f, if (there) GREEN else RED, room = room - 12f)
        }
    }

    /** All that the bag has for a fight, over the map, and at its foot the kitchen. */
    private fun Pen.bag(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        sheet(x, y, w, h, light = true)
        gold(x, y, w, 14f)
        items(v, x + 20f, y + 26f, w - 40f, h - COOK_HEIGHT - 40f, 12)
        if (v.word(COOK) != 0) cooking(v.word(COOK), x, y + h - COOK_HEIGHT, w, COOK_HEIGHT)
        onTap(x, y, w, h, holds = false) { open = 0 }
    }

    /** The items that there are, in two columns of at least [least] lines. */
    private fun Pen.items(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float, least: Int) {
        // Until their names are there the numbers would say nothing.
        val names = table(pictures, "items")
        val there = items(v).filter { it.second > 0 && it.first < names.size }
        val rows = max(least, (there.size + 1) / 2)
        val wide = w / 2
        val each = h / rows
        for ((i, item) in there.withIndex()) {
            val at = x + i / rows * wide
            val middle = y + (i % rows + .5f) * each
            val count = write("${item.second}", at + wide - 14f, middle, 24f, align = RIGHT)
            write(names[item.first].name, at + 6f, middle, 22f, room = wide - count - 34f)
            line(at + 4f, middle + each / 2, at + wide - 12f, middle + each / 2, RULE, 2f)
        }
    }

    // ---- A fight ----

    private fun Pen.fight(v: GamePanelFrame) {
        val from = top + EDGE
        val until = bottom - EDGE
        val party = members(v)
        val foe = v.text(FOE_NAME, 9)
        val low = if (foe.isEmpty()) until else until - FOE_HEIGHT - GAP
        val each = min((low - from + GAP) / max(1, party.size), 236f)
        for ((i, member) in party.withIndex()) card(member, EDGE, from + i * each, CARDS, each - GAP, v[Field.Selected] == i)
        if (foe.isNotEmpty()) foe(v, foe, EDGE, until - FOE_HEIGHT, CARDS, FOE_HEIGHT)

        val x = EDGE + CARDS + GAP
        val w = WIDTH - EDGE - x
        val artes = grow(400f, 470f)
        artes(v, x, from, w, artes)
        sheet(x, from + artes + GAP, w, until - from - artes - GAP, light = true)
        gold(x, from + artes + GAP, w, 10f)
        items(v, x + 14f, from + artes + GAP + 16f, w - 20f, until - from - artes - GAP - 24f, 8)
    }

    private fun Pen.card(member: Member, x: Float, y: Float, w: Float, h: Float, played: Boolean) {
        sheet(x, y, w, h, light = played)
        gold(x, y, if (played) 16f else 8f, h)
        val wide = min((h - 16f) * FACE_WIDTH / FACE_HEIGHT, 186f)
        face(member, x + 22f, y + 8f, wide)
        val from = x + 34f + wide
        val until = x + w - 16f
        write(NAMES.getOrElse(member.who) { "" }, from, y + h * .15f, 27f)
        for (i in 0..1) {
            val middle = y + h * (.39f + i * .28f)
            val now = if (i == 0) member.health else member.tech
            val most = if (i == 0) member.healthCap else member.techCap
            caption(if (i == 0) "HP" else "TP", from, middle, 27f)
            val cap = write("/$most", until, middle + 3f, 24f, DIM, RIGHT)
            write("$now", until - cap - 4f, middle, 32f, if (i == 0 && now * 4 < most) RED else INK, RIGHT)
            gauge(from, middle + h * .1f, until - from, 12f, now, most, if (i == 0) HEALTH else TECH)
        }
        val limit = caption("OL", from, y + h * .91f, 24f)
        gauge(from + limit + 10f, y + h * .88f, until - from - limit - 10f, 11f, member.limit, 100, if (member.limit >= 100) GLOW else LIMIT)
    }

    private fun Pen.foe(v: GamePanelFrame, name: String, x: Float, y: Float, w: Float, h: Float) {
        sheet(x, y, w, h)
        box(x, y, 16f, h, RED, 0f)
        val most = v.word(FOE_VALUES + 1)
        val left = v.word(FOE_VALUES)
        val until = x + w - 16f
        var room = w - 52f
        if (most > 0) {
            val cap = write("/$most", until, y + 33f, 24f, DIM, RIGHT)
            room -= cap + write("$left", until - cap - 4f, y + 31f, 27f, align = RIGHT) + 20f
            gauge(x + 32f, y + 56f, until - x - 32f, 12f, left, most, HEALTH)
        }
        write(name, x + 32f, y + 31f, 26f, room = room)
        var at = x + 32f
        for ((wanted, color) in listOf(1 to RED, 2 to DIM)) {
            val known = (0 until 6).filter { v.word(FOE_VALUES + 2) ushr it * 2 and 3 == wanted }
            if (known.isEmpty()) continue
            // An arrow up for what hurts it, down for what does not.
            path.rewind()
            val turn = if (wanted == 1) 1f else -1f
            path.moveTo(at + 14f, y + 96f - 14f * turn)
            path.lineTo(at + 28f, y + 96f + 10f * turn)
            path.lineTo(at, y + 96f + 10f * turn)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
            at += 38f
            for (element in known) at += element(element + 1, at, y + 96f, 44f) + 6f
            at += 22f
        }
    }

    /** The sign of an element, from 1 for earth to 6 for dark. Returns the width. */
    private fun Pen.element(number: Int, x: Float, y: Float, size: Float): Float {
        if (!picture("element$number", x, y - size / 2, size, size)) disc(x + size / 2, y, size * .4f, ELEMENTS.getOrElse(number - 1) { DIM })
        return size
    }

    /** The artes on the buttons: what each costs, and once the player has seen it, what it becomes in which field of fonons. */
    private fun Pen.artes(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        sheet(x, y, w, h)
        gold(x, y, w, 10f)
        // The ones on the right stick only as far as there are any.
        val shown = (0 until 8).filter { it < 4 || v.word(REST + it) != 0 }
        val each = (h - 22f) / shown.size
        val tight = each < 80f
        val self = members(v).getOrNull(v[Field.Selected])
        for ((row, i) in shown.withIndex()) {
            val middle = y + 16f + (row + .5f) * each
            val size = min(each, 60f)
            picture((if (i < 4) "way" else "stick") + i % 4, x + 12f, middle - size / 2, size, size)
            if (row > 0) line(x + 12f, middle - each / 2, x + w - 12f, middle - each / 2, RULE, 2f)
            val packed = v.word(REST + i)
            val arte = entry(pictures, "artes", packed and 0x3ff)
            if (packed == 0 || arte == null) continue
            val cost = packed ushr 20 and 0xff
            val who = packed ushr 28 and 7
            val payable = self == null || i >= 4 || self.tech >= cost
            val tp = write("$cost", x + w - 14f, middle, 25f, if (payable) INK else RED, RIGHT)
            caption("TP", x + w - 60f, middle, 24f, RIGHT)
            val until = x + w - 100f - max(0f, tp - 46f)
            val changed = entry(pictures, "artes", packed ushr 10 and 0x3ff)?.takeIf { packed ushr 10 and 0x3ff != 0 }
            val start = x + 24f + size
            val color = if (payable) INK else DIM
            if (tight || changed == null) {
                val half = if (changed == null) until - start else (until - start) * .5f
                val name = if (i >= 4) "${NAMES.getOrElse(who) { "" }}: ${arte.name}" else arte.name
                write(name, start, middle, 24f, color, room = half - 8f)
                if (changed != null) {
                    val sign = element(arte.numbers[2], start + half, middle, min(34f, each))
                    write(changed.name, start + half + sign + 6f, middle, 21f, GREEN, room = until - start - half - sign - 8f)
                }
            } else {
                write(arte.name, start, middle - each * .2f, 26f, color, room = until - start)
                val sign = element(arte.numbers[2], start, middle + each * .23f, 34f)
                write(changed.name, start + sign + 8f, middle + each * .23f, 22f, GREEN, room = until - start - sign - 8f)
            }
        }
    }

    companion object {
        /** The text in lines that are no wider than [room], by [measure]. An empty line stays one. */
        internal fun lines(text: String, room: Float, measure: (String) -> Float): List<String> = buildList {
            for (paragraph in text.trim().split('\n')) {
                var line = ""
                for (word in paragraph.trim().split(' ')) {
                    val longer = if (line.isEmpty()) word else "$line $word"
                    if (line.isNotEmpty() && measure(longer) > room) {
                        add(line)
                        line = word
                    } else {
                        line = longer
                    }
                }
                add(line)
            }
        }

        private const val WIDTH = 1280f
        private const val EDGE = 12f
        private const val GAP = 10f
        private const val HEAD = 106f
        private const val COOK_HEIGHT = 84f
        private const val LINE = 29f
        private const val TEXT = 23.5f
        private const val TEXT_LINE = 35f
        private const val FOE_HEIGHT = 126f
        private const val CARDS = 560f

        // AbyssPlace
        private const val WORLD = 1
        private const val FIGHT = 3

        // What a tap opens.
        private const val DIARY = 1
        private const val BAG_OPEN = 2

        // Where the values are in Points.
        private const val PARTY = 7
        private const val BAG = 28
        private const val ITEMS = 24
        private const val FIRST_ITEMS = 20
        private const val SECOND_ITEM = 40
        private const val REST = 34
        private const val MARKS = 46
        private const val COOK = 48
        private const val SATED = 1 shl 12
        private const val KIND = 0x800
        private const val FOE_NAME = 42
        private const val FOE_VALUES = 51

        private const val NUMBERS = 4
        private const val ENTRY = 14
        private const val SHIP = 49
        private const val TOWNS = 19
        private const val CAVES = 22

        /** The map in its own pixels, and how many of them the near view shows. */
        private const val MAP = 512f
        private const val NEAR = 200f

        private const val FACE_WIDTH = 104
        private const val FACE_HEIGHT = 80

        private const val WOOD = 0xff704626.toInt()
        private const val PAPER = 0xffdccb9a.toInt()
        private const val CREAM = 0xffece5c6.toInt()
        private const val INK = 0xff563b29.toInt()
        private const val DIM = 0xff8c7656.toInt()
        private const val RULE = 0x60967b48
        private const val SHADE = 0x50301808
        private const val VEIL = 0xc83c2814.toInt()
        private const val GOLD = 0xff96700a.toInt()
        private const val YELLOW = 0xfff0d070.toInt()
        private const val TROUGH = 0xffb39a5c.toInt()
        private const val LIGHT = 0x50ffffff
        private const val SEA = 0xff5c8462.toInt()
        private const val RED = 0xffa82c1c.toInt()
        private const val SIGHT = 0x78d02818
        private const val GREEN = 0xff2f6b32.toInt()
        private const val HEALTH = 0xffb5402f.toInt()
        private const val TECH = 0xff6350a8.toInt()
        private const val LIMIT = 0xff43883c.toInt()
        private const val GLOW = 0xffe0a020.toInt()
        private const val TOWN = 0xffd8372a.toInt()
        private const val CAVE = 0xff3f62c8.toInt()
        private const val SEARCH = 0xff3fa03a.toInt()
        private val ELEMENTS = intArrayOf(0xff9a6a30.toInt(), 0xff3a9ab0.toInt(), 0xffc84a30.toInt(), 0xff4a9a4a.toInt(), 0xffd8c870.toInt(), 0xff6a3a80.toInt())

        /** By the numbers of the reader: 8 is Luke with short hair. */
        private val NAMES = listOf("", "Luke", "Tear", "Jade", "Anise", "Guy", "Natalia", "Asch", "Luke")
        private val STATES = listOf("Seal", "Weak", "Virus", "Paralysis", "Poison", "Stone", "Burden", "Attack", "Defence", "Fonic", "Fonic", "Quick")
        private const val STATE_SIDE = 22

        /** The menu's letters: all of ASCII from the space on. */
        private val LETTERS = Sheet(
            "letters", String(CharArray(96) { (' ' + it) }), 16, 24, 32, shaped = true, gap = 1, space = 8,
        )
        private const val CAPITAL = 19f
        private const val PLAIN = 1.38f // how large a letter of Android's is for each unit of its capitals' height
        private const val MIDDLE = 13.5f

        private val SHEETS = setOf("words", "directions", "stick", "states")

        private val CUTS: Map<String, Cut> = buildMap {
            for (who in 1..8) for (name in listOf("face", "fallen")) put("$name$who", Cut("$name$who", 0, 0, FACE_WIDTH, FACE_HEIGHT))
            put("wordHP", Cut("words", 2, 3, 21, 16))
            put("wordTP", Cut("words", 26, 3, 45, 16))
            put("wordLV", Cut("words", 50, 3, 68, 16))
            put("wordOL", Cut("words", 0, 19, 20, 32))
            put("wordNEXT", Cut("words", 0, 35, 40, 48))
            put("wordTime", Cut("words", 0, 51, 38, 64))
            put("wordGald", Cut("words", 0, 67, 32, 80))
            for (i in STATES.indices) put("state$i", Cut("states", i * STATE_SIDE, 0, (i + 1) * STATE_SIDE, STATE_SIDE))
            // The game has each element's sign in the colours of all of them, and shows it in its own.
            for ((element, at) in listOf(3 to (0 to 0), 2 to (0 to 1), 4 to (0 to 2), 1 to (0 to 3), 5 to (1 to 0), 6 to (0 to 4))) {
                put("element$element", Cut("element$element", at.first * 24, at.second * 24, at.first * 24 + 24, at.second * 24 + 24))
            }
            for ((i, at) in listOf(0 to 0, 2 to 0, 0 to 1, 1 to 0).withIndex()) {
                put("way$i", Cut("directions", at.first * 32, at.second * 32, at.first * 32 + 32, at.second * 32 + 32))
            }
            for ((i, at) in listOf(1 to 0, 2 to 0, 0 to 1, 1 to 1).withIndex()) {
                put("stick$i", Cut("stick", at.first * 32, at.second * 32, at.first * 32 + 32, at.second * 32 + 32))
            }
        }
    }
}
