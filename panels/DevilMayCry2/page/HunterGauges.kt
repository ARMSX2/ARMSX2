// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.max
import kotlin.math.min

/**
 * Devil May Cry 2, for Dante and for Lucia: the game's own map with where one is and has been, vitality and devil trigger with the
 * amulet and its hearts, the sword and the gun with the others to choose from and how far they have got, and the things. The game shows
 * the map, the arms and the things only in its menus. A tap on the amulet's names shows all hearts one has, when they are many. The pictures and the
 * lettering are the game's.
 */
internal class HunterGauges : GameGauges() {
    /** A part of one of the game's pictures. */
    private class Cut(val from: String, val x: Int, val y: Int, val w: Int, val h: Int)

    /** A piece of the map. The emulator's side says what the numbers are. */
    private class Piece(n: FloatArray, at: Int) {
        val view = n[at].toInt()
        val part = n[at + 1].toInt()
        val cut = Cut("map${n[at + 2].toInt()}", n[at + 3].toInt(), n[at + 4].toInt(), n[at + 5].toInt(), n[at + 6].toInt())
        val x = n[at + 7]
        val y = n[at + 8]
    }

    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override val bar = BarColours(GROUND, SILVER, ROSE)

    // ---- What the page keeps ----

    private var hearts = false
    private var menu = false

