// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.max
import kotlin.math.min

/**
 * Beyond Good & Evil: the floor that she is on, as far as the game's map has it, with her face on it, and what there is to do, as the
 * game has them in its menu. Beside them are her hearts and those of who is with her, the pearls, the money and what she carries, with
 * the pictures and the lettering of the game.
 */
internal class BeyondGoodAndEvilGauges : GameGauges() {
    override val changing: Int get() = TEXTS_AND_MAP
    override fun painted(v: GamePanelFrame): Int = v[Field.Words] * 31 + v[Field.Mapped]
    override val bar = BarColours(GROUND, WHITE, GOLD)

    /** Whether the map is near, with her in the middle. */
    private var near = false

    /** The hearts leave the game's screen. */
    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health)

    // ---- What comes from memory and from the disc ----

    private var textsFrom: FloatArray? = null
    private var lines = emptyList<String>()

    private fun read(pictures: Pictures) {
        val texts = pictures.numbers("texts")
        if (texts === textsFrom) return
        textsFrom = texts
        lines = List((texts?.size ?: 0) / LINE) { row ->
            String(CharArray(LINE * 4) { (texts!![row * LINE + it / 4].toRawBits() ushr it % 4 * 8 and 0xff).toChar() }).substringBefore('\u0000').trim()
        }
    }

    private fun line(i: Int) = lines.getOrElse(i) { "" }

    /** One of the game's icons in the middle of a place, as large as fits. The sheet is in bit 8 of its number. */
    private fun Pen.icon(number: Int, x: Float, y: Float, w: Float, h: Float): Boolean {
        val cuts = pictures.numbers("cuts") ?: return false
        val at = (number and 0x1ff) * 4
        if (at + 3 >= cuts.size || cuts[at + 2] < 1 || cuts[at + 3] < 1) return false
        val left = max(cuts[at], 0f)
        val high = max(cuts[at + 1], 0f)
        val k = min(w / cuts[at + 2], h / cuts[at + 3])
        val wide = cuts[at + 2] * k
        val tall = cuts[at + 3] * k
        return pictures.part(
            canvas, if (number and 0x100 != 0) "faces" else "things", left.toInt(), high.toInt(), (left + cuts[at + 2]).toInt(), (high + cuts[at + 3]).toInt(),
            x + (w - wide) / 2, y + (h - tall) / 2, wide, tall, 0,
        )
    }

    // ---- Small helpers ----

    private fun wide(sheet: Sheet, s: String) = pictures?.width(sheet, s) ?: 0
    private var pictures: Pictures? = null

    /** Writes in the game's letters, on the baseline [y], with capitals of the height [h]. Returns how wide it is. */
    private fun Pen.write(
        s: String, x: Float, y: Float, h: Float, color: Int = WHITE, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
        title: Boolean = false,
    ): Float {
        val text = if (title) s.uppercase(Locale.US) else s
        val sheet = if (title) HEADLINE else LETTERS
        val wide = pictures.width(sheet, text)
        if (wide > 0) {
            val k = h / if (title) 116f else 56f
            val slim = min(1f, room / (wide * k))
            val w = wide * k * slim
            val from = if (align == RIGHT) x - w else if (align == CENTER) x - w / 2 else x
            if (pictures.text(canvas, sheet, text, from, y - (if (title) 132f else 68f) * k, sheet.width * k * slim, sheet.height * k, color)) return w
        }
        label(text, x, y, h * 1.38f, color, align, bold = true, width = room)
        return min(room, paint.measureText(text))
    }

    /** A panel of the game's menu: a dark ground with a pale edge, and a heading on a lighter bar. */
    private fun Pen.panel(x: Float, y: Float, w: Float, h: Float, title: String = "", right: String = "", hint: Boolean = false) {
        box(x, y, w, h, EDGE_COLOUR, 10f)
        box(x + 3, y + 3, w - 6, h - 6, PANEL, 8f)
        if (title.isEmpty()) return
        box(x + 3, y + 3, w - 6, HEAD, BAR, 8f)
        val end = if (right.isNotEmpty()) write(right, x + w - 18f, y + 43f, 29f, HEADING, RIGHT, title = true) + 24f else 0f
        val tap = if (hint) 220f else 0f
        if (hint) label(I18n.get("secondScreen.gauges.tapZoom"), x + w - 18f - end, y + 42f, 28f, FAINT, RIGHT, bold = true, width = tap - 16f)
        write(title, x + 18f, y + 43f, 29f, HEADING, room = w - 36f - end - tap, title = true)
    }

    /** A heart as the game's: whole, half or empty. A [vehicle] has green crosses. */
    private fun Pen.heart(x: Float, y: Float, size: Float, halves: Int, vehicle: Boolean) {
        fun shape(color: Int) {
            if (vehicle) {
                box(x - size * .42f, y - size * .15f, size * .84f, size * .3f, color, size * .08f)
                box(x - size * .15f, y - size * .42f, size * .3f, size * .84f, color, size * .08f)
                return
            }
            path.rewind()
            path.moveTo(x, y + size * .46f)
            path.cubicTo(x - size * .62f, y + size * .02f, x - size * .5f, y - size * .48f, x - size * .24f, y - size * .42f)
            path.cubicTo(x - size * .1f, y - size * .4f, x, y - size * .3f, x, y - size * .2f)
            path.cubicTo(x, y - size * .3f, x + size * .1f, y - size * .4f, x + size * .24f, y - size * .42f)
            path.cubicTo(x + size * .5f, y - size * .48f, x + size * .62f, y + size * .02f, x, y + size * .46f)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
        val full = if (vehicle) HULL else HEART
        shape(if (halves == 2) full else if (vehicle) NO_HULL else NO_HEART)
        if (halves != 1) return
        canvas.save()
        canvas.clipRect(x - size, y - size, x, y + size)
        shape(full)
        canvas.restore()
    }

    // ---- The page ----

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        read(pictures)
        this@BeyondGoodAndEvilGauges.pictures = pictures
        val from = top + EDGE
        val low = bottom - EDGE
        val goals = if ((1..GOALS * 2).any { line(it).isNotEmpty() }) grow(190f, 250f) else 0f
        val w = SPLIT - EDGE - GAP / 2
        val x = SPLIT + GAP / 2
        val right = WIDTH - EDGE - x
        val own = grow(176f, 206f)
        life(v[Field.Points, HILLYS_PLAYED], v[Field.Health], v[Field.Capacity], x, from, right, own)
        var y = from + own + GAP
        val friend = v[Field.Points, HILLYS_FRIEND]
        if (friend >= 0) {
            val high = grow(112f, 134f)
            life(friend, v[Field.Points, HILLYS_FRIEND_HEALTH], v[Field.Points, HILLYS_FRIEND_CAPACITY], x, y, right, high)
            y += high + GAP
        }
        val purse = grow(80f, 92f)
        purse(v, x, y, right, purse)
        y += purse + GAP
        if (v[Field.Mapped] != 0) {
            map(v, EDGE, from, w, low - from - if (goals > 0) goals + GAP else 0f)
            if (goals > 0) goals(EDGE, low - goals, w, goals)
            bag(v, x, y, right, low - y)
        } else {
            // The game has no map of this place, or she has seen nothing of it yet. What she carries has the room, with its names.
            things(v, EDGE, from, w, low - from)
            goals(x, y, right, low - y)
        }
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val layout = pictures.numbers("layout")
        val there = layout != null && layout.size >= 4 && layout[3].toRawBits() == v[Field.Mapped] && "map" in pictures
        val floors = v[Field.Points, HILLYS_FLOORS]
        panel(x, y, w, h, line(0).ifEmpty { "Map" }, if (there && floors > 1) "Floor ${v[Field.Storey] + 1}" else "", there)
        val inX = x + 3f
        val inY = y + 3f + HEAD
        val inW = w - 6f
        val inH = h - 6f - HEAD
        box(inX, inY, inW, inH, SEA, 8f)
        if (!there) return
        val scale = layout!![2]
        val px = (v[Field.East] / 16f - layout[0]) * scale
        val py = (layout[1] - v[Field.North] / 16f) * scale
        // All of the map, and herself too when she is a little outside of it.
        val toX = px.coerceIn(-MAP_WIDTH / 2, MAP_WIDTH * 1.5f)
        val toY = py.coerceIn(-MAP_HEIGHT / 2, MAP_HEIGHT * 1.5f)
        val left0 = min(0f, toX - AROUND)
        val high0 = min(0f, toY - AROUND)
        val right0 = max(MAP_WIDTH, toX + AROUND)
        val low0 = max(MAP_HEIGHT, toY + AROUND)
        val whole = min((inW - 40f) / (right0 - left0), (inH - 40f) / (low0 - high0))
        // Beside the map there is nothing to see from near.
        val close = near && px in 0f..MAP_WIDTH && py in 0f..MAP_HEIGHT
        val k = if (close) whole * 2.5f else whole
        val left = inX + inW / 2 - (if (close) px else (left0 + right0) / 2) * k
        val high = inY + inH / 2 - (if (close) py else (high0 + low0) / 2) * k
        canvas.save()
        canvas.clipRect(inX, inY, inX + inW, inY + inH)
        picture("map", left, high, MAP_WIDTH * k, MAP_HEIGHT * k)
        // After the layout are the marks, four numbers for each: the place, and what it is.
        for (at in 4 until layout.size - 3 step 4) {
            val markX = left + layout[at] * k
            val markY = high + layout[at + 1] * k
            val kind = layout[at + 2].toInt().coerceIn(0, MARKS.lastIndex)
            if (!icon(MARKS[kind], markX - 20f, markY - 20f, 40f, 40f)) disc(markX, markY, 12f, MARK_COLOURS[kind])
        }
        // Where she looks is a cone on the game's map, and she is her face.
        val atX = left + px * k
        val atY = high + py * k
        canvas.save()
        canvas.rotate(v[Field.Facing].toFloat(), atX, atY)
        // Its point is in the middle of the icon.
        if (!icon(CONE, atX - 62f, atY - 108f, 124f, 216f)) {
            path.rewind()
            path.moveTo(atX, atY)
            path.lineTo(atX - 56f, atY - 90f)
            path.lineTo(atX + 56f, atY - 90f)
            path.close()
            fill(GOLD)
            canvas.drawPath(path, paint)
        }
        canvas.restore()
        if (!icon(faceOf(v[Field.Points, HILLYS_PLAYED]), atX - 38f, atY - 38f, 76f, 76f)) disc(atX, atY, 18f, HEART)
        canvas.restore()
        onTap(x, y, w, h) { near = !near }
    }

    // ---- What there is to do ----

    private fun Pen.goals(x: Float, y: Float, w: Float, h: Float) {
        panel(x, y, w, h, "Objectives")
        // Beside the text, or above it where there is little room.
        val above = w < 600f
        val goals = (0 until GOALS).map { line(1 + it * 2) to line(2 + it * 2) }.filter { it.first.isNotEmpty() || it.second.isNotEmpty() }
        val room = h - HEAD - 22f
        val name = if (above) 0f else w * .26f
        fun measured(size: Float) = goals.map { goal ->
            GodfatherGauges.wrapped(goal.second, w - name - 48f) { s ->
                val wide = wide(LETTERS, s)
                if (wide > 0) wide * size / 56f else { paint.textSize = size * 1.38f; paint.measureText(s) }
            }
        }
        var size = 27f
        var rows = measured(size)
        while (size > 23f && rows.sumOf { max(it.size, 1) + if (above) 1 else 0 } * size * 1.7f > room) {
            size -= 1f
            rows = measured(size)
        }
        var base = y + HEAD + size + 20f
        for ((i, goal) in goals.withIndex()) {
            if (base > y + h - 10f) return
            if (above) {
                write(goal.first, x + 20f, base, size, OLIVE, room = w - 40f)
                base += size * 1.7f
            } else {
                write(goal.first, x + name, base, size, OLIVE, RIGHT, name - 18f)
            }
            for (text in rows[i].ifEmpty { listOf("") }) {
                if (base > y + h - 10f) return
                write(text, x + name + if (above) 20f else 24f, base, size, room = w - name - 40f)
                base += size * 1.7f
            }
        }
    }

    // ---- The hearts ----

    private fun Pen.life(who: Int, health: Int, most: Int, x: Float, y: Float, w: Float, h: Float) {
        panel(x, y, w, h)
        val face = min(h - 16f, 150f)
        icon(faceOf(who), x + 8f, y + (h - face) / 2, face, face)
        val left = x + face + 26f
        val room = w - face - 40f
        val hearts = ((most + 1) / 2).coerceIn(1, 50)
        val (rows, size) = rowsOf(hearts, room, h - 24f)
        val each = (hearts + rows - 1) / rows
        for (i in 0 until hearts) {
            val row = i / each
            heart(left + (i % each + .5f) * size, y + h / 2 + (row - (rows - 1) / 2f) * size, size * .86f, (health - i * 2).coerceIn(0, 2), who == SHIP || who == HOVERCRAFT)
        }
    }

    // ---- Pearls, animals and money ----

    private fun Pen.purse(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val small = (w - 2 * GAP) * .27f
        val counted = listOf(PEARL to v[Field.Points, HILLYS_PEARLS], PAW to v[Field.Points, HILLYS_ANIMALS], CARD to v[Field.Money])
        for ((i, one) in counted.withIndex()) {
            val left = x + i * (small + GAP)
            val wide = if (i == 2) x + w - left else small
            panel(left, y, wide, h)
            if (!icon(one.first, left + 9f, y + 10f, 42f, h - 20f)) disc(left + 30f, y + h / 2, 14f, listOf(PEARL_BLUE, FUR, GOLD)[i])
            write("${one.second}", left + wide - 14f, y + h / 2 + 15f, 30f, align = RIGHT, room = wide - 69f)
        }
    }

    // ---- What she carries ----

    /** All of it with its names, in two columns when it is much. */
    private fun Pen.things(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        panel(x, y, w, h, line(0).ifEmpty { "Items" })
        val all = v[Field.BagRows].coerceIn(0, MOST_THINGS)
        if (all == 0) return
        val columns = if (all > 7) 2 else 1
        val rows = (all + columns - 1) / columns
        val wide = (w - 24f) / columns
        val step = min((h - HEAD - 24f) / rows, 104f)
        for (i in 0 until all) {
            val thing = v[Field.Points, HILLYS_THINGS + i]
            val left = x + 12f + i / rows * wide
            val high = y + HEAD + 12f + i % rows * step
            val held = thing and 0x200 != 0
            if (held) box(left + 2f, high + 2f, wide - 4f, step - 4f, BAR, 8f)
            icon(thing and 0x1ff, left + 8f, high + 4f, 84f, step - 8f)
            val base = high + step / 2 + 13f
            val end = if (thing ushr 16 > 1) write("${thing ushr 16}", left + wide - 14f, base, 25f, if (held) GOLD else WHITE, RIGHT) + 14f else 0f
            write(line(1 + GOALS * 2 + i), left + 104f, base, 25f, if (held) GOLD else WHITE, room = wide - 120f - end)
        }
    }

    private fun Pen.bag(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        panel(x, y, w, h)
        val all = v[Field.BagRows].coerceIn(0, MOST_THINGS)
        if (all == 0) return
        val held = (0 until all).firstOrNull { v[Field.Points, HILLYS_THINGS + it] and 0x200 != 0 }
        // The name of the thing that she has in her hand is above them.
        val head = if (held != null) 52f else 8f
        if (held != null) write(line(1 + GOALS * 2 + held), x + 20f, y + 40f, 27f, GOLD, room = w - 40f)
        var columns = 1
        while ((all + columns - 1) / columns * ((w - 16f) / columns) > h - head - 8f) columns++
        val cell = min((h - head - 8f) / ((all + columns - 1) / columns), 104f)
        for (i in 0 until all) {
            val thing = v[Field.Points, HILLYS_THINGS + i]
            val left = x + 8f + i % columns * ((w - 16f) / columns)
            val high = y + head + i / columns * cell
            val wide = (w - 16f) / columns
            if (i == held) {
                box(left + 1f, high + 1f, wide - 2f, cell - 2f, GOLD, 10f)
                box(left + 4f, high + 4f, wide - 8f, cell - 8f, PANEL, 8f)
            }
            icon(thing and 0x1ff, left + 8f, high + 6f, wide - 16f, cell - 12f)
            val count = thing ushr 16
            if (count > 1) {
                val text = "$count"
                val long = wide(LETTERS, text) * 24f / 56f
                box(left + wide - long - 14f, high + cell - 36f, long + 12f, 32f, SHADE, 6f)
                write(text, left + wide - 8f, high + cell - 10f, 24f, align = RIGHT)
            }
        }
    }

    private operator fun GamePanelFrame.get(field: Field, at: Int) = values[field.ordinal + at]

    internal companion object {
        const val GROUND = 0xff18292a.toInt()
        const val PANEL = 0xff2a3a36.toInt()
        const val BAR = 0xff4b553c.toInt()
        const val EDGE_COLOUR = 0xffa0af90.toInt()
        const val SEA = 0xff3a4d4a.toInt()
        const val SHADE = 0xc0101a1a.toInt()
        const val HEADING = 0xffeef2dc.toInt()
        const val WHITE = 0xffffffff.toInt()
        const val FAINT = 0xffc0cbb4.toInt()
        const val OLIVE = 0xffc3e08c.toInt()
        const val GOLD = 0xfff2c744.toInt()
        const val HEART = 0xffffff74.toInt()
        const val NO_HEART = 0xff59602f.toInt()
        const val HULL = 0xff66ff99.toInt()
        const val NO_HULL = 0xff2f6044.toInt()
        const val PEARL_BLUE = 0xff6fd3e6.toInt()
        const val FUR = 0xffc89058.toInt()

        const val WIDTH = 1280f
        const val EDGE = 14f
        const val GAP = 12f
        const val SPLIT = 812f
        const val HEAD = 54f

        /** The picture of the map. */
        const val MAP_WIDTH = 768f
        const val MAP_HEIGHT = 640f

        /** So much of it is around her when she is outside of the picture. */
        const val AROUND = 70f

        const val LINE = 40
        const val GOALS = 3
        const val MOST_THINGS = 40

        // What Points has, as in GamePanels.h.
        const val HILLYS_PLAYED = 0
        const val HILLYS_FRIEND = 1
        const val HILLYS_FRIEND_HEALTH = 2
        const val HILLYS_FRIEND_CAPACITY = 3
        const val HILLYS_PEARLS = 4
        const val HILLYS_FLOORS = 5
        const val HILLYS_ANIMALS = 6
        const val HILLYS_THINGS = 7

        /** A machine that saves the game, something to do, a pearl, and several. */
        val MARKS = intArrayOf(0x164, 0x161, PEARL, 0x166)
        val MARK_COLOURS = intArrayOf(0xff5fd3b0.toInt(), 0xfff08040.toInt(), PEARL_BLUE, PEARL_BLUE)

        /** The two that come from memory. */
        const val TEXTS_AND_MAP = (GamePanelNative.DISC_PART shl 1) or (GamePanelNative.DISC_PART shl 2)

        // The game's icons, with bit 8 for the second sheet.
        const val CARD = 0x2e
        const val CONE = 0x163
        const val PEARL = 0x165
        const val PAW = 0x162

        /** In how many rows so many hearts are largest, and how large. */
        fun rowsOf(hearts: Int, w: Float, h: Float): Pair<Int, Float> =
            (1..5).map { it to min(min(w / ((hearts + it - 1) / it), h / it), 56f) }.reduce { best, one -> if (one.second > best.second + .5f) one else best }

        const val SHIP = 9
        const val HOVERCRAFT = 10

        /** The face of a person, or the picture of a vehicle, by the game's number for it. */
        fun faceOf(who: Int): Int = when (who) {
            0 -> 0x121
            1 -> 0x120
            8 -> 0x122
            SHIP -> 0x127
            HOVERCRAFT -> 0x123
            else -> 0
        }

        val LETTERS = Sheet(
            "letters", "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.,:-/!?'&\"()\u00ef\u00e9", 16, 64, 96, shaped = true, gap = 7, space = 22, loose = true,
        )
        val HEADLINE = Sheet("headline", "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.:-/!?'\"", 16, 112, 144, shaped = true, gap = 12, space = 44)
    }
}
