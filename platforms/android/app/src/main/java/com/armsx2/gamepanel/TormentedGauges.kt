// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import kotlin.math.max
import kotlin.math.min

/**
 * Fatal Frame III: The Tormented: the game's own map with the rooms that one knows, their doors and the lanterns to save at, who is
 * played, her health, the camera with its lenses and the film in it, the other films, the medicine, and the things that she carries. The
 * game shows most of this only in its menus. A tap on the map brings it near, one on a floor's name shows that floor, and one on the
 * things shows them with their names. The pictures and the letters are the game's.
 */
internal class TormentedGauges : GameGauges() {
    /** A part of one of the game's pictures. */
    private class Cut(val from: String, val x: Int, val y: Int, val w: Int, val h: Int)

    /** A part of a room on the map, and a sign there. The emulator's side says what the numbers are. */
    private class Piece(n: FloatArray, at: Int) {
        val floor = n[at].toInt()
        val room = n[at + 1].toInt()
        val left = n[at + 2].toInt()
        val top = n[at + 3].toInt()
        val w = n[at + 4]
        val h = n[at + 5]
        val x = n[at + 6]
        val y = n[at + 7]
    }

    private class Sign(n: FloatArray, at: Int) {
        val floor = n[at].toInt()
        val kind = n[at + 1].toInt()
        val number = n[at + 2].toInt()
        val x = n[at + 3]
        val y = n[at + 4]
        val w = n[at + 5]
        val h = n[at + 6]
        val turned = n[at + 7]
        val rooms = IntArray(SIGN_ROOMS) { n[at + 8 + it].toInt() }
    }

    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override val bar = BarColours(GROUND, PALE, GILT)

    /** The cone in front of the player and the candle's flames are light on black, which the game adds to the picture. Here the light says how solid they are. */
    override fun recolour(name: String, pixels: IntArray) {
        when (name) {
            "signs" -> light(pixels, SIGNS_WIDTH, CONE)
            "status" -> for ((_, fire) in CANDLES) light(pixels, STATUS_WIDTH, fire)
        }
    }

    private fun light(pixels: IntArray, width: Int, part: Cut) {
        for (y in part.y until part.y + part.h) for (x in part.x until part.x + part.w) {
            val p = pixels.getOrNull(y * width + x) ?: return
            val light = max(p ushr 16 and 0xff, max(p ushr 8 and 0xff, p and 0xff))
            val full = (0..16 step 8).fold(0) { c, bit -> c or (((p ushr bit and 0xff) * 255 / max(light, 1)) shl bit) }
            pixels[y * width + x] = min(light * 2, 255) shl 24 or full
        }
    }

    // ---- What the page keeps ----

    private var near = false
    private var list = false
    private var page = 0