    /** When the readings began, or -1 before that, and whether the game's pictures may still be loading. They come all together. */
    private var since = -1L
    private var waiting = true

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        if (since < 0) since = now
        val before = waiting
        waiting = now - since < WAIT_MS
        menu = v[Field.InMenu] != 0
        return waiting != before
    }

    override fun reset() {
        since = -1L
        waiting = true
        menu = false
        hearts = false
    }

    private fun empty(pictures: Pictures) = waiting && "gauges" !in pictures

    /** The game's menu shows vitality too, with the same drawing. */
    override fun draws(pictures: Pictures): Set<Item> =
        if (menu || empty(pictures)) emptySet() else setOf(Item.Health, Item.Magic, Item.Weapon, Item.Money, Item.Foe, Item.Clock, Item.Style)

    private var readFrom: FloatArray? = null
    private var pieces = emptyList<Piece>()
    private var title = -1

    private fun readMap(pictures: Pictures) {
        val numbers = pictures.numbers("pieces")
        if (numbers === readFrom) return
        readFrom = numbers
        title = numbers?.getOrNull(0)?.toInt() ?: -1
        pieces = List(((numbers?.size ?: 0) / PIECE - 1).coerceAtLeast(0)) { Piece(numbers!!, (it + 1) * PIECE) }
    }

    // ---- Small helpers ----

    private fun Pen.cut(c: Cut, x: Float, y: Float, w: Float, h: Float, color: Int = 0) =
        pictures.part(canvas, c.from, c.x, c.y, c.x + c.w, c.y + c.h, x, y, w, h, color)

    /** The same with the cut's own width at this height. Returns how wide, or 0 without the picture. */
    private fun Pen.high(c: Cut, x: Float, y: Float, h: Float, color: Int = 0): Float {
        val w = c.w * h / c.h
        return if (cut(c, x, y, w, h, color)) w else 0f
    }

    /** Red lettering in the figures of the game's display, [h] high, ending at [right] and no wider than [most]. Returns where it begins. */
    private fun Pen.number(text: String, right: Float, y: Float, h: Float, most: Float = 400f): Float {
        val high = min(h, most / width(text, 1f))
        val start = right - width(text, high)
        val top = y + (h - high) / 2
        var x = start
        for (c in text) {
            val step = width("$c", high)
            val digit = c - '0'
            val cell = if (digit in 0..9) Cut("gauges", 101 + digit % 5 * 20, 40 + digit / 5 * 30, 20, 30) else Cut("gauges", 199, 70, 11, 30)
            if (!cut(cell, x, top, cell.w * high / 30f, high)) label("$c", x + step / 2, top + high * .82f, high * .84f, SILVER, CENTER, bold = true)
            x += step
        }
        return start
    }

    /** How wide [number] writes a text of digits and colons. */
    private fun width(text: String, h: Float) = text.sumOf { if (it == ':') .36 else FIGURE.toDouble() }.toFloat() * h

    /** A line in the small letters of the game's gauges. */
    private fun Pen.letters(text: String, x: Float, y: Float, h: Float, color: Int = 0) {
        val step = h * .8f
        for ((i, c) in text.withIndex()) {
            if (c == ' ') continue
            val n = LETTERS.indexOf(c)
            if (n < 0 || !cut(Cut("words", 180 + n % 7 * 10, n / 7 * 10, 10, 10), x + i * step, y, h, h, color))
                label("$c", x + (i + .5f) * step, y + h * .84f, h * .9f, SILVER, CENTER, bold = true)
        }
    }

    // ---- The page ----

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        picture("ground", left - 60f, -140f, right - left + 120f, bottom + 200f)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        if (empty(pictures)) return
        readMap(pictures)
        val upper = at(176f)
        val here = THINGS.filter { v.values[POINTS + it.number] > 0 }
        val belt = if (here.isEmpty()) bottom - 6f else at(716f)
        gauge(v, 6f, at(2f), 1.52f * min(tall, 1.15f))
        orbs(v, at(14f))
        head(v, at(92f), upper - at(92f) - 10f)
        map(v, LEFT, upper, SPLIT - LEFT, belt - upper - 8f)
        signs(v, belt - 24f)
        arms(v, SPLIT + 16f, upper, RIGHT_EDGE - SPLIT - 16f, belt - upper - 8f)
        if (here.isNotEmpty()) things(here, v, belt, bottom - belt - 6f)
    }

    /** The amulet and the two bars, put together as the game does it. Only the bars are always as long as here. */
    private fun Pen.gauge(v: GamePanelFrame, x: Float, y: Float, k: Float) {
        // One dot of the game's picture is wider than it is high.
        val kx = k * DOT
        val from = x + 92 * kx
        val end = 706f
        val most = v[Field.Capacity].coerceAtLeast(1)
        val part = v[Field.Health].coerceIn(0, most).toFloat() / most
        val low = v[Field.Health] < 350
        val color = if (v[Field.Triggered] == 2) MAJIN else if (low) LOW else if (v[Field.Health] < 2500) HALF else LIFE
        val high = v[Field.MagicCap].coerceAtLeast(1)
        val magic = v[Field.Magic].coerceIn(0, high).toFloat() / high
        val second = v.values[HEART + 1].coerceIn(0, 3)
        // Without colour while it is not enough to change.
        val glow = if (v[Field.Magic] < ENOUGH) FEW else if (v[Field.Triggered] == 2) MAJIN_TRIGGER else TRIGGER[second]

        box(from, y + 23 * k, end - from, 10 * k, BLACK, 0f)
        bar(from, y + 23 * k, (end - from) * part, 10 * k, color)
        box(from, y + 46 * k, end - from, 8 * k, BLACK, 0f)
        if (v[Field.MagicCap] > 0) bar(from, y + 46 * k, (end - from) * magic, 8 * k, glow)
        if ("gauges" !in pictures) {
            stroke(STEEL, 3f)
            canvas.drawRect(from - 3f, y + 21 * k, end + 3f, y + 35 * k, paint)
            canvas.drawRect(from - 3f, y + 44 * k, end + 3f, y + 56 * k, paint)
            label("VITALITY", x, y + 33 * k, CAPTION, SILVER, bold = true, width = 88 * kx)
            label("TRIGGER", x, y + 56 * k, CAPTION, SILVER, bold = true, width = 88 * kx)
            return
        }
        // Each frame has a part before the bar, one that is drawn out, and one behind it that belongs to its last piece.
        cut(Cut("gauges", 160, 0, 32, 35), x + 60 * kx, y + 10 * k, 32 * kx, 35 * k)
        cut(Cut("gauges", 192, 0, 1, 35), from, y + 10 * k, end - 31 * kx - from, 35 * k)
        cut(Cut("gauges", 201, 0, 49, 35), end - 31 * kx, y + 10 * k, 49 * kx, 35 * k)
        cut(Cut("gauges", 130, 210, 65, 35), x + 66 * kx, y + 34 * k, 65 * kx, 35 * k)
        cut(Cut("gauges", 195, 210, 1, 35), x + 131 * kx, y + 34 * k, end - 37 * kx - x - 131 * kx, 35 * k)
        cut(Cut("gauges", 195, 210, 55, 35), end - 37 * kx, y + 34 * k, 55 * kx, 35 * k)
        // All of the amulet glows as long as the greater change lasts.
        if (v[Field.Triggered] == 2) cut(Cut("glow4", 0, 0, 65, 85), x + 20 * kx, y + 4 * k, 65 * kx, 85 * k)
        cut(Cut("gauges", 0, 0, 100, 100), x + kx, y + k, 100 * kx, 100 * k)
        val first = v.values[HEART]
        val third = v.values[HEART + 2]
        if (first in 1..3) cut(Cut("gauges", 120 - first * 40, 170, 40, 60), x + 38 * kx, y + 19 * k, 40 * kx, 60 * k)
        if (second > 0) cut(Cut("gauges", second * 24 - 24, 230, 23, 25), x + 39 * kx, y + 18 * k, 23 * kx, 25 * k)
        if (third in 1..3) cut(Cut("gauges", third * 30 - 30, 120, 30, 50), x + 25 * kx, y + 20 * k, 30 * kx, 50 * k)
        // And the heart alone during the other one.
        if (v[Field.Triggered] == 1) cut(Cut("glow$second", 0, 0, 40, 40), x + 32 * kx, y + 11 * k, 40 * kx, 40 * k)
    }

    private fun Pen.bar(x: Float, y: Float, w: Float, h: Float, color: Int) {
        if (w > 0 && !cut(Cut("gauges", 200, 40, 1, 10), x, y, w, h, color)) box(x, y, w, h, color, 3f)
    }

    private fun Pen.orbs(v: GamePanelFrame, y: Float) {
        val h = 62f * min(tall, 1.15f)
        val start = number("${v[Field.Money]}", RIGHT_EDGE, y, h, 400f)
        if (!cut(Cut("gauges", 146, 102, 21, 36), start - h * .84f, y - h * .1f, h * .7f, h * 1.2f)) disc(start - h * .5f, y + h * .5f, h * .3f, BLOOD)
    }

    /** The mission, or a great foe with a bar while there is one. */
    private fun Pen.head(v: GamePanelFrame, y: Float, h: Float) {
        val from = 716f
        val wide = RIGHT_EDGE - from
        if (v[Field.FoeCapacity] > 0) {
            val name = FOES.getOrNull(v[Field.Foe] - 1).orEmpty()
            val size = min(44f, wide / (max(name.length, 8) * .8f))
            letters(name, from, y, size)
            val part = v[Field.FoeHealth].coerceIn(0, v[Field.FoeCapacity]).toFloat() / v[Field.FoeCapacity]
            // The game's frame has one end, which it draws a second time turned over.
            val deep = min(h - size, 62f)
            val top = y + h - deep
            val end = 60f * deep / 40f * DOT
            val inner = 17f * deep / 40f * DOT
            box(from + inner, top + deep * .47f, wide - 2 * inner, deep * .29f, BLACK, 0f)
            // The game has a bar for each 5000, one behind the other. This one has all of them, in the colour of the first.
            val color = FOE[(max(v[Field.FoeHealth] - 1, 0) / 5000).coerceIn(FOE.indices)]
            bar(from + inner, top + deep * .47f, (wide - 2 * inner) * part, deep * .29f, color)
            cut(Cut("gauges", 158, 0, 1, 40), from + end, top, wide - 2 * end, deep)
            cut(Cut("gauges", 100, 0, 60, 40), from, top, end, deep)
            canvas.save()
            canvas.scale(-1f, 1f, from + wide / 2, top)
            cut(Cut("gauges", 100, 0, 60, 40), from, top, end, deep)
            canvas.restore()
            return
        }
        val map = v[Field.Scene] and 0xff
        if (map == NO_MAP) return
        val mission = (if (map > NO_MAP) map - NO_MAP else map + 1).toString()
        val size = min(h, 68f)
        val top = y + (h - size) / 2
        val figures = mission.length * size * .74f
        val right = RIGHT_EDGE - 4f
        if (high(Cut("mission", 1, 2, 176, 46), right - figures - size * 3.9f, top, size) == 0f) {
            label("MISSION $mission", right, top + size * .8f, 56f, SILVER, RIGHT, bold = true)
            return
        }
        for ((i, c) in mission.withIndex()) {
            val digit = c - '0'
            cut(Cut("mission", digit % 7 * 32, 101 + digit / 7 * 38, 30, 37), right - figures + i * size * .74f, top + size * .04f, size * .73f, size * .9f)
        }
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        // The game's screen is 512 by 448 dots, but as wide as four to three. Here it is as large as the place, with its middle.
        val view = v[Field.Room]
        val shown = pieces.filter { it.view == view }
        canvas.save()
        canvas.clipRect(x, y, x + w, y + h)
        val k = max(w / 512f / DOT, h / 448f)
        val behindX = x + (w - 512 * DOT * k) / 2
        val behindY = y + (h - 448 * k) / 2
        if (!picture("mapback", behindX, behindY, 512 * DOT * k, 448 * k)) box(x, y, w, h, FELT, 0f)
        if (shown.isNotEmpty()) {
            val left = shown.minOf { it.x } * DOT
            val right = shown.maxOf { it.x + it.cut.w } * DOT
            val top = shown.minOf { it.y }
            val low = shown.maxOf { it.y + it.cut.h }
            val size = min((w - 40f) / (right - left), (h - 40f) / (low - top)).coerceAtMost(2.4f)
            val toX = x + (w - (left + right) * size) / 2
            val toY = y + (h - (top + low) * size) / 2
            for (it in shown) {
                val state = v.values[AREA] ushr it.part * 2 and 3
                val color = if (state == 2) PART_HERE else if (state == 1) PART_SEEN else PART_NEW
                val left = toX + it.x * DOT * size
                val above = toY + it.y * size
                if (!cut(it.cut, left, above, it.cut.w * DOT * size, it.cut.h * size, color)) box(left, above, it.cut.w * DOT * size, it.cut.h * size, color, 12f)
            }
        }
        canvas.restore()
        // What the game writes over it, or that there is no map here.
        if (shown.isEmpty()) {
            if (!cut(Cut("maptitle", 0, 128, 256, 128), x + (w - 512f) / 2, y + (h - 220f) / 2, 512f, 220f)) label("NO DATA", x + w / 2, y + h / 2, 60f, FAINT, CENTER, bold = true)
        } else if (high(Cut("maptitle", 0, if (title == 1) 96 else 64, 128, 28), x + 10f, y + 8f, 46f) == 0f) {
            label(if (title == 1) "GROUND VIEW" else "OVERHEAD VIEW", x + 14f, y + 40f, 34f, SILVER, bold = true)
        }
    }

    /** What shows for a while only: the clock, and the word for the fighting. They end at [low]. */
    private fun Pen.signs(v: GamePanelFrame, low: Float) {
        val time = v[Field.TimeLeft]
        if (time >= 0) {
            val text = "%d:%02d:%02d".format(Locale.US, time / 6000, time / 100 % 60, time % 100)
            number(text, LEFT + 20f + width(text, 66f), low - 68f, 66f)
        }
        val word = STYLES.getOrNull(v[Field.Style] - 1) ?: return
        val cut = Cut("words", 0, word.second, word.third, 42)
        val k = 2.6f
        if (!cut(cut, SPLIT - 20f - cut.w * k, low - cut.h * k, cut.w * k, cut.h * k)) label(word.first, SPLIT - 30f, low - 20f, 76f, SILVER, RIGHT, bold = true)
    }

    // ---- The arms ----

    private class Arm(val name: String, val icon: Cut, val letters: Cut)

    private fun Pen.arms(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val person = v[Field.Scene] ushr 8 and 15
        val swords = SWORDS[(v[Field.Scene] ushr 12).coerceIn(SWORDS.indices)]
        val guns = GUNS[person.coerceIn(GUNS.indices)]
        val blade = h * .4f
        val gun = h * .4f
        arm(swords, v[Field.Held], v[Field.Weapons] ushr 4, v.values, LEVEL + 4, 5, x, y, w, blade)
        arm(guns, v[Field.Equipped], v[Field.Weapons], v.values, LEVEL, 3, x, y + blade, w, gun)
        // It goes to the next gun at any time, while a sword can only be chosen in the menu.
        if (v[Field.Weapons] and 15 and (v[Field.Weapons] and 15) - 1 != 0) padButton("l2", x + w - 90f, y + blade + gun - 70f, 50f)
        amulet(v, x, y + blade + gun, w, h - blade - gun)
    }

    /** The one in hand with its name and how far it has got, and below it the others. */
    private fun Pen.arm(all: List<Arm>, held: Int, owned: Int, values: IntArray, levels: Int, most: Int, x: Float, y: Float, w: Float, h: Float) {
        plate(x, y, w, h - 8f)
        val it = all.getOrNull(held) ?: return
        val size = h * .56f
        cut(it.icon, x + 12f, y + 10f, it.icon.w * size / it.icon.h * DOT, size)
        val beside = x + 24f + it.icon.w * size / it.icon.h * DOT
        val room = x + w - 10f - beside
        val high = min(40f, room * it.letters.h / it.letters.w)
        if (high(it.letters, beside, y + 14f, high) == 0f) label(it.name, x + 12f, y + 44f, 34f, SILVER, bold = true, width = w - 24f)
        // From 0. The last one has a word instead of a number.
        val level = values[levels + held.coerceIn(0, 3)] + 1
        if (level in 1..most) {
            // The pictures of the guns' names have this too.
            val low = y + 20f + high
            if (high(Cut("gunnames", 2, 81, 47, 17), beside, low, 31f) == 0f) label(if (level == most) "LEVEL MAX" else "LEVEL $level", beside, low + 28f, 34f, FAINT, bold = true, width = room)
            else if (level == most) high(Cut("gunnames", 50, 81, 39, 18), beside + 94f, low, 34f)
            else high(Cut("gunnames", level * 20 - 16, 101, 14, 18), beside + 98f, low, 34f)
        }
        val others = all.indices.filter { i -> i != held && owned ushr i and 1 != 0 }
        val small = h - size - 32f
        var at = x + 14f
        for ((n, i) in others.withIndex()) {
            val other = all[i]
            val wide = other.icon.w * small / other.icon.h * DOT
            if (cut(other.icon, at, y + size + 16f, wide, small)) cut(other.icon, at, y + size + 16f, wide, small, DIMMED)
            else label(other.name.substringBefore(' '), x + 14f + n % 2 * w / 2, y + size + 38f + n / 2 * 32f, CAPTION, FAINT, bold = true, width = w / 2 - 20f)
            at += max(wide, 60f) + 14f
        }
    }

    /** The torn red paper behind the game's menus. */
    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float) {
        if (!cut(Cut("guns", 1, 101, 234, 74), x, y, w, h)) box(x, y, w, h, FELT, 8f)
    }

    /** The hearts by their names, the ones in the amulet bright. When there are more than three, the others come after a tap. */
    private fun Pen.amulet(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        plate(x, y, w, h)
        onTap(x, y, w, h, holds = false) { hearts = !hearts }
        val chosen = (0..2).filter { v.values[HEART + it] in 1..3 }.map { it * 3 + v.values[HEART + it] - 1 }
        val all = (0..8).filter { v.values[POINTS + FIRST_HEART + it] > 0 || it in chosen }
        val few = all.size <= 3
        val shown = if (few || hearts) all else chosen
        if (shown.isEmpty()) return
        val columns = if (hearts && !few) 3 else 1
        val rows = max((shown.size + columns - 1) / columns, 2)
        val step = (h - 12f) / rows
        for ((i, heart) in shown.withIndex()) {
            val left = x + 14f + i % columns * (w - 20f) / columns
            val top = y + 6f + i / columns * step
            val high = min(step - 4f, 40f)
            val icon = HEART_ICONS[heart]
            val mine = heart in chosen
            val drawn = high(icon, left, top + (step - high) / 2, high)
            if (drawn > 0 && !mine) cut(icon, left, top + (step - high) / 2, drawn, high, DIMMED)
            if (columns > 1 && drawn > 0) continue
            val name = HEART_CUTS[heart]
            val size = min(38f, step - 4f)
            val wide = high(name, left + 50f, top + (step - size) / 2, size)
            if (wide > 0 && !mine) cut(name, left + 50f, top + (step - size) / 2, wide, size, DIMMED)
            if (wide == 0f) label(HEARTS[heart], left + if (columns > 1) 0f else 50f, top + step / 2 + 11f, CAPTION, SILVER, bold = true, width = (w - 80f) / columns)
        }
    }

    // ---- The things ----

    private fun Pen.things(here: List<Thing>, v: GamePanelFrame, y: Float, h: Float) {
        // Of the keys and the like there is only one each, so they have no number and less room, and a line of their own when there are many.
        val (keys, counted) = here.partition { it.number >= FIRST_KEY }
        val lines = if (here.size > MOST_THINGS && keys.isNotEmpty()) 2 else 1
        val high = h / lines
        val narrow = min(96f, (RIGHT_EDGE - LEFT) / max(keys.size, 1))
        val room = RIGHT_EDGE - LEFT - if (lines == 1) keys.size * narrow else 0f
        val step = min(176f, room / max(counted.size, 1))
        val size = min(min(high * .84f, 84f), step - 74f)
        var x = LEFT
        for (thing in counted) {
            val top = y + (high - size) / 2
            if (!cut(thing.icon, x, top, size, size) && step > 150f) label(thing.name, x, y + high * .96f, CAPTION, FAINT, bold = true, width = step - 6f)
            val count = v.values[POINTS + thing.number]
            if (thing.number == FRAGMENT) letters("$count/4", min(x + size, RIGHT_EDGE - "$count/4".length * 30f), y + (high - 36f) / 2, 36f)
            else number("$count", x + size + 6f + width("$count", 48f), y + (high - 48f) / 2, 48f)
            x += step
        }
        if (lines > 1) x = LEFT
        val side = min(narrow - 6f, high * .9f)
        for (thing in keys) {
            val top = y + (lines - .5f) * high - side / 2
            if (!cut(thing.icon, x, top, side, side)) disc(x + side / 2, top + side / 2, side * .3f, STEEL)
            x += narrow
        }
    }

    private class Thing(val number: Int, val name: String, val icon: Cut)

    companion object {
        /** After this time without the game's pictures the page comes without them. */
        const val WAIT_MS = 4000L

        private const val LEFT = 14f
        private const val SPLIT = 846f
        private const val RIGHT_EDGE = 1266f
        private const val CAPTION = 27f

        /** How much wider than high a dot of the game's screen is. */
        private const val DOT = 640f / 512f / (480f / 448f)

        // What the emulator's side has in Points, and the map without a mission.
        private val POINTS = Field.Points.ordinal
        private val HEART = POINTS + 48
        private val LEVEL = HEART + 3
        private val AREA = LEVEL + 8
        private const val PIECE = 9
        private const val NO_MAP = 19

        private const val FRAGMENT = 4
        private const val FIRST_HEART = 14
        private const val FIRST_KEY = 37
        private const val MOST_THINGS = 8

        private val GROUND = 0xff0a0203.toInt()
        private val BLACK = 0xff000000.toInt()
        private val SILVER = 0xffe6dcdc.toInt()
        private val BLOOD = 0xffc2182a.toInt()
        private val ROSE = 0xfff0727e.toInt()
        private val FAINT = 0xffb8a2a2.toInt()
        private val DIMMED = 0x90080102.toInt()
        private val STEEL = 0xff77706c.toInt()
        private val FELT = 0xff2a0808.toInt()

        // Of the bars, as the game has them.
        private val LIFE = 0xff70a286.toInt()
        private val HALF = 0xff207a74.toInt()
        private val LOW = 0xffd81c00.toInt()
        private val MAJIN = 0xff760616.toInt()
        private val MAJIN_TRIGGER = 0xff904efc.toInt()
        private val FOE = intArrayOf(MAJIN, 0xffdc6006.toInt(), 0xfffcd83e.toInt(), 0xff50ac04.toInt(), LIFE, 0xffb0f8b6.toInt())
        private const val ENOUGH = 675
        private val FEW = 0xffccd2d2.toInt()
        private val TRIGGER = intArrayOf(0xffffffff.toInt(), 0xfff63a00.toInt(), 0xff7ae2fa.toInt(), 0xfffcd83e.toInt())

        private val PART_HERE = 0xff2f9cf0.toInt()
        private val PART_SEEN = 0xff2a5a8c.toInt()
        private val PART_NEW = 0xc0102236.toInt()

        private const val FIGURE = .64f
        private const val LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ  0123456789+-/:"

        /** The words with where they are in the picture. The game counts from the best one. */
        private val STYLES = listOf(Triple("Show Time!!", 160, 120), Triple("Are You Ready?", 120, 152), Triple("Bingo!", 80, 74), Triple("Come On!", 40, 95), Triple("Don't Worry", 0, 118))

        private fun sword(name: String, place: Int, row: Int, width: Int) = Arm(name, Cut("swords", place * 70, 0, 70, 88), Cut("swords", 4, 92 + row * 20, width, 19))
        private val MERCILESS = sword("Merciless", 1, 1, 114)
        private val VENDETTA = sword("Vendetta", 2, 2, 106)

        /** Of the four that one can be: Dante, Lucia, the third one, and Dante with his old sword. */
        private val SWORDS = listOf(
            listOf(sword("Rebellion", 0, 0, 114), MERCILESS, VENDETTA),
            listOf(sword("Cutlaseer", 0, 0, 110), sword("Klyamoor", 1, 1, 106), sword("Zambak", 2, 2, 86)),
            listOf(sword("Sparda", 0, 0, 74), MERCILESS, VENDETTA),
            listOf(sword("Force Edge", 0, 0, 112), MERCILESS, VENDETTA),
        )

        private fun gun(name: String, row: Int, width: Int) = Arm(name, Cut("guns", row * 50, 180, 50, 60), Cut("gunnames", 0, row * 20, width, 19))
        private val GUNS = listOf(
            listOf(gun("Handguns", 0, 96), gun("Submachine Guns", 1, 160), gun("Shotgun", 2, 82), gun("Missile Launcher", 3, 158)),
            listOf(gun("Throwing Daggers", 0, 156), gun("Darts", 1, 56), gun("Cranky Bomb", 2, 110), gun("Bow Gun", 3, 80)),
            listOf(gun("Handguns", 0, 96), gun("Nightmare", 1, 112), gun("Shotgun", 2, 82), gun("Missile Launcher", 3, 158)),
        )

        private val HEARTS = listOf("Aqua Heart", "Aerial Heart", "Quick Heart", "Flame Heart", "Frost Heart", "Electro Heart", "Chrono Heart", "Healing Heart", "Offence Heart")
        private val HEART_CUTS = listOf(
            Cut("hearts", 0, 140, 88, 20), Cut("hearts", 0, 160, 96, 20), Cut("hearts", 0, 180, 96, 20), Cut("hearts", 0, 200, 98, 20), Cut("hearts", 0, 220, 96, 20),
            Cut("hearts", 100, 140, 108, 20), Cut("hearts", 100, 160, 98, 20), Cut("hearts", 100, 180, 98, 20), Cut("hearts", 100, 200, 118, 20),
        )

        /** Out of the gauges' picture, in the same order. */
        private val HEART_ICONS = listOf(
            Cut("gauges", 80, 170, 40, 60), Cut("gauges", 40, 170, 40, 60), Cut("gauges", 0, 170, 40, 60),
            Cut("gauges", 0, 230, 23, 25), Cut("gauges", 24, 230, 23, 25), Cut("gauges", 48, 230, 23, 25),
            Cut("gauges", 0, 120, 30, 50), Cut("gauges", 30, 120, 30, 50), Cut("gauges", 60, 120, 30, 50),
        )

        private fun thing(number: Int, name: String, column: Int, row: Int) = Thing(number, name, Cut("things", column * 25, row * 25, 25, 25))
        private val THINGS = listOf(
            thing(7, "Vital Star L", 1, 2), thing(8, "Vital Star S", 1, 3), thing(9, "Devil Star L", 1, 4), thing(10, "Devil Star S", 2, 0), thing(11, "Holy Star", 2, 1),
            thing(12, "Holy Water", 2, 2), thing(13, "Smell of Fear", 2, 3), thing(1, "Gold Orb", 0, 1), thing(4, "Blue Orb", 0, 4),
            thing(37, "Key", 3, 0), thing(38, "Key", 2, 4), thing(39, "Evil Heart", 4, 2), thing(40, "Sacrilege", 3, 1), thing(41, "Arcana Spada", 3, 2),
            thing(42, "Arcana Calice", 3, 3), thing(43, "Arcana Medaglia", 4, 0), thing(44, "Arcana Bastone", 4, 1),
        )

        /** By the game's number. An empty one has no bar. */
        private val FOES = listOf(
            "MSIRA", "PUIA", "", "ORANGGUERRA", "INFESTANT", "SAVAGE GOLEM", "INFESTED CHOPPER", "INFESTED TANK", "NEFASTURRIS", "DEMONOCHORUS", "PYROMANCER",
            "GOATLING", "FURIATAURUS", "POSSESSED ARIUS", "ARIUS-ARGOSAX", "PHANTOM", "FLAMBAT", "LARVA", "NOCTPTERAN", "AGONOFINIS", "AUROMANCER", "BRONTOMANCER", "",
            "TARTARUSSIAN", "JOKATGULM", "", "", "TATEOBESU", "BOLVERK", "TERREOFINIS", "MORTFINIS", "FREKI", "BLADE", "ERUPT GEL", "", "", "SARGASSO", "",
            "ARIUS", "SECRETARY", "TRISMAGIA", "", "", "", "THE DESPAIR EMBODIED", "", "HOMROMSIRA", "", "ARGOSAX THE CHAOS", "BLOOD GOAT", "ABYSS GOAT", "SPICERE",
            "GBUSMSIRA", "JOMOTHUMSIRA", "PLUTONIAN", "NEFASCAPITIS", "GERI",
        )
    }
}
