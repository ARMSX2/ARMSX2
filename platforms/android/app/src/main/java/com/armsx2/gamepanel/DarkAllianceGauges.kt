// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import kotlin.math.min

/**
 * Baldur's Gate: Dark Alliance and Dark Alliance II: the map with the quest below it, and beside it the game's own gauges, the spells
 * that are ready, and what the game shows in its inventory only: the potions, the gold, the weight and what is in both hands.
 */
internal class DarkAllianceGauges(private val second: Boolean) : SnowblindGauges() {
    override fun stays(name: String): Boolean = true

    override val bar = if (second) BarColours(0xff2b241a.toInt(), PALE, YELLOW) else BarColours(0xff152426.toInt(), PALE, YELLOW)

    override fun draws(pictures: Pictures): Set<Item> =
        if ("map" in pictures) setOf(Item.Map, Item.Health, Item.Magic, Item.Rank) else setOf(Item.Health, Item.Magic, Item.Rank)

    override fun Pen.ground() {
        box(left, top - 80f, right - left, bottom - top + 80f, if (second) 0xff3a3020.toInt() else 0xff1c3234.toInt(), 0f)
        picture("ground", left, top - 80f, right - left, bottom - top + 80f)
        // The first game's is dark already.
        if (second) box(left, top - 80f, right - left, bottom - top + 80f, 0x90100a04.toInt(), 0f)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val gap = grow(8f, 14f)
        val low = bottom - gap
        val from = top + gap
        mapAndQuests(v, from, low, SPLIT - EDGE, gap)

        val x = SPLIT + 12f
        val w = WIDTH - EDGE - x
        val status = status(v, x, from, w)
        val row = grow(56f, 66f)
        val purse = grow(50f, 60f)
        val held = listOf(2 to "sword", 3 to "shield").filter { (line, _) -> word(line).isNotEmpty() }
        for ((i, hand) in held.withIndex()) hand(word(hand.first), hand.second, x, low - (held.size - i) * row, w, row)
        val purseTop = low - held.size * row - purse - 4f
        purse(v, x, purseTop, w, purse)
        if (second) buttons(v, x, status, w, purseTop - status) else spells(v, x, status, w, purseTop - status)
    }

    // ---- The gauges ----

    /** The name above the game's own gauges, and their numbers below them. Returns where the next thing can begin. */
    private fun Pen.status(v: GamePanelFrame, x: Float, y: Float, w: Float): Float {
        val shape = if (second) SECOND else FIRST
        val k = w / shape.width
        write(word(0), x + shape.x * k, y + 24f, 50f, PALE, room = w - shape.x * k - 96f)
        val from = y + grow(26f, 34f)
        val drawn = picture("frame${v[Field.Face]}", x, from, w, 78f * k)
        if (!drawn) box(x, from + shape.top * k, w, (shape.low - shape.top) * k, 0xff4a4226.toInt(), 16f)
        val bars = listOf(
            Triple("red", share(v[Field.Health], v[Field.Capacity]), 0xffd2552a.toInt()),
            Triple("green", share(v[Field.Experience], v[Field.ExperienceCap]), 0xff6ea03a.toInt()),
            Triple("blue", share(v[Field.Magic], v[Field.MagicCap]), 0xff7fb4d6.toInt()),
        )
        for ((i, bar) in bars.withIndex()) {
            val (name, share, color) = bar
            val at = from + shape.bars[i] * k
            if (!drawn) box(x + shape.x * k, at, shape.room * k, BAR * k, 0xff140e06.toInt(), 4f)
            val width = pictures.widthOf(name) ?: 0
            if (share > 0f && !pictures.part(canvas, name, 0, 0, (width * share).toInt().coerceAtLeast(1), BAR.toInt(), x + shape.x * k, at, shape.room * k * share, BAR * k))
                box(x + shape.x * k, at, shape.room * k * share, BAR * k, color, 4f)
        }
        val learning = v[Field.Learning] != 0
        write("${v[Field.Level]}", x + w - 8f, y + 24f, 58f, if (learning) LEAF else YELLOW, Pen.RIGHT, 80f)
        if (learning) picture("levelup", x + w - 150f, y - 2f, 56f, 56f)

        val size = grow(46f, 54f)
        val first = from + shape.low * k + size * .56f
        write("${v[Field.Health]}/${v[Field.Capacity]}", x + w * .25f, first, size, EMBER, CENTER, w * .46f)
        write("${v[Field.Magic]}/${v[Field.MagicCap]}", x + w * .74f, first, size, SKY, CENTER, w * .46f)
        toNext(v, x, w, first + size * .94f, size * .97f)

        val row = first + size * 1.42f
        val icon = grow(60f, 72f)
        counts(v, x, row, w, icon)
        return row + icon + 6f
    }

    /** Where the bars are in one of the game's frames, in its own pixels. */
    private class Shape(val width: Float, val top: Float, val low: Float, val x: Float, val room: Float, val bars: List<Float>)

    // ---- Spells ----