    /** The floor that was chosen with a tap, or -1 for the one that the player is on, which it is again once that changes. */
    private var chosen = -1
    private var floor = -1

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        if (v[Field.Storey] != floor) {
            floor = v[Field.Storey]
            chosen = -1
        }
        return false
    }

    override fun reset() {
        near = false
        list = false
        page = 0
        chosen = -1
        floor = -1
    }

    /** The game shows health now and then, and the film and the lenses in the finder. Its menu has them too, and keeps them. */
    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Ammunition, Item.Weapon)

    private var piecesFrom: FloatArray? = null
    private var pieces = emptyList<Piece>()
    private var signsFrom: FloatArray? = null
    private var signs = emptyList<Sign>()
    private var namesFrom: FloatArray? = null
    private var names = emptyList<String>()

    private fun read(pictures: Pictures) {
        val p = pictures.numbers("rooms")
        if (p !== piecesFrom) {
            piecesFrom = p
            pieces = List((p?.size ?: 0) / PIECE) { Piece(p!!, it * PIECE) }
        }
        val s = pictures.numbers("marks")
        if (s !== signsFrom) {
            signsFrom = s
            signs = List((s?.size ?: 0) / SIGN) { Sign(s!!, it * SIGN) }
        }
        val n = pictures.numbers("names")
        if (n !== namesFrom) {
            namesFrom = n
            names = List((n?.size ?: 0) / NAME) { text(n!!, it * NAME) }
        }
    }

    /** Three letters to a number, each by its place in the picture of the letters. */
    private fun text(from: FloatArray, at: Int): String = buildString {
        for (i in at until at + NAME) for (bit in intArrayOf(0, 8, 16)) append(LETTERS.getOrElse(from[i].toInt() ushr bit and 0xff) { ' ' })
    }.trim()

    private fun bits(v: GamePanelFrame, at: Int, number: Int, size: Int): Int =
        v.values[Field.Points.ordinal + at + number / (32 / size)] ushr number % (32 / size) * size and (1 shl size) - 1

    private fun isKnown(v: GamePanelFrame, room: Int) = room in 0 until ROOMS && bits(v, ROOMS_AT, room, 2) != 0
    private fun count(v: GamePanelFrame, thing: Int) = bits(v, THINGS_AT, thing, 8)

    // ---- Small helpers ----

    private fun Pen.cut(c: Cut, x: Float, y: Float, w: Float, h: Float, color: Int = 0) =
        pictures.part(canvas, c.from, c.x, c.y, c.x + c.w, c.y + c.h, x, y, w, h, color)

    private fun Pen.thing(number: Int, x: Float, y: Float, size: Float) =
        pictures.cell(canvas, "things", number, THING_COLUMNS, THING, THING, x, y, size, size)

    /** Words in the game's letters, [size] high from their upper edge [y], and narrower where they would be wider than [most]. Returns how wide they are. */
    private fun Pen.say(s: String, x: Float, y: Float, size: Float, color: Int = PALE, align: android.graphics.Paint.Align = LEFT, most: Float = 2000f): Float {
        val natural = pictures.width(SHEET, s) * size / SHEET.width
        if (natural <= 0 || s.any { it != ' ' && it !in LETTERS }) {
            label(s, x, y + size * .8f, size * .8f, color, align, width = most)
            return min(s.length * size * .42f, most)
        }
        val k = min(1f, most / natural)
        val w = natural * k
        val start = if (align == RIGHT) x - w else if (align == CENTER) x - w / 2 else x
        pictures.text(canvas, SHEET, s, start, y + size * (1 - k) / 2, size * k, size * k, color)
        return w
    }

    /** One of the words of the game's menu, or the same in letters. */
    private fun Pen.word(c: Cut, s: String, x: Float, y: Float, h: Float) {
        if (!cut(c, x, y, h * c.w / c.h, h)) say(s, x, y, h, PALE)
    }

    /** The golden line of the game's menu. */
    private fun Pen.rule(x: Float, y: Float, w: Float) {
        box(x, y - 1f, w, 2f, RULE, 0f)
    }

    // ---- The page ----

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        // The wall behind the game's menus, as high as the page and as wide as that makes it.
        val k = (bottom - top) / WALL.h
        val w = min(WALL.w, ((right - left) / k).toInt())
        pictures.part(canvas, WALL.from, WALL.x, WALL.y, WALL.x + w, WALL.y + WALL.h, left, top, w * k, WALL.h * k)
        box(left, top, right - left, bottom - top, VEIL, 0f)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        read(pictures)
        val upper = top + 10f
        val lower = bottom - 10f
        val h = lower - upper
        val mapped = v[Field.Storey] >= 0 && pieces.any { isKnown(v, it.room) }
        // At the beginning she has no map yet, no film, and hardly anything with her.
        if (!mapped && (0 until FIRST_KEPT).none { count(v, it) > 0 } && owned(v).size < 4) {
            rule(LEFT_EDGE, upper - 4f, RIGHT_EDGE - LEFT_EDGE)
            place(v, LEFT_EDGE, upper, RIGHT_EDGE - LEFT_EDGE)
            val few = 340f
            who(v, 150f, upper + PLACE + 20f, 980f, h - PLACE - few - 40f)
            rule(LEFT_EDGE, lower - few, RIGHT_EDGE - LEFT_EDGE)
            things(v, 150f, lower - few + 12f, 980f, few - 24f, false)
            rule(LEFT_EDGE, lower, RIGHT_EDGE - LEFT_EDGE)
            return
        }
        place(v, LEFT_EDGE, upper, SPLIT - LEFT_EDGE)
        if (mapped && !list) map(v, LEFT_EDGE, upper + PLACE, SPLIT - LEFT_EDGE, h - PLACE) else things(v, LEFT_EDGE, upper + PLACE, SPLIT - LEFT_EDGE, h - PLACE, mapped)
        val spare = h - 876f
        who(v, COLUMN, upper, RIGHT_EDGE - COLUMN, 262f + spare * .2f)
        films(v, COLUMN, upper + 278f + spare * .25f, RIGHT_EDGE - COLUMN, 244f + spare * .2f)
        help(v, COLUMN, upper + 538f + spare * .5f, RIGHT_EDGE - COLUMN, 134f + spare * .1f)
        val at = upper + 688f + spare * .65f
        carried(v, COLUMN, at, RIGHT_EDGE - COLUMN, lower - at, mapped)
    }

    /** The name of the place, as the map of the game has it. */
    private fun Pen.place(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        val room = if (v[Field.Room] >= 0) names.getOrNull(PLACES + v[Field.Room]).orEmpty() else ""
        val used = say(names.getOrNull(v[Field.Area]).orEmpty(), x + 8f, y, 50f, PALE, most = w * .6f)
        say(room, x + used + 30f, y, 50f, GILT, most = w - used - 40f)
        rule(x, y + PLACE - 8f, w)
    }

    /** Her picture with the name, health as in the menu, the lenses that are in the camera, and the candle or the flash. */
    private fun Pen.who(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val who = v[Field.Pilot].coerceIn(FACES.indices)
        val face = FACES[who]
        val wide = h * face.w / face.h
        if (!cut(face, x - 6f, y, wide, h)) box(x, y, wide - 12f, h, SHADE)
        val from = x + wide + 6f
        val room = x + w - from
        say(NAMES[who], from, y - 2f, 56f, PALE)

        val most = v[Field.Capacity].coerceAtLeast(1)
        val part = v[Field.Health].coerceIn(0, most).toFloat() / most
        val top = y + 66f
        val high = 32f
        // A fifth is little for the game too.
        bar(HP, from, top, room, high, part, TEAL, if (part <= .2f) LOW else 0)
        val stone = v[Field.TormentedStone]
        if (stone >= 0) bar(STONE, from, top + high + 10f, room, 20f, stone / 1000f, BROWN)

        val candle = v[Field.TormentedCandle].coerceIn(0, CANDLES.size)
        val space = if (candle > 0) room - 64f else room
        val size = min(84f, space / 3)
        val row = y + h - size - 2f
        val lenses = v[Field.TormentedLenses]
        val slots = lenses ushr 12
        for (i in 0 until slots) {
            val lens = lenses ushr i * 4 and 0xf
            if (!cut(LENSES.getOrElse(lens) { BLANK }, from + i * size, row, size - 6f, size - 6f)) {
                disc(from + (i + .5f) * size, row + size / 2, size * .42f, SHADE)
                if (lens < LENSES.size) say(LENS_NAMES[lens], from + (i + .5f) * size, row + size * .25f, 40f, GILT, CENTER)
            }
        }
        // What a lens takes, in orbs that fill one after the other.
        val orbs = v[Field.TormentedOrbs]
        val orb = min(38f, space / max(orbs, 1))
        for (i in 0 until orbs) {
            val filled = ((v[Field.TormentedSpirit] - i * 100) / 100f).coerceIn(0f, 1f)
            val at = from + i * orb
            val upper = row - orb - 2f
            if (!cut(ORB_EMPTY, at, upper, orb - 4f, orb - 4f)) disc(at + orb / 2 - 2f, upper + orb / 2 - 2f, orb / 2 - 3f, SHADE)
            val part = (ORB.h * filled).toInt()
            if (part > 0 && !cut(Cut(ORB.from, ORB.x, ORB.y + ORB.h - part, ORB.w, part), at, upper + (orb - 4f) * (ORB.h - part) / ORB.h, orb - 4f, (orb - 4f) * part / ORB.h))
                disc(at + orb / 2 - 2f, upper + orb / 2 - 2f, (orb / 2 - 3f) * filled, OPEN)
        }
        val flash = v[Field.TormentedFlash]
        if (flash >= 0) {
            val beside = if (cut(FLASH, from + 4f, top + high + 5f, 16f, 36f)) 28f else 0f
            say(if (beside > 0) "$flash" else "Flash $flash", from + beside, top + high + 4f, 40f, PALE, most = space - beside)
        }
        if (candle > 0) candle(candle, x + w - 30f, y + h - 4f)
    }

    /** One of the bars of the game's menu, whose pictures are as wide as the full ones. */
    private fun Pen.bar(c: Cut, x: Float, y: Float, w: Float, h: Float, part: Float, plain: Int, color: Int = 0) {
        box(x - 3f, y - 3f, w + 6f, h + 6f, RULE, 4f)
        box(x, y, w, h, BLACK, 0f)
        if (part <= 0) return
        if (!pictures.part(canvas, c.from, c.x, c.y, c.x + max(1, (c.w * part).toInt()), c.y + c.h, x, y, w * part, h, color)) box(x, y, w * part, h, if (color == 0) plain else color, 0f)
    }

    /** What is left of the candle that keeps the miasma away, as the game's menu shows it. */
    private fun Pen.candle(left: Int, x: Float, low: Float) {
        val (stump, fire) = CANDLES[left - 1]
        val k = 2.1f
        if (!cut(stump, x - stump.w * k / 2, low - stump.h * k, stump.w * k, stump.h * k)) box(x - 14f, low - 24f * left, 28f, 24f * left, OPEN, 4f)
        cut(fire, x - fire.w * k / 2, low - (stump.h + fire.h - 4) * k, fire.w * k, fire.h * k)
    }

    private fun Pen.films(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        word(CAMERA, "Camera", x, y, 44f)
        val points = v[Field.Score]
        if (points >= 0) say("$points", x + w, y, 46f, GILT, RIGHT)
        rule(x, y + 50f, w)
        val held = v[Field.Held]
        val cell = w / FILMS
        val top = y + 60f
        val high = h - 64f
        val size = min(cell, high - 60f)
        for (i in 0 until FILMS) {
            val n = count(v, i)
            val at = x + i * cell
            if (i == held) {
                box(at + 1f, top, cell - 2f, high, GILT, 8f)
                box(at + 4f, top + 3f, cell - 8f, high - 6f, SHADE, 6f)
            }
            if (n == 0 && i != held) continue
            if (!thing(i, at + (cell - size) / 2, top, size)) say(FILM_NAMES[i], at + cell / 2, top + size * .3f, 40f, PALE, CENTER)
            say(FILM_NAMES[i], at + cell / 2, top + size - 10f, 40f, DIM, CENTER)
            say("$n", at + cell / 2, top + size + 22f, 48f, if (n == 0) LOW else PALE, CENTER)
        }
    }

    private fun Pen.help(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        rule(x, y - 6f, w)
        val cell = w / 3
        for (i in 0 until 3) {
            val n = count(v, FILMS + i)
            val at = x + i * cell
            val size = min(h, cell * .7f)
            if (n > 0 && !thing(FILMS + i, at, y + (h - size) / 2, size)) disc(at + size / 2, y + h / 2, size * .3f, GILT)
            if (n > 0) say("$n", at + size + 2f, y + h / 2 - 23f, 46f, PALE, most = cell - size - 4f)
        }
    }

    /** The keys and all else that a door or a riddle needs, and then what she has all the time. */
    private fun owned(v: GamePanelFrame): List<Int> = ((FIRST_KEY until THINGS) + (FIRST_KEPT until FIRST_KEY)).filter { count(v, it) > 0 }

    /** The first of the things that she carries. A tap shows all of them with their names. */
    private fun Pen.carried(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float, mapped: Boolean) {
        rule(x, y - 6f, w)
        rule(x, y + h, w)
        val all = owned(v)
        if (mapped) onTap(x, y - 6f, w, h + 6f, holds = false) {
            list = !list
            page = 0
        }
        word(TOOLS, "Tools", x, y, 40f)
        if (all.isEmpty()) return
        val top = y + 44f
        val rows = max(1, ((h - 44f) / 104f).toInt())
        val size = min((h - 44f) / rows, w / 4)
        val columns = (w / size).toInt()
        val shown = if (all.size > rows * columns) rows * columns - 1 else all.size
        for (i in 0 until shown) thing(all[i], x + i % columns * size, top + i / columns * size, size)
        if (shown < all.size) say("… ${all.size - shown}", x + (columns - .5f) * size, top + (rows - .5f) * size - 24f, 48f, GILT, CENTER)
    }

    /** All things with their names, in two columns if there are many, and what does not fit after a tap. */
    private fun Pen.things(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float, mapped: Boolean) {
        val all = (FILMS until THINGS).filter { count(v, it) > 0 }
        val fit = (h / 50f).toInt()
        val pages = max(1, (all.size + 2 * fit - 1) / (2 * fit))
        page = page.coerceIn(0, pages - 1)
        if (mapped || pages > 1) onTap(x, y, w, h, holds = false) {
            page++
            if (page == pages) {
                page = 0
                list = false
            }
        }
        val shown = all.drop(page * 2 * fit).take(2 * fit)
        if (shown.isEmpty() || names.isEmpty()) return
        val columns = if (all.size > (h / 104f).toInt()) 2 else 1
        val rows = if (pages > 1) fit else (shown.size + columns - 1) / columns
        val step = min(h / rows, 104f)
        val cell = w / columns
        for ((i, it) in shown.withIndex()) {
            val at = x + i / rows * cell
            val top = y + i % rows * step
            thing(it, at, top, step)
            val n = count(v, it)
            say(names.getOrNull(PLACES + ROOMS + it).orEmpty() + if (n > 1) " ($n)" else "", at + step + 8f, top + step / 2 - 21f, 42f, PALE, most = cell - step - 16f)
        }
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        onTap(x, y, w, h, holds = false) { near = !near }
        val here = v[Field.Storey]
        val shown = if (chosen >= 0) chosen else here
        val floors = pieces.filter { isKnown(v, it.room) && it.floor < HOUSE == here < HOUSE }.map { it.floor }.plus(here).distinct().sorted()
        val tabs = if (floors.size > 1) TAB else 0f
        val room = w - tabs
        val parts = pieces.filter { it.floor == shown && isKnown(v, it.room) }
        val px = v[Field.East] / 10f
        val py = v[Field.North] / 10f

        canvas.save()
        canvas.clipRect(x, y, x + room, y + h)
        paper(x, y, room, h)
        if (parts.isNotEmpty()) {
            val left = parts.minOf { it.x }
            val top = parts.minOf { it.y }
            val right = parts.maxOf { it.x + it.w }
            val low = parts.maxOf { it.y + it.h }
            val whole = min((room - 40f) / (right - left), (h - 40f) / (low - top)).coerceAtMost(NEAR)
            val follow = near && shown == here
            val k = if (near) NEAR else whole
            val toX = x + room / 2 - (if (follow) px else (left + right) / 2) * k
            val toY = y + h / 2 - (if (follow) py else (top + low) / 2) * k
            for (it in parts) {
                val state = if (it.room == v[Field.Room]) HERE else if (bits(v, ROOMS_AT, it.room, 2) == 2) BEEN else KNOWN
                val cx = toX + it.x * k
                val cy = toY + it.y * k
                val to = it.left + it.w.toInt()
                val until = it.top + it.h.toInt()
                if (state == HERE) pictures.part(canvas, "floors", it.left, it.top, to, until, cx, cy, it.w * k, it.h * k, FLOOR)
                pictures.part(canvas, "walls", it.left, it.top, to, until, cx, cy, it.w * k, it.h * k, state)
                // A second time next to it, so that they are not too thin on the whole map.
                if (k < BROAD) pictures.part(canvas, "walls", it.left, it.top, to, until, cx + 1f, cy + 1f, it.w * k, it.h * k, state)
            }
            for (it in signs) if (it.floor == shown && it.rooms.any { room -> isKnown(v, room) }) sign(v, it, toX, toY, k)
            if (shown == here) player(toX + px * k, toY + py * k, v[Field.Facing].toFloat())
        }
        canvas.restore()

        val step = min(TAB_HEIGHT, h / max(floors.size, 1))
        if (floors.size > 1) for ((i, it) in floors.reversed().withIndex()) {
            val at = y + i * step
            if (it == shown) box(x + room + 6f, at + 4f, tabs - 6f, step - 8f, SHADE, 8f)
            say(FLOORS[it], x + room + tabs / 2, at + step / 2 - 25f, 50f, if (it == shown) PALE else DIM, CENTER)
            if (it == here) disc(x + room + tabs / 2, at + step - 18f, 6f, MARK)
            onTap(x + room, at, tabs, step, holds = false) { _ -> chosen = if (it == here) -1 else it }
        }
    }

    /** The paper that the game's map lies on, without its dark edge. Its picture is a quarter, with the light of the middle in the lower right corner. */
    private fun Pen.paper(x: Float, y: Float, w: Float, h: Float) {
        for (i in 0..3) {
            canvas.save()
            canvas.scale(if (i and 1 == 0) 1f else -1f, if (i and 2 == 0) 1f else -1f, x + w / 2, y + h / 2)
            cut(PAPER, x, y, w / 2 + .5f, h / 2 + .5f)
            canvas.restore()
        }
    }

    private fun Pen.sign(v: GamePanelFrame, it: Sign, toX: Float, toY: Float, k: Float) {
        val x = toX + it.x * k
        val y = toY + it.y * k
        canvas.save()
        canvas.rotate(it.turned, x, y)
        when (it.kind) {
            DOOR -> {
                val number = if (it.number >= 300) it.number - 220 else it.number
                val state = if (number in 0 until DOORS) bits(v, DOORS_AT, number, 2) else 0
                val color = when (state) { 1 -> OPEN; 2 -> CLOSED; else -> UNTRIED }
                box(x, y, it.w * k, it.h * k, BLACK, 2f)
                box(x + k * .4f, y + k * .4f, it.w * k - k * .8f, it.h * k - k * .8f, color, 1f)
            }
            SAVE_POINT -> {
                // Never too small to be seen.
                val size = max(it.h * k, 34f)
                val cx = x + it.w * k / 2
                val cy = y + it.h * k / 2
                if (!cut(LANTERN, cx - size / 2, cy - size / 2, size, size)) disc(cx, cy, size / 3, OPEN)
            }
            else -> if (!cut(EXIT, x, y, it.w * k, it.h * k)) line(x, y + it.h * k / 2, x + it.w * k, y + it.h * k / 2, DIM, 4f)
        }
        canvas.restore()
    }

    /** Where she stands, an arrow, and the light of the game's map before her. */
    private fun Pen.player(x: Float, y: Float, turn: Float) {
        canvas.save()
        canvas.rotate(turn + 180f, x, y)
        cut(CONE, x - 58f, y - 4f, 116f, 80f)
        path.rewind()
        path.moveTo(x, y + 20f)
        path.lineTo(x - 13f, y - 13f)
        path.lineTo(x, y - 6f)
        path.lineTo(x + 13f, y - 13f)
        path.close()
        fill(MARK)
        canvas.drawPath(path, paint)
        stroke(BLACK, 2f)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    companion object {
        private val LEFT = android.graphics.Paint.Align.LEFT
        private val RIGHT = android.graphics.Paint.Align.RIGHT
        private val CENTER = android.graphics.Paint.Align.CENTER

        // The numbers of GamePanels.h for this game.
        private const val ROOMS = 125
        private const val ROOMS_AT = 0
        private const val DOORS = 96
        private const val DOORS_AT = 8
        private const val THINGS = 69
        private const val THINGS_AT = 14
        private const val SIGN_ROOMS = 4
        private const val PIECE = 8
        private const val SIGN = 8 + SIGN_ROOMS
        private const val NAME = 10
        private const val PLACES = 19
        private const val THING = 96
        private const val THING_COLUMNS = 12
        private const val DOOR = 0
        private const val SAVE_POINT = 1

        /** The first five things are the films, then come the medicine, the water and the mirror. */
        private const val FILMS = 5
        private const val FIRST_KEPT = 8
        private const val FIRST_KEY = 18
        private val FILM_NAMES = listOf("07", "14", "61", "90", "00")

        private const val HOUSE = 5
        private val FLOORS = listOf("B2F", "B1F", "1F", "2F", "3F", "1F", "2F", "3F")
        private val NAMES = listOf("Rei", "Miku", "Kei")

        /** The order of the letters in their picture. The first set of digits is another shape, which no text here has. */
        private val LETTERS = " " + ('A'..'Z').joinToString("") + ('a'..'z').joinToString("") + ('\uE000'..'\uE009').joinToString("") +
            "0123456789\uE00A\uE00B\uE00C\uE00D(),?!/·:*~-'.“”&\uE00E\uE00F…%;®"
        private val SHEET = Sheet("letters", LETTERS, 21, 72, 72, shaped = true, gap = 5, space = 22)

        private val FACES = listOf(Cut("status", 1, 1, 83, 98), Cut("status", 86, 1, 83, 98), Cut("status", 171, 1, 83, 98))
        private val HP = Cut("status", 1, 118, 128, 12)
        private val FLASH = Cut("status", 131, 101, 9, 20)
        private val STONE = Cut("status", 1, 132, 128, 8)

        /** In the order of the game's numbers: Blast, Zero, Crush, Serial, Blow, Stop, Slow, Pierce and Pressure. */
        private val LENSES = listOf(
            Cut("status", 1, 215, 40, 40), Cut("status", 43, 173, 40, 40), Cut("status", 169, 173, 40, 40), Cut("status", 43, 215, 40, 40),
            Cut("status", 184, 101, 40, 40), Cut("status", 127, 173, 40, 40), Cut("status", 85, 173, 40, 40), Cut("status", 142, 101, 40, 40),
            Cut("status", 85, 215, 40, 40),
        )
        /** The candle and its flame, from the last that is left to all of it. */
        private val CANDLES = listOf(
            Cut("status", 233, 215, 22, 20) to Cut("status", 232, 238, 8, 17), Cut("status", 233, 149, 22, 26) to Cut("status", 242, 237, 13, 18),
            Cut("status", 233, 177, 22, 36) to Cut("status", 217, 209, 13, 21), Cut("status", 233, 101, 22, 46) to Cut("status", 213, 232, 17, 23),
        )
        private val LENS_NAMES = listOf("Bs", "Zr", "Cr", "Sr", "Bw", "St", "Sl", "Pi", "Pr")
        private val ORB = Cut("lenses", 147, 43, 18, 18)
        private val ORB_EMPTY = Cut("lenses", 127, 43, 17, 16)
        private val BLANK = Cut("status", 169, 215, 40, 40)
        private val PAPER = Cut("paper", 70, 40, 185, 126)
        private val WALL = Cut("wall", 1, 1, 508, 268)
        private val CAMERA = Cut("words", 18, 66, 88, 24)
        private val TOOLS = Cut("words", 28, 36, 64, 21)

        private const val SIGNS_WIDTH = 128
        private const val STATUS_WIDTH = 256
        private val CONE = Cut("signs", 40, 1, 49, 34)
        private val LANTERN = Cut("signs", 1, 1, 37, 35)
        private val EXIT = Cut("signs", 1, 38, 42, 23)

        private const val LEFT_EDGE = 12f
        private const val SPLIT = 796f
        private const val COLUMN = 816f
        private const val RIGHT_EDGE = 1268f
        private const val PLACE = 72f
        private const val TAB = 112f
        private const val TAB_HEIGHT = 112f

        /** Units to one of the map's dots, when it is near. */
        private const val NEAR = 5f
        private const val BROAD = 2.5f

        private const val GROUND = 0xff0b0e10.toInt()
        private const val VEIL = 0x70060a0c
        private const val PALE = 0xffd8d6c8.toInt()
        private const val DIM = 0xff8d918c.toInt()
        private const val GILT = 0xffc9a868.toInt()
        private const val RULE = 0xff5e5742.toInt()
        private const val SHADE = 0xff1b2426.toInt()
        private const val BLACK = 0xff060708.toInt()
        private const val BROWN = 0xff8a6238.toInt()
        private const val TEAL = 0xff2f86a4.toInt()
        private const val LOW = 0xffd05a4a.toInt()
        private const val MARK = 0xfff2c063.toInt()

        /** The doors' colours in the legend of the game's map. */
        private const val OPEN = 0xff6fa8dc.toInt()
        private const val CLOSED = 0xffb05a55.toInt()
        private const val UNTRIED = 0xff6b6f70.toInt()

        /** The walls of a room as on the game's map: where the player is, has been, and only knows of. The first has a floor too. */
        private const val HERE = 0xff162a8d.toInt()
        private const val BEEN = 0xff203f66.toInt()
        private const val KNOWN = 0xff505050.toInt()
        private const val FLOOR = 0x504ba69e
    }
}
