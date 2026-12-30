// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.min

/**
 * What the pages of the games with the engine of Champions of Norrath share: the map that the game lays over its picture, as far
 * as it is uncovered, the texts, and the frames and the lettering of the game's menus.
 */
internal abstract class SnowblindGauges : GameGauges() {
    /** The map and the words change while he plays. They are the first two pictures in the game's memory. */
    override val changing: Int get() = GamePanelNative.DISC_PART shl 1 or (GamePanelNative.DISC_PART shl 2)

    override fun painted(v: GamePanelFrame): Int {
        val panel = SnowblindFrame(v)
        return ((panel.area * 31 + panel.uncovered) * 31 + panel.wordCount).let { if (it == 0) 1 else it }
    }

    /** Whether the map shows what is around him, turned as he sees it, instead of all that he knows. */
    protected var near = false
        private set

    // ---- The words ----

    private var from: FloatArray? = null
    private var lines = emptyList<String>()

    /** A row of the picture "words", or nothing. */
    protected fun Pen.word(row: Int): String {
        val words = pictures.numbers("words")
        if (words !== from) {
            from = words
            lines = List((words?.size ?: 0) / LINE) { line ->
                String(CharArray(LINE * 4) { (words!![line * LINE + it / 4].toRawBits() ushr it % 4 * 8 and 0xff).toChar() })
                    .substringBefore('\u0000').trim()
            }
        }
        return lines.getOrElse(row) { "" }
    }

    /**
     * Writes in the game's letters, [size] units from one line to the next and smaller where it would be wider than [room]. [y] is the
     * middle of the line. Returns how wide it is.
     */
    protected fun Pen.write(
        text: String, x: Float, y: Float, size: Float, color: Int = PALE, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
    ): Float {
        val scale = size / LETTERS.height
        val natural = pictures.width(LETTERS, text) * scale
        if (natural > 0) {
            val k = min(1f, room / natural)
            val w = natural * k
            val at = if (align == RIGHT) x - w else if (align == CENTER) x - w / 2 else x
            // The game puts a dark edge around its letters.
            for ((dx, dy) in RIM) pictures.text(canvas, LETTERS, text, at + dx, y - size * .47f + dy, LETTERS.width * scale * k, size, SHADE)
            if (pictures.text(canvas, LETTERS, text, at, y - size * .47f, LETTERS.width * scale * k, size, color)) return w
        }
        label(text, x, y + size * .25f, size * .72f, color, align, width = room)
        return min(room, paint.measureText(text))
    }

    /** How wide a text is in [write]. */
    private fun Pen.wide(text: String, size: Float): Float {
        val width = pictures.width(LETTERS, text) * size / LETTERS.height
        return if (width > 0) width else text.length * size * .42f
    }

    /** Breaks a text into lines, and ends it in the last of [most] when there is more. */
    protected fun Pen.wrapped(text: String, size: Float, room: Float, most: Int): List<String> = wrap(text, most) { wide(it, size) <= room }

    /** The left side of a page: the map with the last quest below it, or all of the quests in an area without a map. */
    protected fun Pen.mapAndQuests(v: GamePanelFrame, from: Float, low: Float, w: Float, gap: Float) {
        if (SnowblindFrame(v).uncovered != 0) {
            val quest = quest(0, w)
            // Before the first quest the map has all of the height.
            val mapLow = if (quest == null) low else low - quest.height - gap
            box(EDGE + 6f, from + 6f, w - 12f, mapLow - from - 12f, 0xe60d0b07.toInt(), 18f)
            map(v, EDGE + 10f, from + 10f, w - 20f, mapLow - from - 20f, 52f)
            title(EDGE + w / 2, from + 2f, 420f)
            rim(EDGE, from, w, mapLow - from)
            if (quest != null) quests(listOf(quest), EDGE, mapLow + gap, w, quest.height)
        } else {
            title(EDGE + w / 2, from + 2f, 420f)
            quests(List(QUESTS) { quest(it, w) }.filterNotNull(), EDGE, from + 78f, w, low - from - 78f)
        }
    }

    private fun Pen.title(x: Float, y: Float, w: Float) {
        val name = word(1)
        if (name.isEmpty()) return
        if (!picture("plate", x - w / 2, y, w, 66f)) box(x - w / 2, y, w, 60f, 0xff33290f.toInt(), 12f)
        write(name, x, y + 33f, 42f, YELLOW, CENTER, w - 70f)
    }

    // ---- The quests ----

    protected class Quest(val name: String, val text: List<String>, val size: Float) {
        val height get() = (text.size + 1.7f) * size
    }

    /** One of his quests, the last one first, or null. */
    protected fun Pen.quest(index: Int, w: Float): Quest? {
        val name = word(QUEST_LINE + 2 * index)
        val size = grow(45f, 50f)
        return if (name.isEmpty()) null else Quest(name, wrapped(word(QUEST_LINE + 2 * index + 1), size, w - 60f, 3), size)
    }