    private fun icon(v: GamePanelFrame, place: Int) = v.values[Field.Points.ordinal + place / 4] ushr place % 4 * 8 and 0xff

    /** One of the game's spells in a frame, with [icon] as the number of its picture, from 1. */
    private fun Pen.spell(icon: Int, x: Float, y: Float, size: Float, chosen: Boolean) {
        if (!picture("slot", x, y, size, size)) box(x, y, size, size, 0xff2e3c4c.toInt(), 8f)
        if (icon > 0) {
            val edge = size * .1f
            if (!pictures.cell(canvas, "skills", icon - 1, COLUMNS, CELL, CELL, x + edge, y + edge, size - 2 * edge, size - 2 * edge))
                disc(x + size / 2, y + size / 2, size * .32f, BRONZE)
        }
        if (chosen) {
            stroke(YELLOW, 6f)
            canvas.drawRoundRect(x + 2f, y + 2f, x + size - 2f, y + size - 2f, 10f, 10f, paint)
        }
    }

    /** All spells of the first game, with the one that the button casts and its name. */
    private fun Pen.spells(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val known = (0 until SPELLS).filter { icon(v, it) > 0 }
        val name = word(SPELL_LINE)
        if (known.isEmpty()) return
        val line = if (name.isEmpty()) 0f else 52f
        val rows = (known.size + ACROSS - 1) / ACROSS
        val size = min(w / ACROSS, (h - line) / rows)
        val from = y + (h - line - rows * size) / 2
        for ((i, place) in known.withIndex()) {
            val inRow = min(ACROSS, known.size - i / ACROSS * ACROSS)
            spell(icon(v, place), x + (w - inRow * size) / 2 + i % ACROSS * size + 2f, from + i / ACROSS * size + 2f, size - 4f, place == v[Field.Selected])
        }
        if (line > 0) write(name, x + w / 2, from + rows * size + line / 2, 46f, PALE, CENTER, w)
    }

    /** The four that the second game puts on the buttons while L1 is held. */
    private fun Pen.buttons(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val size = min(w / 3.4f, h / 3f)
        val cx = x + w / 2
        val cy = y + h / 2
        fitted("L1", cx, cy, size * .56f)
        for ((i, place) in PLACES.withIndex()) {
            val (across, down) = place
            val sx = cx + across * size * 1.08f
            val sy = cy + down * size
            spell(icon(v, i), sx - size / 2 + 3f, sy - size / 2 + 3f, size - 6f, false)
            // Its button is at the outer lower corner.
            val button = size * .4f
            fitted(BUTTONS[i], sx + size * .42f * (if (across < 0) -1 else 1), sy + size * .32f, button)
        }
    }

    private fun Pen.fitted(name: String, x: Float, y: Float, size: Float) {
        if (!pictures.fitted(canvas, name, x - size / 2, y - size / 2, size, size)) disc(x, y, size * .3f, BRONZE)
    }

    // ---- What is in the hands ----

    private fun Pen.hand(name: String, picture: String, x: Float, y: Float, w: Float, h: Float) {
        box(x, y + 2f, w, h - 4f, 0x900a0906.toInt(), 10f)
        pictures.fitted(canvas, picture, x + 4f, y + 4f, h * 1.1f, h - 8f)
        val room = w - h * 1.2f - 10f
        val rows = wrapped(name, 44f, room, 1).takeIf { it.first() == name } ?: wrapped(name, 35f, room, 2)
        val size = if (rows.size == 1) 44f else 35f
        for ((i, text) in rows.withIndex()) write(text, x + h * 1.2f, y + h / 2 + (i - (rows.size - 1) / 2f) * h * .46f, size, PALE, room = room)
    }

    // ---- The map's marks ----

    override fun Pen.mark(mark: Mark, x: Float, y: Float, size: Float, turn: Float) {
        val name = MARK_PICTURES.getOrNull(mark.kind) ?: return
        canvas.save()
        // Those that point to a side of the map turn with it.
        if (mark.kind >= POINTING) canvas.rotate(turn, x, y)
        if (!picture(name, x - size / 2, y - size / 2, size, size)) disc(x, y, size * .3f, if (mark.kind == 0) YELLOW else SKY)
        canvas.restore()
    }

    private companion object {
        const val BAR = 6f
        val FIRST = Shape(178f, 4f, 56f, 36f, 128f, listOf(23f, 32f, 42f))
        val SECOND = Shape(190f, 2f, 63f, 49f, 127f, listOf(20f, 28f, 36f))

        const val SPELLS = 15
        const val ACROSS = 5
        const val COLUMNS = 8
        const val CELL = 44
        const val SPELL_LINE = QUEST_LINE + 2 * QUESTS

        /** Where the four buttons are, in the order of the game's list. */
        val PLACES = listOf(0 to -1, -1 to 0, 1 to 0, 0 to 1)
        val BUTTONS = listOf("triangle", "square", "circle", "cross")

        /** The picture for each kind of mark. */
        val MARK_PICTURES = listOf("crystal", "stairs", "down", "north", "south", "west", "east")
        const val POINTING = 3
    }
}
