// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.max
import kotlin.math.min

/**
 * Onimusha: Dawn of Dreams: the game's map with both heroes and the parts that they have been to, health, magic, power, level and weapon of
 * each, the order for the one that the game plays, souls and gold, and the things that can be used up. The game has the map, the weapons, the
 * gold and the things only in its menus. A tap on the map brings it near, and one on the things goes on to the next ones. The pictures and
 * the lettering are the game's.
 */
internal class DawnGauges : GameGauges() {
    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override val bar = BarColours(GROUND, IVORY, FLAME)
    override fun stays(name: String) = name in STAYS

    // ---- What the page keeps ----

    private var near = false
    private var firstThing = 0

    /** When the readings began, or -1 before that, and whether the game's pictures may still be loading. They come all together. */
    private var since = -1L
    private var waiting = true

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        if (since < 0) since = now
        val before = waiting
        waiting = now - since < WAIT_MS
        return waiting != before
    }

    override fun reset() {
        since = -1L
        waiting = true
        near = false
        firstThing = 0
    }

    private fun empty(pictures: Pictures) = waiting && "signs" !in pictures

    override fun draws(pictures: Pictures): Set<Item> =
        if (empty(pictures)) emptySet() else setOf(Item.Health, Item.Magic, Item.Energy, Item.Party, Item.Money, Item.Crew)

    // ---- Small helpers ----

    private fun Pen.cut(from: String, x: Int, y: Int, w: Int, h: Int, toX: Float, toY: Float, toW: Float, toH: Float) =
        pictures.part(canvas, from, x, y, x + w, y + h, toX, toY, toW, toH, 0)

    /** Writes a number or a sign in the game's letters, [h] high, or in the panel's own when they are missing. */
    private fun Pen.write(text: String, x: Float, y: Float, h: Float, color: Int, align: android.graphics.Paint.Align = android.graphics.Paint.Align.LEFT, most: Float = Float.MAX_VALUE) {
        val natural = pictures.width(LETTERS, text) * h / LETTERS.height
        val k = if (natural > most) most / natural else 1f
        val wide = natural * k
        val from = if (align == RIGHT) x - wide else if (align == CENTER) x - wide / 2 else x
        if (natural > 0 && pictures.text(canvas, LETTERS, text, from, y + h * (1 - k) / 2, h * k, h * k, color)) return
        label(text, x, y + h * .8f, max(h * .75f, 32f), color, align, bold = true, width = most)
    }

    /** The name of a thing or an order as the disc has it, [h] high and not wider than [most]. */
    private fun Pen.name(number: Int, x: Float, y: Float, h: Float, most: Float, middle: Boolean = false) {
        val places = pictures.numbers("nameplaces") ?: return
        val row = (0 until places.size / 2).firstOrNull { places[it * 2].toInt() == number } ?: return
        val wide = places[row * 2 + 1].toInt()
        if (wide <= 0) return
        val k = min(h / NAME_HEIGHT, most / wide)
        cut("names", 0, row * NAME_HEIGHT, wide, NAME_HEIGHT, if (middle) x + (most - wide * k) / 2 else x, y + (h - NAME_HEIGHT * k) / 2, wide * k, NAME_HEIGHT * k)
    }

    /** One of the icons in a picture with cells, in the middle of a box. False without the picture. */
    private fun Pen.icon(from: String, number: Int, x: Float, y: Float, w: Float, h: Float): Boolean {
        val k = min(w / ICON_WIDTH, h / ICON_HEIGHT)
        return cut(from, number % ICON_COLUMNS * ICON_CELL_WIDTH, number / ICON_COLUMNS * ICON_CELL_HEIGHT + ICON_EDGE, ICON_WIDTH, ICON_HEIGHT,
            x + (w - ICON_WIDTH * k) / 2, y + (h - ICON_HEIGHT * k) / 2, ICON_WIDTH * k, ICON_HEIGHT * k)
    }

    // ---- The page ----

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        if (empty(pictures)) return
        val things = things(v)
        val lower = if (things.isEmpty()) bottom - 10f else bottom - grow(116f, 150f)
        val mapWide = min((lower - top - 4f) * PAPER_WIDTH * DOT / PAPER_HEIGHT, 722f)
        val mapHigh = mapWide * PAPER_HEIGHT / (PAPER_WIDTH * DOT)
        map(v, 12f, lower - mapHigh, mapWide, mapHigh)

        val x = mapWide + 26f
        val wide = 1268f - x
        val alone = who(v, 1) == NOBODY
        val order = if (alone) 0f else grow(66f, 80f)
        val purse = grow(150f, 180f)
        val heroes = lower - top - 4f - purse - order
        if (alone) {
            hero(v, 0, x, top + 4f, wide, min(heroes, 340f))
        } else {
            hero(v, 0, x, top + 4f, wide, heroes / 2 - 8f)
            hero(v, 1, x, top + 4f + heroes / 2, wide, heroes / 2 - 8f)
            order(v, x, top + 4f + heroes, wide, order - 8f)
        }
        souls(v, x, lower - purse, wide, purse)
        if (things.isNotEmpty()) things(things, 12f, lower, 1256f, bottom - lower)
    }

    // ---- The map ----

    /** The game's marker for a hero lies on the map with the ring at the place, and the arrow points ahead. */
    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        canvas.save()
        canvas.clipRect(x, y, x + w, y + h)
        box(x, y, w, h, PIT, 0f)
        val known = v[Field.Scene] and NO_MAP != NO_MAP && "ground" in pictures
        if (known) {
            val whole = h / PAPER_HEIGHT
            val k = if (near) whole * 2 else whole
            val (hisX, hisY) = place(v, 0)
            val sees = v.values[HERO + 4] and 1 != 0
            val toX = if (near && sees) (x + w / 2 - hisX * DOT * k).coerceIn(x + w - PAPER_RIGHT * DOT * k, x - PAPER_LEFT * DOT * k) else x + w / 2 - (PAPER_LEFT + PAPER_WIDTH / 2f) * DOT * k
            val toY = if (near && sees) (y + h / 2 - hisY * k).coerceIn(y + h - PAPER_HEIGHT * k, y) else y + h / 2 - PAPER_HEIGHT * k / 2
            cut("ground", 0, 0, 512, PAPER_HEIGHT, toX, toY, 512 * DOT * k, PAPER_HEIGHT * k)
            fill(UNSEEN)
            // What they have not been to is darker, row by row, and neighbours together.
            for (row in 0 until ROWS) {
                val seen = v.values[POINTS + row]
                var from = 0
                while (from < ROWS) {
                    if (seen ushr from and 1 != 0) { from++; continue }
                    var until = from
                    while (until < ROWS && seen ushr until and 1 == 0) until++
                    canvas.drawRect(toX + from * PART_WIDTH * DOT * k, toY + row * PART_HEIGHT * k, toX + until * PART_WIDTH * DOT * k, toY + (row + 1) * PART_HEIGHT * k, paint)
                    from = until
                }
            }
            for (who in listOf(1, 0)) {
                val look = v.values[HERO + who * HERO_SIZE + 4]
                if (look and 1 == 0) continue
                val (atX, atY) = place(v, who)
                val px = toX + atX * DOT * k
                val py = toY + atY * k
                val size = 2.6f
                canvas.save()
                canvas.rotate((look ushr 1 and 511).toFloat(), px, py)
                if (!cut("marks", 0, if (who == 0) 0 else 32, 13, 29, px - 6.5f * size, py - 24 * size, 13 * size, 29 * size)) disc(px, py, 12f, if (who == 0) FLAME else ICE)
                canvas.restore()
            }
        } else {
            label("NO MAP", x + w / 2, y + h / 2 + 20f, 60f, IVORY, CENTER, bold = true)
        }
        canvas.restore()
        if (!known) return
        // The name stands above the map when there is room, and else on its upper edge.
        if (v[Field.Destination] != 0) name(v[Field.Destination], x + 10f, if (y - top > 50f) (top + y - 44f) / 2 else y + 6f, 44f, w - 20f, middle = true)
        onTap(x, y, w, h, holds = false) { near = !near }
    }

    private fun place(v: GamePanelFrame, who: Int) = v.values[HERO + who * HERO_SIZE + 4].let { (it ushr 10 and 2047) / 4f to (it ushr 21) / 4f }

    // ---- The heroes ----

    /** In the scene the two stand as the game has them, whoever is played, so that a change needs no other pictures. */
    private fun slot(v: GamePanelFrame, which: Int) = v[Field.Held] and 1 xor which
    private fun who(v: GamePanelFrame, which: Int) = v[Field.Scene] ushr (6 + slot(v, which) * 9) and 7
    private fun arm(v: GamePanelFrame, which: Int) = v[Field.Scene] ushr (9 + slot(v, which) * 9) and 63

    private fun Pen.hero(v: GamePanelFrame, which: Int, x: Float, y: Float, w: Float, h: Float) {
        val who = who(v, which).coerceAtMost(FACES.lastIndex)
        val at = HERO + which * HERO_SIZE
        box(x, y, w, h, FELT, 8f)
        val (faceX, faceY) = FACES[who]
        val faceWide = min((h - 16f) * 52 / 78, w * .28f)
        val faceHigh = faceWide * 78 / 52
        if (!cut("faces", faceX + 1, faceY + 1, 52, 78, x + 8f, y + 8f, faceWide, faceHigh)) box(x + 8f, y + 8f, faceWide, faceHigh, PIT, 8f)
        val left = x + faceWide + 22f
        val wide = x + w - left - 12f
        // The name as the menu writes it lies on the foot of the face.
        val title = faceWide - 8f
        val titleHigh = title * 40 / 102 / DOT
        box(x + 8f, y + 4f + faceHigh - titleHigh, faceWide, titleHigh + 4f, SHADE, 0f)
        cut("titles", 4, 5 + who * 49, 102, 40, x + 12f, y + 6f + faceHigh - titleHigh, title, titleHigh)
        // The level, and what is missing for the next one.
        val line = 54f
        val level = v.values[at + 3] and 255
        write(if (level >= 100) "LV MAX" else "LV $level", left, y + 8f, 44f, IVORY, most = if (level >= 100) wide else 104f)
        val next = v.values[at + 5]
        if (next > 0) write("NEXT $next", x + w - 12f, y + 13f, 36f, DIM, RIGHT, wide - 112f)

        val arms = min(h * .36f, 104f)
        val step = (h - line - arms - 14f) / 3
        for (i in 0 until 3) {
            val value = v.values[at + i]
            val full = value ushr 16
            if (full == 0) continue
            val some = (value and 0xffff).coerceAtMost(full)
            val high = min(step * .55f, 24f)
            val middle = y + line + 8f + i * step + step / 2
            val long = wide - 98f
            box(left, middle - high / 2, long, high, PIT, 0f)
            bar(left, middle - high / 2, long * some / full, high, BARS[i])
            stroke(FRAMES[who], 3f)
            canvas.drawRect(left, middle - high / 2, left + long, middle + high / 2, paint)
            write("$some", x + w - 12f, middle - 18f, 36f, IVORY, RIGHT, 92f)
        }

        val number = who shl 8 or arm(v, which)
        val low = y + h - arms
        val iconWide = min(arms * ICON_WIDTH / ICON_HEIGHT, wide * .42f)
        if (!icon("arms", slot(v, which), left, low, iconWide, arms - 6f)) disc(left + iconWide / 2, low + arms / 2, arms * .3f, BRONZE)
        val room = wide - iconWide - 8f
        name(number, left + iconWide + 8f, low + arms * .02f, arms * .46f, room)
        val better = v.values[at + 3] ushr 8 and 255
        write(if (better >= MOST_BETTER) "LV MAX" else "LV $better", left + iconWide + 8f, low + arms * .46f, 42f, IVORY, most = room - 48f)
        cut("stones", (v.values[at + 3] ushr 16 and 7) * STONE_WIDTH, 0, STONE_WIDTH, STONE_HEIGHT, x + w - 52f, low + arms * .46f - 2f, 40f, 46f)
    }

    /** The game's bars are a little lighter in the middle than at their edges. */
    private fun Pen.bar(x: Float, y: Float, w: Float, h: Float, color: Int) {
        if (w <= 0) return
        box(x, y, w, h, color, 0f)
        fill(0x30000000)
        canvas.drawRect(x, y, x + w, y + h * .2f, paint)
        canvas.drawRect(x, y + h * .8f, x + w, y + h, paint)
    }

    /** What the other hero is told to do: the direction of the pad that says so on its colour, and the words. */
    private fun Pen.order(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val order = v[Field.Style].coerceIn(ORDERS.indices)
        val (color, sign) = ORDERS[order]
        box(x, y, h * 1.9f, h, color, 10f)
        if (!cut("cross", sign * 23, 59, 21, 25, x + h * .95f - h * .42f, y + 3f, h * .84f, h - 6f)) disc(x + h * .95f, y + h / 2, h * .3f, PIT)
        name(ORDER_NAMES or if (order < 3) order else 3 + who(v, 1), x + h * 1.9f + 14f, y, h * .9f, w - h * 1.9f - 14f)
    }

    // ---- Souls and gold ----

    /** The game's own gauge for the souls, and the purse of its menu below it. */
    private fun Pen.souls(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val high = h * .5f
        val k = min(high / 21, w / 134)
        val left = x + (w - 133 * k) / 2
        val above = y + (high - 20 * k) / 2
        box(left + 5 * k, above + 2 * k, 84 * k, 6 * k, PIT, 0f)
        box(left + 92 * k, above + 2 * k, 36 * k, 16 * k, PIT, 0f)
        cut("frame${slot(v, 0)}", 106, 18, 133, 20, left, above, 133 * k, 20 * k)
        bar(left + 7 * k, above + 2.2f * k, 80 * k * v[Field.Experience].coerceIn(0, 1000) / 1000, 3 * k, RED_SOULS)
        write("${v[Field.Orbs]}", left + 110 * k, above + 3 * k, 13 * k, IVORY, CENTER, 30 * k)

        val line = y + high
        val sign = min(h - high - 8f, 54f)
        val wide = sign * 85 / 20
        cut("signs", 8, 115, 72, 22, x + 4f, line + 4f, wide * 72 / 85, sign)
        cut("signs", 80, 115, 16, 22, x + w - sign * .75f - 6f, line + 4f, sign * .75f, sign)
        write("${v[Field.Money]}", x + w - sign * .75f - 16f, line + 4f, sign, IVORY, RIGHT, w - wide - sign)
    }

    // ---- The things ----

    private fun things(v: GamePanelFrame) = (0 until THINGS).map { v.values[THING + it / 2] ushr it % 2 * 16 and 0xffff }.takeWhile { it != 0 }

    private fun Pen.things(all: List<Int>, x: Float, y: Float, w: Float, h: Float) {
        val above = y + 8f
        val high = h - 14f
        val numbers = pictures.numbers("thingnumbers")
        if (firstThing >= all.size) firstThing = 0
        val shown = if (all.size <= MOST) all else all.drop(firstThing).take(MOST)
        if (all.size > MOST) onTap(x, y, w, h, holds = false) { firstThing = if (firstThing + MOST < all.size) firstThing + MOST else 0 }
        val step = w / MOST
        for ((i, thing) in shown.withIndex()) {
            val left = x + i * step
            val number = SUPPLIES or (thing and 255)
            val cell = numbers?.indexOfFirst { it.toInt() == number } ?: -1
            if (cell < 0 || !icon("things", cell, left, above, step - 60f, high - 30f)) box(left + 20f, above + 4f, step - 92f, high - 40f, FELT, 12f)
            write("${thing ushr 8}", left + step - 26f, above + high - 78f, 46f, IVORY, RIGHT)
            name(number, left + 2f, above + high - 32f, 34f, step - 10f, middle = true)
        }
    }

    companion object {
        /** After this time without the game's pictures the page comes without them. */
        const val WAIT_MS = 4000L

        private val STAYS = setOf("signs", "faces", "stones", "cross", "titles", "letters", "things", "thingnumbers")

        /** How much wider than high a dot of the game's screen is. */
        private const val DOT = 640f / 512f / (480f / 448f)

        // The paper on the map's picture, which has a pattern on both sides of it.
        private const val PAPER_LEFT = 88
        private const val PAPER_RIGHT = 424
        private const val PAPER_WIDTH = PAPER_RIGHT - PAPER_LEFT
        private const val PAPER_HEIGHT = 448
        private const val PART_WIDTH = 16
        private const val PART_HEIGHT = 14

        private val POINTS = Field.Points.ordinal
        private const val ROWS = 32
        private val HERO = POINTS + ROWS
        private const val HERO_SIZE = 6
        private val THING = HERO + 2 * HERO_SIZE
        private const val THINGS = 40
        private const val NO_MAP = 63
        private const val NOBODY = 5
        private const val SUPPLIES = 0x900
        private const val ORDER_NAMES = 0x1000
        private const val MOST = 6
        private const val MOST_BETTER = 10
        private const val NAME_HEIGHT = 18

        // The icons have a frame in their files, of which a line is still in each cell.
        private const val ICON_CELL_WIDTH = 152
        private const val ICON_CELL_HEIGHT = 104
        private const val ICON_EDGE = 3
        private const val ICON_WIDTH = ICON_CELL_WIDTH
        private const val ICON_HEIGHT = ICON_CELL_HEIGHT - 2 * ICON_EDGE
        private const val ICON_COLUMNS = 6

        // The stones in the gauge, one for each element.
        private const val STONE_WIDTH = 20
        private const val STONE_HEIGHT = 23

        /** The game's letters, 16 to a row. The first five rows have others that the page does not need. */
        private val LETTERS = Sheet("letters", "\u0001".repeat(80) + "0123456789-+!?\"'abcdefghijklm.:,nopqrstuvwxyz=\u0001~ABCDEFGHIJKLM%\u0001\u0001NOPQRSTUVWXYZ", 16, 16, 16, shaped = true, gap = 1, space = 6)

        /** Where the faces of the five are in the menu's picture. */
        private val FACES = listOf(0 to 0, 0 to 80, 0 to 160, 54 to 0, 54 to 80)

        private val GROUND = 0xff121113.toInt()
        private val PIT = 0xff080809.toInt()
        private val FELT = 0xff232024.toInt()
        private val IVORY = 0xffece6da.toInt()
        private val DIM = 0xffb4aea0.toInt()
        private const val SHADE = 0xc0101010.toInt()
        private val BRONZE = 0xffa08a60.toInt()
        private val FLAME = 0xffffb030.toInt()
        private val ICE = 0xff20d0e8.toInt()
        private const val UNSEEN = 0x90000000.toInt()

        private val RED_SOULS = 0xffd03038.toInt()
        private val BARS = intArrayOf(0xffdc8e20.toInt(), 0xff50a898.toInt(), 0xff9048e0.toInt())

        /** The colour of the gauges of each hero, and that of each order with the part of the pad that gives it. */
        private val FRAMES = intArrayOf(0xff7090a0.toInt(), 0xff8a68a8.toInt(), 0xff80985c.toInt(), 0xffa06058.toInt(), 0xff909090.toInt())
        private val ORDERS = listOf(0xffb08c10.toInt() to 1, 0xffb01818.toInt() to 0, 0xff1c28b0.toInt() to 2, 0xff187828.toInt() to 3)
    }
}
