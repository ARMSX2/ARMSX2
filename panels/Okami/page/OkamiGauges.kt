// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Paint
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.floor
import kotlin.math.max
import kotlin.math.min

/**
 * Okami: the painted map of the place, which the game has only in a menu, with the techniques of the brush and how each is
 * drawn, what there is to do, the divine instruments and the gauges. The paper, the pictures and the lettering are the game's.
 */
internal class OkamiGauges : GameGauges() {
    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override fun stays(name: String): Boolean = !(name == "map" || name == "area" || name == "ways" || name.startsWith("floor") || name.startsWith("line"))

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        putAll(textures)
        textures["strokes"]?.let { put("strokes", inked(it)) }
        // The part of a dungeon that the wolf is in has another colour, which is multiplied with the picture's own.
        for (i in 0 until PARTS) textures["floor$i"]?.let { put("here$i", dyed(it, 0xa06c6c)) }
    }

    /** The strokes are painted on white. Here they are only the ink, for the page has a paper of its own. */
    private fun inked(from: Bitmap): Bitmap {
        val pixels = IntArray(from.width * from.height)
        from.getPixels(pixels, 0, from.width, 0, 0, from.width, from.height)
        for (i in pixels.indices) {
            val p = pixels[i]
            val parts = intArrayOf(p ushr 16 and 0xff, p ushr 8 and 0xff, p and 0xff)
            val alpha = 255 - parts.min()
            var ink = min(alpha, p ushr 24) shl 24
            if (alpha > 0) for ((n, part) in parts.withIndex()) ink = ink or ((part - 255 + alpha) * 255 / alpha shl 16 - 8 * n)
            pixels[i] = ink
        }
        return Bitmap.createBitmap(pixels, from.width, from.height, Bitmap.Config.ARGB_8888)
    }

    /** The picture's own colours multiplied with another one, as the game does it: 0x80 leaves them as they are. */
    private fun dyed(from: Bitmap, color: Int): Bitmap {
        val pixels = IntArray(from.width * from.height)
        from.getPixels(pixels, 0, from.width, 0, 0, from.width, from.height)
        for (i in pixels.indices) {
            var p = pixels[i] and (0xff shl 24)
            for (bit in intArrayOf(16, 8, 0)) p = p or (min(255, (pixels[i] ushr bit and 0xff) * (color ushr bit and 0xff) / 0x80) shl bit)
            pixels[i] = p
        }
        return Bitmap.createBitmap(pixels, from.width, from.height, Bitmap.Config.ARGB_8888)
    }

    override val bar = BarColours(PAPER, INK, 0xffa41c0c.toInt())

    override fun draws(pictures: Pictures): Set<Item> = setOf(Item.Health, Item.Magic, Item.Stamina, Item.Money, Item.HeroPoints)

    // ---- What a finger has chosen ----

    /** What has the room of the map: nothing else, how a technique is drawn, or what there is to do. */
    private enum class Over { Nothing, Lesson, Journal }

    private var over = Over.Nothing

    /** Whether the map shows what is around the wolf instead of all of the place. */
    private var near = false

    /** The technique whose lesson is open, and the goal whose text is, with the part of it that is there now. */
    private var lesson = 0
    private var goal = 0
    private var part = 0

    // ---- The texts ----

    private var namesFrom: FloatArray? = null
    private var names = emptyList<String>()
    private var goalsFrom: FloatArray? = null
    private var goals = emptyList<Pair<String, String>>()
    private var areaFrom: FloatArray? = null
    private var area = emptyList<Part>()

    /** One part of a map: its middle in the world, its size, and in its picture's pixels the edges of what is in it. */
    private class Part(n: FloatArray, at: Int) {
        val w = n[at + 2]
        val h = n[at + 3]
        val unit = n[at + 4].coerceAtLeast(1f)
        val number = n[at + 5].toInt()
        val seen = n[at + 6].toInt()

        /** Where its picture begins, in pixels from the middle of the world. */
        val x = n[at] / unit - w / 2
        val y = n[at + 1] / unit - h / 2
        val left = x + n[at + 7]
        val top = y + n[at + 8]
        val right = x + n[at + 9]
        val bottom = y + n[at + 10]
    }

    private fun text(from: FloatArray, at: Int, size: Int): String = buildString {
        for (i in at until at + size) for (bit in intArrayOf(0, 8, 16)) append((from[i].toInt() ushr bit and 0xff).toChar())
    }.substringBefore('\u0000').trim()

    private fun read(pictures: Pictures) {
        val n = pictures.numbers("names")
        if (n !== namesFrom) {
            namesFrom = n
            names = List((n?.size ?: 0) / NAME) { text(n!!, it * NAME, NAME) }
        }
        val g = pictures.numbers("goals")
        if (g !== goalsFrom) {
            goalsFrom = g
            goals = List((g?.size ?: 0) / (NAME + TEXT)) { text(g!!, it * (NAME + TEXT), NAME) to text(g, it * (NAME + TEXT) + NAME, TEXT) }
        }
        val a = pictures.numbers("area")
        if (a !== areaFrom) {
            areaFrom = a
            area = List((a?.size ?: 0) / PART) { Part(a!!, it * PART) }
        }
    }

    // ---- The page ----

    override fun Pen.ground() {
        fill(PAPER)
        canvas.drawRect(left, top - 80f, right, bottom, paint)
        var y = top - 80f
        while (y < bottom) {
            var x = left
            while (x < right) {
                picture("paper", x, y, 256f, 256f)
                x += 256f
            }
            y += 256f
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        read(pictures)
        val head = grow(150f, 176f)
        gauges(v, top + 4f, head - 8f)
        val from = top + head
        val foot = grow(112f, 124f)
        val rows = (min(4, v[Field.Goals]) + 1) / 2
        val journal = if (rows > 1) grow(104f, 112f) else grow(62f, 66f)
        val mapHeight = bottom - foot - journal - 12f - from
        when (over) {
            Over.Lesson -> lesson(v, EDGE, from, SPLIT - EDGE, mapHeight)
            Over.Journal -> journal(v, EDGE, from, SPLIT - EDGE, mapHeight)
            Over.Nothing -> map(v, EDGE, from, SPLIT - EDGE, mapHeight)
        }
        goals(v, EDGE, from + mapHeight + 6f, SPLIT - EDGE, journal)
        instruments(v, EDGE, bottom - foot, SPLIT - EDGE, foot - 6f)
        techniques(v, SPLIT + 16f, from, WIDTH - EDGE - SPLIT - 16f, bottom - from - 6f)
    }

    // ---- The lettering ----

    /** Writes in the game's letters, or its brushed [digits]. [y] is the middle of the line, and [h] the height of a capital. */
    private fun Pen.write(
        text: String, x: Float, y: Float, h: Float, color: Int = INK, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
        digits: Boolean = false,
    ): Float {
        val sheet = if (digits) DIGITS else LETTERS
        val scale = h / if (digits) DIGIT_CAPITAL else CAPITAL
        val natural = pictures.width(sheet, text) * scale
        if (natural > 0) {
            val k = min(1f, room / natural)
            val w = natural * k
            val at = when (align) {
                RIGHT -> x - w
                CENTER -> x - w / 2
                else -> x
            }
            val middle = if (digits) DIGIT_MIDDLE else MIDDLE
            if (pictures.text(canvas, sheet, text, at, y - middle * scale, sheet.width * scale * k, sheet.height * scale, color)) return w
        }
        label(text, x, y + h * .5f, h * 1.36f, color, align, bold = true, width = room)
        return min(room, paint.measureText(text))
    }

    /** The lines of a text in this width, with capitals of [h]. */
    private fun Pen.lines(text: String, w: Float, h: Float): List<String> = buildList {
        val scale = h / CAPITAL
        var line = ""
        for (word in text.split(' ', '\n').filter { it.isNotEmpty() }) {
            val longer = if (line.isEmpty()) word else "$line $word"
            val width = pictures.width(LETTERS, longer).let { if (it > 0) it * scale else longer.length * h * .72f }
            if (width > w && line.isNotEmpty()) {
                add(line)
                line = word
            } else line = longer
        }
        if (line.isNotEmpty()) add(line)
    }

    // ---- The gauges ----

    /** One of the things that a gauge has several of, filled from below: [full] goes from 0 to 1. */
    private fun Pen.filled(name: String, x: Float, y: Float, size: Float, full: Float, color: Int = 0, plain: Int = INK) {
        if (!picture(name, x, y, size, size, EMPTY)) disc(x + size / 2, y + size / 2, size * .4f, EMPTY)
        if (full <= 0f) return
        canvas.save()
        canvas.clipRect(x, y + size * (1 - full), x + size, y + size)
        if (!picture(name, x, y, size, size, color)) disc(x + size / 2, y + size / 2, size * .4f, plain)
        canvas.restore()
    }

    /** Calls [draw] for each of them, with its place, its size and how full it is. Returns where the row ends. */
    private fun row(value: Int, most: Int, each: Int, x: Float, w: Float, h: Float, draw: (x: Float, size: Float, full: Float) -> Unit): Float {
        val count = ((most + each - 1) / each).coerceIn(0, MOST_POTS)
        val size = min(h, w / count.coerceAtLeast(1))
        for (i in 0 until count) draw(x + i * size, size, ((value - i * each) / each.toFloat()).coerceIn(0f, 1f))
        return x + count * size
    }

    private fun Pen.gauges(v: GamePanelFrame, y: Float, h: Float) {
        val half = h / 2
        row(v[Field.Health], v[Field.Capacity], SUN, EDGE, SPLIT - EDGE - 12f, half) { at, size, full ->
            filled("sun", at, y + (half - size) / 2, size, full, plain = VERMILION)
        }
        val middle = y + half * 1.5f
        // The game has another pot for the artifact that fills it by itself.
        val pot = if ((0 until IN_USE).any { v[Field.Weapons] ushr it * 8 and 0xff == GOLDEN_POT }) "goldpot" else "inkpot"
        val inkEnd = row(v[Field.Magic], v[Field.MagicCap], INK_POT, EDGE, 470f, half) { at, size, full ->
            filled("gourd", at, middle - size / 2, size, full, INK)
            picture(pot, at, middle - size / 2, size, size)
        }
        // What the wolf has eaten. The game has a number for the pouch that comes after the full ones.
        val eyes = row(v[Field.Stamina], v[Field.StaminaCap], POUCH, inkEnd + 30f, 190f, half) { at, size, full ->
            filled("eye", at, middle - size / 2, size, full, plain = OCHRE)
        }
        if (v[Field.StaminaCap] > 0) write("${if (v[Field.Stamina] > 0) (v[Field.Stamina] - 1) % POUCH + 1 else 0}", eyes + 10f, middle, half * .42f, room = SPLIT - eyes - 20f, digits = true)

        val x = SPLIT + 16f
        val w = WIDTH - EDGE - x
        val digit = half * .5f
        val yen = if (pictures.part(canvas, "yen", 0, 0, 32, 32, x, y + half / 2 - half * .4f, half * .7f, half * .8f, INK)) half * .74f else write("Yen", x, y + half / 2, 20f) + 12f
        // Demon fangs, the money of some traders, at the right edge.
        val fangs = write("${v[Field.Special]}", x + w, y + half / 2, digit, align = RIGHT, room = w * .24f, digits = true)
        val fang = half * .66f
        picture("fang", x + w - fangs - fang - 4f, y + (half - fang) / 2, fang, fang)
        write("${v[Field.Money]}", x + yen, y + half / 2, digit, room = w - yen - fangs - fang - 22f, digits = true)
        val praise = if (picture("praise", x - 6f, middle - half * .46f, half * .92f, half * .92f)) half * .96f else write("Praise", x, middle, 20f) + 12f
        write("${v[Field.Experience]}", x + praise, middle, digit, room = w / 2 - max(praise, half), digits = true)
        val beads = write("${v[Field.Orbs]}/${v[Field.OrbsCap]}", x + w, middle, digit, align = RIGHT, room = w / 2 - half, digits = true)
        pictures.cell(canvas, "icons", BEADS, ICON_COLUMNS, 64, 64, x + w - beads - half * .96f, middle - half * .46f, half * .92f, half * .92f)
    }

    // ---- The map ----

    /** A scroll across the page with something written on it. */
    private fun Pen.scroll(text: String, x: Float, y: Float, w: Float, h: Float) {
        val roller = h * .2f
        if (pictures.part(canvas, "scroll", 32, 11, 256, 118, x + roller * .7f, y, w - roller * 1.4f, h)) {
            pictures.part(canvas, "scroll", 5, 2, 26, 127, x, y - h * .06f, roller, h * 1.12f)
            pictures.part(canvas, "scroll", 5, 2, 26, 127, x + w - roller, y - h * .06f, roller, h * 1.12f)
        } else {
            box(x, y, w, h, 0xfff2e6cc.toInt(), 6f)
            stroke(INK, 3f)
            canvas.drawRoundRect(x, y, x + w, y + h, 6f, 6f, paint)
        }
        write(text, x + w / 2, y + h / 2, h * .48f, align = CENTER, room = w - roller * 4)
    }

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val title = grow(52f, 60f)
        scroll(names.getOrNull(ITEMS + v[Field.Chapter] - 1)?.takeIf { v[Field.Chapter] > 0 } ?: "Nippon", x + 90f, y + 3f, w - 180f, title - 6f)
        val from = y + title + 4f
        val high = h - title - 4f
        if (!picture("sheet", x, from, w, high)) box(x, from, w, high, 0xffefe2c6.toInt(), 8f)
        val dungeon = "line0" in pictures
        if (v[Field.Scene] == 0 || area.isEmpty() || !(dungeon || pictures.hasStreets)) {
            // There is nothing to see of a map, or not yet.
            val size = min(w, high) * .8f
            if (!discToCome || "wolfdisc" in pictures) picture("wolfdisc", x + (w - size) / 2, from + (high - size) / 2, size, size)
            return
        }
        onTap(x, from, w, high) { near = !near }
        val inX = x + 14f
        val inY = from + 14f
        val inW = w - 28f
        val inH = high - 28f
        val unit = area[0].unit
        val px = v[Field.East] / unit
        val py = -v[Field.North] / unit
        val left = area.minOf { it.left }
        val top = area.minOf { it.top }
        val right = area.maxOf { it.right }
        val bottom = area.maxOf { it.bottom }
        val whole = min(MOST_SCALE, min(inW / (right - left).coerceAtLeast(1f), inH / (bottom - top).coerceAtLeast(1f)))
        val k = if (near) max(NEAR, whole * 1.6f) else whole
        fun edge(at: Float, room: Float, first: Float, last: Float): Float {
            val seen = room / k
            return if (seen >= last - first) (first + last - seen) / 2 else (at - seen / 2).coerceIn(first, last - seen)
        }
        val here = v[Field.Indoors] == 0
        val winX = edge(if (here) px else (left + right) / 2, inW, left, right)
        val winY = edge(if (here) py else (top + bottom) / 2, inH, top, bottom)
        canvas.save()
        canvas.clipRect(inX, inY, inX + inW, inY + inH)
        if (dungeon) parts(v) { name, part, color -> picture(name, inX + (part.x - winX) * k, inY + (part.y - winY) * k, part.w * k, part.h * k, color) }
        else picture("map", inX + (area[0].x - winX) * k, inY + (area[0].y - winY) * k, area[0].w * k, area[0].h * k)
        if (!dungeon) ways(v, unit, inX, inY, inW, inH) { ax, ay -> inX + (ax - winX) * k to inY + (ay - winY) * k }
        for (i in 0 until v[Field.Nearby].coerceIn(0, MARKS)) {
            val bits = v.values[Field.Points.ordinal + i]
            val at = inX + ((bits shl 4 shr 18) * MARK_UNIT / unit - winX) * k
            val down = inY + ((bits shl 18 shr 18) * MARK_UNIT / unit - winY) * k
            // One close to the edge is drawn whole.
            if (at in inX..inX + inW && down in inY..inY + inH) mark(bits ushr 28, at.coerceIn(inX + RING, inX + inW - RING), down.coerceIn(inY + RING, inY + inH - RING))
        }
        if (here) wolf(inX + (px - winX) * k, inY + (py - winY) * k, v[Field.Facing] - 180f)
        canvas.restore()
        sign(x + w - 78f, from + high - 78f, 60f, plus = !near)
    }

    /** The parts of a dungeon that the wolf has been in, and the lines of all of it once its map is found. */
    private fun parts(v: GamePanelFrame, draw: (String, Part, Int) -> Unit) {
        for ((i, part) in area.withIndex()) {
            val seen = v.values[Field.Points.ordinal + SEEN_AT + (part.seen and 63) / 32] ushr (part.seen and 31) and 1 != 0
            if (seen) draw(if (part.number == v[Field.Room]) "here$i" else "floor$i", part, 0)
        }
        if (v[Field.RoomsShown] != 0) for ((i, part) in area.withIndex()) draw("line$i", part, 0xff2a2018.toInt())
    }

    /** Where the ways out of the place lead to, as far as the wolf has been there. */
    private fun Pen.ways(v: GamePanelFrame, unit: Float, x: Float, y: Float, w: Float, h: Float, place: (Float, Float) -> Pair<Float, Float>) {
        val ways = pictures.numbers("ways") ?: return
        for (at in 0..ways.size - WAY step WAY) {
            val number = ways[at + 1].toInt()
            val name = names.getOrNull(ITEMS + ways[at].toInt()).orEmpty()
            if (name.isEmpty() || v.values[Field.Points.ordinal + BEEN_AT + (number and 63) / 32] ushr (number and 31) and 1 == 0) continue
            val (px, py) = place(ways[at + 2] / unit, ways[at + 3] / unit)
            if (px < x || px > x + w || py < y || py > y + h) continue
            val half = pictures.width(LETTERS, name) * WAY_LETTER / CAPITAL / 2 + 12f
            if (half * 2 > w) continue
            val cx = (px + ways[at + 4] * WAY_OFFSET).coerceIn(x + half, x + w - half)
            val cy = (py + ways[at + 5] * WAY_OFFSET).coerceIn(y + 20f, y + h - 20f)
            box(cx - half, cy - 18f, half * 2, 36f, 0xc8f4e6d0.toInt(), 4f)
            write(name, cx, cy, WAY_LETTER, align = CENTER)
        }
    }

    private fun Pen.mark(kind: Int, x: Float, y: Float) {
        if (kind < 2) {
            // The ring that the game paints around a goal, in red and once it is reached in yellow.
            val color = if (kind == 0) 0xffd8180c.toInt() else 0xffd8b010.toInt()
            if (!pictures.part(canvas, "signs", 0, 0, 32, 32, x - RING, y - RING, RING * 2, RING * 2, color)) {
                stroke(color, 7f)
                canvas.drawCircle(x, y, 24f, paint)
            }
            return
        }
        val name = MARK_PICTURES.getOrElse(kind - 2) { "mirror" }
        val there = if (name == "lock") pictures.part(canvas, name, 0, 0, 32, 32, x - 21f, y - 21f, 42f, 42f) else picture(name, x - 21f, y - 21f, 42f, 42f)
        if (!there) disc(x, y, 14f, OCHRE)
    }

    /** Without a turn it looks towards the lower edge. */
    private fun Pen.wolf(x: Float, y: Float, turn: Float) {
        canvas.save()
        canvas.rotate(turn, x, y)
        if (!picture("wolf", x - 34f, y - 34f, 68f, 68f)) {
            path.rewind()
            path.moveTo(x, y + 28f)
            path.lineTo(x + 20f, y - 20f)
            path.lineTo(x - 20f, y - 20f)
            path.close()
            fill(VERMILION)
            canvas.drawPath(path, paint)
        }
        canvas.restore()
    }

    /** Says that a tap shows more of something, or less. */
    private fun Pen.sign(x: Float, y: Float, size: Float, plus: Boolean) {
        disc(x + size / 2, y + size / 2, size / 2, 0xd9f6ecd6.toInt())
        stroke(INK, 4f)
        canvas.drawCircle(x + size / 2, y + size / 2, size / 2, paint)
        line(x + size * .27f, y + size / 2, x + size * .73f, y + size / 2, VERMILION, 6f)
        if (plus) line(x + size / 2, y + size * .27f, x + size / 2, y + size * .73f, VERMILION, 6f)
    }

    // ---- The techniques ----

    private fun Pen.techniques(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val learnt = (0 until TECHNIQUES).filter { v[Field.Powers] ushr it and 1 != 0 }
        // As long as they are few they are larger.
        val across = if (learnt.size <= 8) 2 else 3
        val cw = floor(w / across)
        val ch = floor(h / max(4, (learnt.size + across - 1) / across))
        for ((place, i) in learnt.withIndex()) {
            val cx = x + place % across * cw
            val cy = y + place / across * ch
            val open = over == Over.Lesson && lesson == i
            box(cx + 3f, cy + 3f, cw - 6f, ch - 6f, if (open) 0x66c83820 else 0x40fff8e8, 10f)
            stroke(if (open) VERMILION else 0x66403020, 3f)
            canvas.drawRoundRect(cx + 3f, cy + 3f, cx + cw - 3f, cy + ch - 3f, 10f, 10f, paint)
            val plate = min((cw - 8f) / 4, grow(46f, 52f))
            val stroke = min(cw - 12f, ch - plate - 12f)
            pictures.cell(canvas, "strokes", i, COLUMNS, 128, 128, cx + (cw - stroke) / 2, cy + 6f, stroke, stroke)
            if (!pictures.cell(canvas, "plates", i, COLUMNS, 128, 32, cx + (cw - plate * 4) / 2, cy + ch - plate - 6f, plate * 4, plate)) {
                val words = TECHNIQUE_NAMES[i].split('|')
                for ((n, word) in words.withIndex())
                    write(word.trim(), cx + cw / 2, cy + ch / 2 + (n - (words.size - 1) / 2f) * 34f, 20f, align = CENTER, room = cw - 12f)
            }
            onTap(cx, cy, cw, ch) {
                over = if (open) Over.Nothing else Over.Lesson
                lesson = i
            }
        }
    }

    private fun Pen.lesson(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        if (v[Field.Powers] ushr lesson and 1 == 0) {
            // The game has been loaded again from before it was learnt.
            over = Over.Nothing
            map(v, x, y, w, h)
            return
        }
        val title = grow(52f, 60f)
        scroll(TECHNIQUE_NAMES[lesson].replace("|", ""), x + 90f, y + 3f, w - 180f, title - 6f)
        val size = min(h - title - 12f, w / 2)
        if (!picture("lesson$lesson", x, y + title + (h - title - size) / 2, w, size)) {
            val side = min(w, h - title) * .8f
            pictures.cell(canvas, "strokes", lesson, COLUMNS, 128, 128, x + (w - side) / 2, y + title + (h - title - side) / 2, side, side)
        }
        onTap(x, y, w, h) { over = Over.Nothing }
    }

    // ---- What there is to do ----

    private fun listed(v: GamePanelFrame): List<Int> =
        List(v[Field.Goals].coerceIn(0, GOALS)) { v.values[Field.Points.ordinal + GOALS_AT + it] }

    private fun title(number: Int): String = goals.getOrNull(number)?.first ?: "Log Book"

    private fun Pen.goals(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val now = listed(v)
        if (now.isEmpty()) return
        box(x, y, w, h - 6f, 0x40fff8e8, 10f)
        stroke(if (over == Over.Journal) VERMILION else 0x66403020, 3f)
        canvas.drawRoundRect(x, y, x + w, y + h - 6f, 10f, 10f, paint)
        // Two to a row, and only one where that is all.
        val row = (h - 6f) / ((min(4, now.size) + 1) / 2)
        for ((i, number) in now.take(4).withIndex()) {
            val half = if (now.size > 1) w / 2 else w
            write(title(number), x + 20f + (i % 2) * half, y + row * (i / 2 + .5f), grow(24f, 26f), room = half - 34f)
        }
        onTap(x, y, w, max(h, 100f)) {
            over = if (over == Over.Journal) Over.Nothing else Over.Journal
            goal = 0
            part = 0
        }
    }

    private fun Pen.journal(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val now = listed(v)
        if (now.isEmpty()) {
            over = Over.Nothing
            map(v, x, y, w, h)
            return
        }
        val open = goal.coerceIn(now.indices)
        if (!picture("sheet", x, y, w, h)) box(x, y, w, h, 0xffefe2c6.toInt(), 8f)
        val title = grow(58f, 66f)
        scroll(title(now[open]), x + 30f, y + 14f, w - 60f, title)
        // Some have more to say than there is room for. A tap goes through all of it, then to the next goal, and then back to the map.
        val step = grow(37f, 42f)
        val from = y + title + 52f
        val room = ((y + h - 40f - from) / step).toInt().coerceAtLeast(1)
        val parts = lines(goals.getOrNull(now[open])?.second.orEmpty(), w - 90f, 22f).chunked(room)
        val here = part.coerceIn(0, max(0, parts.size - 1))
        parts.getOrNull(here)?.forEachIndexed { i, line -> write(line, x + 45f, from + i * step, 22f, room = w - 90f) }
        onTap(x, y, w, h) {
            if (here + 1 < parts.size) part = here + 1
            else if (open + 1 < now.size) {
                goal = open + 1
                part = 0
            } else over = Over.Nothing
        }
        if (now.size > 1 || parts.size > 1) {
            // How far one is through all of it.
            for (i in now.indices) disc(x + w / 2 + (i - (now.size - 1) / 2f) * 30f, y + h - 20f, 8f, if (i == open) VERMILION else EMPTY)
        }
    }

    // ---- The divine instruments ----

    private fun Pen.instruments(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val pair = w * .7f / 2
        for ((i, field) in listOf(Field.Held, Field.Equipped).withIndex()) {
            val number = v[field]
            val at = x + i * pair
            if (number !in 1..INSTRUMENTS) continue
            if (!pictures.cell(canvas, "icons", FIRST_INSTRUMENT + number - 1, ICON_COLUMNS, 64, 64, at, y + (h - 92f) / 2, 92f, 92f))
                disc(at + 46f, y + h / 2, 40f, OCHRE)
            val name = names.getOrNull(FIRST_ITEM + number - 1) ?: INSTRUMENT_KINDS[(number - 1) / 5]
            // The longest have two words that go one below the other.
            val words = name.split(' ')
            if (words.size < 2) write(name, at + 98f, y + h / 2, 22f, room = pair - 104f)
            else {
                write(words.dropLast(1).joinToString(" "), at + 98f, y + h / 2 - 18f, 22f, room = pair - 104f)
                write(words.last(), at + 98f, y + h / 2 + 18f, 22f, room = pair - 104f)
            }
        }
        for (i in 0 until IN_USE) {
            val item = v[Field.Weapons] ushr i * 8 and 0xff
            val icon = ARTIFACTS[item] ?: continue
            val size = w * .1f - 4f
            pictures.cell(canvas, "icons", icon, ICON_COLUMNS, 64, 64, x + w * .7f + i * w * .1f + 2f, y + (h - size) / 2, size, size)
        }
    }

    private companion object {
        const val WIDTH = GamePanelFit.WIDTH.toFloat()
        const val EDGE = 18f

        /** Where the map ends and the techniques begin. */
        const val SPLIT = 806f

        const val PAPER = 0xffe8dcc8.toInt()
        const val INK = 0xff1c1612.toInt()
        const val VERMILION = 0xffc02a18.toInt()
        const val OCHRE = 0xffb88a30.toInt()
        const val EMPTY = 0x38201810

        /** GamePanels.h has these too. */
        const val SUN = 300
        const val INK_POT = 0x3c00
        const val POUCH = 200
        const val TECHNIQUES = 15
        const val IN_USE = 3
        const val MARKS = 16
        const val MARK_UNIT = 4f
        const val SEEN_AT = MARKS
        const val GOALS_AT = SEEN_AT + 2
        const val GOALS = 5
        const val PARTS = 9
        const val ITEMS = 0xd0
        const val NAME = 12
        const val TEXT = 330
        const val PART = 11
        const val RING = 30f
        const val WAY = 6
        const val BEEN_AT = GOALS_AT + GOALS

        /** The names on the map: their letters, and how far from their places they are for a pixel of the game's own. */
        const val WAY_LETTER = 19.5f
        const val WAY_OFFSET = 1.5f
        const val COLUMNS = 5
        const val ICON_COLUMNS = 10

        const val MOST_POTS = 20

        /** The instruments among the items and among the icons, and the icon of the string of beads. */
        const val INSTRUMENTS = 15
        const val FIRST_ITEM = 0x10
        val INSTRUMENT_KINDS = listOf("Reflector", "Rosary", "Glaive")
        const val FIRST_INSTRUMENT = 55
        const val BEADS = 77
        const val GOLDEN_POT = 0x98
        val ARTIFACTS = mapOf(0x9d to 70, 0x9c to 71, 0x0b to 72, 0x95 to 73, 0x96 to 74, 0x97 to 75, 0x98 to 76, 0xcd to 77)

        /** The lock is the left half of its picture. */
        val MARK_PICTURES = listOf("mirror", "greatmirror", "spring", "cat", "lock")

        /** In the order of the game's menu, with the place where a line can end. */
        val TECHNIQUE_NAMES = listOf(
            "Veil| of Mist", "Catwalk", "Thunder|storm", "Blizzard", "Sunrise", "Rejuve|nation", "Power| Slash", "Cherry| Bomb", "Bloom",
            "Water| Lily", "Vine", "Water|spout", "Crescent", "Gale|storm", "Inferno",
        )

        /** Units to a pixel of the map around the wolf, and at most for all of it. */
        const val NEAR = 2.6f
        const val MOST_SCALE = 3.4f

        val LETTERS = Sheet("letters", String(CharArray(96) { ' ' + it }), 16, 40, 40, shaped = true, gap = 2, space = 8)
        const val CAPITAL = 20f
        const val MIDDLE = 23f
        val DIGITS = Sheet("digits", "0123456789/:-+", 8, 16, 32, shaped = true, gap = 1, space = 8)
        const val DIGIT_CAPITAL = 20f
        const val DIGIT_MIDDLE = 16f
    }
}