    /** A window with as many of them as it has room for. */
    protected fun Pen.quests(quests: List<Quest>, x: Float, y: Float, w: Float, h: Float) {
        box(x + 6f, y + 6f, w - 12f, h - 12f, 0xb00d0b07.toInt(), 18f)
        rim(x, y, w, h)
        var from = y
        for (quest in quests) {
            if (from + quest.height > y + h + 1f) return
            write(quest.name, x + w / 2, from + quest.size * .85f, quest.size, YELLOW, CENTER, w - 80f)
            for ((i, row) in quest.text.withIndex()) write(row, x + w / 2, from + quest.size * (1.85f + i), quest.size, PALE, CENTER, w - 60f)
            from += quest.height
        }
    }

    // ---- Frames ----

    /** The metal around a window of the game's menus. */
    protected fun Pen.rim(x: Float, y: Float, w: Float, h: Float) {
        val side = 32f * RIM_SCALE
        if ("edge" !in pictures || "side" !in pictures || "corner" !in pictures) {
            stroke(BRONZE, 6f)
            canvas.drawRoundRect(x + 5f, y + 5f, x + w - 5f, y + h - 5f, 18f, 18f, paint)
            return
        }
        for ((mirrorX, mirrorY) in CORNERS) {
            canvas.save()
            canvas.scale(mirrorX, mirrorY, x + w / 2, y + h / 2)
            picture("corner", x, y, side, side)
            if (mirrorX == mirrorY) {
                picture("edge", x + side, y, w - 2 * side, side)
                picture("side", x, y + side, side, h - 2 * side)
            }
            canvas.restore()
        }
    }

    // ---- The map ----

    /** Which part of an area's map the picture "map" shows, in cells. */
    private class Part(val area: Int, val west: Float, val south: Float, val width: Float, val height: Float)

    private fun part(pictures: Pictures): Part? {
        val n = pictures.numbers("map at") ?: return null
        if (n.size < 5 || "map" !in pictures) return null
        fun cells(i: Int) = n[i].toRawBits() / 100f
        return Part(n[0].toRawBits(), cells(1), cells(2), cells(3), cells(4))
    }

    /** One mark on the map: its kind, how clear it is, and its place in cells. */
    class Mark(val kind: Int, val clear: Float, val east: Float, val north: Float)

    fun marks(v: GamePanelFrame): List<Mark> {
        val panel = SnowblindFrame(v)
        return List(panel.nearby.coerceIn(0, SnowblindFrame.MARKS)) {
            Mark(panel.kind(it), panel.clear(it) / 15f, panel.markEast(it) / 16f, panel.markNorth(it) / 16f)
        }
    }

    /** Draws a mark around a place, [size] units large, with [turn] degrees for one that points somewhere on the map. */
    protected abstract fun Pen.mark(mark: Mark, x: Float, y: Float, size: Float, turn: Float)

    /** Draws the map into a window, below a title [above] units high, and lets a tap change what it shows. */
    protected fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float, above: Float) {
        val panel = SnowblindFrame(v)
        val part = part(pictures)?.takeIf { it.area == panel.area && it.width > 0 && it.height > 0 }
        val east = panel.east / 100f
        val north = panel.north / 100f
        canvas.save()
        canvas.clipRect(x, y, x + w, y + h)
        if (part != null) {
            val view =
                if (near) MapView(x + w / 2, y + h / 2, east, north, w / NEAR_CELLS, -panel.view.toFloat())
                else MapView(
                    x + w / 2, y + (h + above) / 2, part.west + part.width / 2, part.south + part.height / 2,
                    min(w / part.width, (h - above) / part.height), 0f,
                )
            rotated(view.turn, view.x, view.y) {
                picture(
                    "map", view.x + (part.west - view.east) * view.k, view.y - (part.south + part.height - view.north) * view.k,
                    part.width * view.k, part.height * view.k,
                )
            }
            val size = if (near) 84f else grow(56f, 62f)
            for (mark in marks(v)) mark(mark, view.across(mark.east, mark.north), view.down(mark.east, mark.north), size, view.turn)
            player(view.across(east, north), view.down(east, north), if (near) 34f else 26f, panel.facing + view.turn, if (near) null else panel.view.toFloat())
        }
        canvas.restore()
        onTap(x, y, w, h) { near = !near }
    }

    /** He is a red arrow on a dark disc, as in the game. A light in front of him says where up is on the game's screen. */
    private fun Pen.player(x: Float, y: Float, size: Float, facing: Float, view: Float?) {
        if (view != null) {
            canvas.save()
            canvas.rotate(view, x, y)
            path.rewind()
            path.moveTo(x, y)
            path.lineTo(x - size * 1.5f, y - size * 3f)
            path.lineTo(x + size * 1.5f, y - size * 3f)
            path.close()
            fill(0x38fff2c0)
            canvas.drawPath(path, paint)
            canvas.restore()
        }
        disc(x, y, size, 0xb0100c08.toInt())
        canvas.save()
        canvas.rotate(facing, x, y)
        path.rewind()
        path.moveTo(x, y - size * .92f)
        path.lineTo(x + size * .6f, y + size * .66f)
        path.lineTo(x, y + size * .34f)
        path.lineTo(x - size * .6f, y + size * .66f)
        path.close()
        fill(0xffe23238.toInt())
        canvas.drawPath(path, paint)
        stroke(0xff3a0808.toInt(), 2.5f)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    // ---- Numbers ----

    /** What is missing to the next level, in the middle of a line, or nothing on the last one. */
    protected fun Pen.toNext(v: GamePanelFrame, x: Float, w: Float, y: Float, size: Float) {
        val panel = SnowblindFrame(v)
        if (panel.experienceCap > 0) write("${grouped(panel.experienceCap - panel.experience)} to next level", x + w / 2, y, size, LEAF, CENTER, w)
    }

    /** The potions of both kinds, and the arrows of one who has a quiver. */
    protected fun Pen.counts(v: GamePanelFrame, x: Float, y: Float, w: Float, icon: Float) {
        val panel = SnowblindFrame(v)
        val counts = listOf("health" to panel.healthPotions, "mana" to panel.manaPotions, "arrows" to panel.reserve).filter { it.second >= 0 }
        for ((i, count) in counts.withIndex()) {
            val at = x + w * i / counts.size
            if (!picture(count.first, at, y, icon, icon)) disc(at + icon / 2, y + icon / 2, icon * .3f, COUNT_COLOURS[i])
            write("${count.second}", at + icon + 2f, y + icon * .54f, 47f, if (count.second == 0) EMBER else PALE, room = w / counts.size - icon - 6f)
        }
    }

    /** The gold, and what everything that he carries weighs. */
    protected fun Pen.purse(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = SnowblindFrame(v)
        val middle = y + h / 2
        pictures.fitted(canvas, "gold", x, middle - h * .58f, h * .86f, h * .96f)
        write(grouped(panel.money), x + h * .9f, middle, h * .84f, YELLOW, room = w * .6f - h * .9f)
        val heavy = panel.burden > panel.burdenCap * 10
        write("${tenths(panel.burden)}/${panel.burdenCap}", x + w, middle, h * .84f, if (heavy) EMBER else PALE, RIGHT, w * .42f)
    }

    /** A number with a comma before every three digits, as these games write them. */
    protected fun grouped(value: Int): String = String.format(java.util.Locale.US, "%,d", value)

    protected fun share(value: Int, of: Int): Float = if (of > 0) (value.toFloat() / of).coerceIn(0f, 1f) else 0f

    protected fun tenths(value: Int): String = "${value / 10}.${value % 10}"

    companion object {
        const val WIDTH = GamePanelFit.WIDTH
        const val EDGE = 14f

        /** Where the right side of a page begins. */
        const val SPLIT = 846f

        /** How many cells of the map the near view is wide. */
        private const val NEAR_CELLS = 34f

        private const val LINE = 50
        const val QUEST_LINE = 4
        const val QUESTS = 4
        private const val RIM_SCALE = 1.7f
        private val CORNERS = listOf(1f to 1f, -1f to 1f, 1f to -1f, -1f to -1f)
        private val RIM = listOf(-2f to 0f, 2f to 0f, 0f to -2f, 0f to 3f)
        private const val SHADE = 0xd0080604.toInt()

        const val PALE = 0xffd9d0b0.toInt()
        const val YELLOW = 0xffece06c.toInt()
        const val BRONZE = 0xff8a7c50.toInt()
        const val EMBER = 0xfff07a48.toInt()
        const val SKY = 0xff8cc4e8.toInt()
        const val LEAF = 0xff8ed060.toInt()
        private val COUNT_COLOURS = listOf(EMBER, SKY, BRONZE)

        /** Breaks a text at its blanks into lines that [fits] says there is room for. A text with more than [most] ends with dots. */
        fun wrap(text: String, most: Int, fits: (String) -> Boolean): List<String> {
            val rows = ArrayList<String>()
            for (word in text.split(' ', '\n').filter { it.isNotEmpty() }) {
                val longer = if (rows.isEmpty()) word else rows.last() + " " + word
                when {
                    rows.isEmpty() -> rows += word
                    fits(longer) -> rows[rows.lastIndex] = longer
                    rows.size < most -> rows += word
                    else -> {
                        while (' ' in rows.last() && !fits(rows.last() + "...")) rows[rows.lastIndex] = rows.last().substringBeforeLast(' ')
                        rows[rows.lastIndex] = rows.last() + "..."
                        return rows
                    }
                }
            }
            return rows
        }

        /** The characters from the blank to the last one of Latin-1, as the reader lays them out. */
        val LETTERS = Sheet(
            "letters", String(CharArray(224) { (32 + it).toChar() }), columns = 16, width = 32, height = 36, shaped = true, gap = 1, space = 8,
        )
    }
}
