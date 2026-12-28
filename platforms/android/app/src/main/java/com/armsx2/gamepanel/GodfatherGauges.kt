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
 * The Godfather: the city with the families' places and all other marks, which the game has only in its menu, as that menu looks. Beside
 * it are the money, health and respect, what he carries and what there is to do, and below it the five families, each with the level of its
 * vendetta. The pictures and the lettering are the game's.
 */
internal class GodfatherGauges : GameGauges() {
    /** A part of the game's sheets, from the left, the top, to the right and the bottom. */
    private class Cut(val x: Int, val y: Int, val x2: Int, val y2: Int, val from: String = "signs") {
        val w = (x2 - x).toFloat()
        val h = (y2 - y).toFloat()
    }

    /** What the map marks: its place in pixels of the map, which part of the sheet it is, and its colour. */
    private class Mark(val x: Float, val y: Float, cut: Int, val color: Int) {
        val cut = Cut(cut ushr 24, cut shr 16 and 0xff, (cut ushr 24) + (cut shr 8 and 0xff), (cut shr 16 and 0xff) + (cut and 0xff))
    }

    override val mapColumns: Int get() = 8
    override val changing: Int get() = TEXTS_AND_PLACES
    override fun painted(v: GamePanelFrame): Int = v[Field.Words]
    override val bar = BarColours(BLACK, PALE, BRIGHT)

    /** Whether the map is as near as in the game's menu, and whether the list has the weapons although there is something to do. */
    private var near = false
    private var armed = false

    /** In a building the game's small map has its rooms, which this one does not have. */
    private var indoors = false
    private val turn = MapTurn()

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        indoors = v[Field.Indoors] != 0
        turn.sample(v)
        return false
    }

    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Health, Item.Money, Item.Weapon, Item.Ammunition) + if (pictures.hasStreets && !indoors) setOf(Item.Map) else emptySet()

    // ---- What comes from memory ----

    private var textsFrom: FloatArray? = null
    private var lines = emptyList<String>()
    private var placesFrom: FloatArray? = null
    private var venues = emptyList<Mark>()

    private fun read(pictures: Pictures) {
        val texts = pictures.numbers("texts")
        if (texts !== textsFrom) {
            textsFrom = texts
            lines = List((texts?.size ?: 0) / LINE) { row ->
                String(CharArray(LINE * 4) { (texts!![row * LINE + it / 4].toRawBits() ushr it % 4 * 8 and 0xff).toChar() }).substringBefore('\u0000').trim()
            }
        }
        val marks = pictures.numbers("places")
        if (marks !== placesFrom) {
            placesFrom = marks
            // The first one says nothing.
            venues = List(((marks?.size ?: 0) / 4 - 1).coerceAtLeast(0)) {
                val at = it * 4 + 4
                Mark(marks!![at], marks[at + 1], marks[at + 2].toRawBits(), marks[at + 3].toRawBits())
            }
        }
    }

    private fun line(i: Int) = lines.getOrElse(i) { "" }

    // ---- Small helpers ----

    private fun Pen.cut(c: Cut, x: Float, y: Float, w: Float, h: Float, color: Int = 0) =
        pictures.part(canvas, c.from, c.x, c.y, c.x2, c.y2, x, y, w, h, color)

    /** Writes in the game's letters, on the baseline [y], with capitals of the height [h]. Returns how wide it is. */
    private fun Pen.write(
        s: String, x: Float, y: Float, h: Float, color: Int = PALE, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
        title: Boolean = false,
    ): Float {
        val text = if (title) s.uppercase(Locale.US) else s
        val sheet = if (title) HEADLINE else LETTERS
        val wide = pictures.width(sheet, text)
        if (wide > 0) {
            val k = h / if (title) 40f else 56f
            val slim = min(1f, room / (wide * k))
            val w = wide * k * slim
            val from = if (align == RIGHT) x - w else if (align == CENTER) x - w / 2 else x
            if (pictures.text(canvas, sheet, text, from, y - (if (title) 60f else 76f) * k, sheet.width * k * slim, sheet.height * k, color)) return w
        }
        label(text, x, y, h * 1.38f, color, align, bold = true, width = room)
        return min(room, paint.measureText(text))
    }

    /** The grey frame of the game's menus, with nothing in it. */
    private fun Pen.frame(x: Float, y: Float, w: Float, h: Float, inside: Int = PANEL) {
        box(x, y, w, h, FRAME, 0f)
        box(x + 3, y + 3, w - 6, h - 6, SHADE, 0f)
        box(x + 7, y + 7, w - 14, h - 14, inside, 0f)
    }

    /** A black tab with a title, on the upper edge of a frame. */
    private fun Pen.tab(s: String, x: Float, y: Float, w: Float, color: Int = PALE) {
        box(x, y, w, TAB, BLACK, 0f)
        write(s, x + w / 2, y + 35f, 23f, color, CENTER, w - 30f, title = true)
    }

    // ---- The page ----

    override fun Pen.ground() {
        canvas.drawColor(BLACK)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        read(pictures)
        val from = top + EDGE
        val low = bottom - EDGE
        val families = grow(188f, 226f)
        map(v, EDGE, from, SPLIT - EDGE - GAP / 2, low - families - GAP - from)
        families(v, EDGE, low - families, SPLIT - EDGE - GAP / 2, families)
        val x = SPLIT + GAP / 2
        val w = WIDTH - EDGE - x
        // The script of a mission can take them away.
        val gauges = if (v[Field.Shown] and GAUGES_SHOWN != 0) grow(300f, 330f) else 0f
        if (gauges > 0) gauges(v, x, from, w)
        val gun = grow(136f, 170f)
        weapon(v, x, from + gauges, w, gun)
        list(v, x, from + gauges + gun + GAP, w, low - from - gauges - gun - GAP)
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        frame(x, y, w, h, LAND)
        val inX = x + 7f
        val inY = y + 7f + TAB
        val inW = w - 14f
        val inH = h - 14f - TAB - STRIP
        val px = v[Field.East] / 16f
        val py = v[Field.North] / 16f
        val city = !near && "city" in pictures
        // All of the city, or as near as in the game's menu.
        val k = if (city) min(inW / CITY_WIDTH, inH / CITY_LOW) else NEAR
        // All of it stands still. What is near turns around him like the game's small map.
        val view = if (city) MapView(inX + inW / 2, inY, CITY_WIDTH / 2, 0f, k, 0f) else MapView(inX + inW / 2, inY + inH / 2, px, -py, k, turn.degrees)
        canvas.save()
        canvas.clipRect(inX, inY, inX + inW, inY + inH)
        box(inX, inY, inW, inH, LAND, 0f)
        // The picture of the whole city has a scale of its own.
        if (city) picture("city", view.across(CITY_X, 0f), view.down(0f, -CITY_Y), 512f * CITY_SCALE * k, 384f * CITY_SCALE * k)
        else rotated(view.turn, view.x, view.y) { picture("map", view.x - px * k, view.y - py * k, MAP_WIDTH * k, MAP_HEIGHT * k) }
        val size = if (city) 1.15f else 2f
        fun mark(m: Mark) {
            val at = view.across(m.x, -m.y)
            val down = view.down(m.x, -m.y)
            val half = max(m.cut.w, m.cut.h) * size / 2
            if (at < inX - half || at > inX + inW + half || down < inY - half || down > inY + inH + half) return
            val color = if (m.color == WHITE) 0 else m.color
            // A sign in one colour gets a dark edge, as on the game's map.
            if (color != 0) disc(at, down, m.cut.w * size * .62f, SHADE)
            if (!cut(m.cut, at - m.cut.w * size / 2, down - m.cut.h * size / 2, m.cut.w * size, m.cut.h * size, color)) disc(at, down, 9f, if (color == 0) PALE else color)
        }
        for (m in venues) mark(m)
        for (i in 0 until v[Field.Nearby].coerceIn(0, MARKS)) {
            val at = Field.Points.ordinal + MARKS_AT + i * 3
            mark(Mark((v.values[at] ushr 16) / 16f, (v.values[at] and 0xffff) / 16f, v.values[at + 1], v.values[at + 2]))
        }
        if (!city) northAtEdge(view, inW, inH)
        arrow(view.across(px, -py), view.down(px, -py), v[Field.Facing] + view.turn, if (city) 44f else 60f)
        canvas.restore()
        onTap(x, y, w, h) { near = !near }

        box(inX, y + 7f, inW, TAB, BLACK, 0f)
        write(HOODS[v[Field.Room]] ?: "New York", inX + 16f, y + 42f, 25f, room = w * .56f, title = true)
        label(I18n.get("secondScreen.gauges.tapZoom"), inX + inW - 16f, y + 42f, 28f, FAINT, RIGHT, bold = true, width = w * .36f)
        strip(v, inX, y + h - 7f - STRIP, inW)
    }

    /** The arrow of the game's map, white and black. */
    private fun Pen.arrow(x: Float, y: Float, degrees: Float, tall: Float) = rotated(degrees, x, y) {
        for ((side, color) in listOf(-1f to WHITE, 1f to 0xff202020.toInt())) {
            path.rewind()
            path.moveTo(x, y - tall * .6f)
            path.lineTo(x + side * tall * .36f, y + tall * .4f)
            path.lineTo(x, y + tall * .4f)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
        path.rewind()
        path.moveTo(x, y - tall * .6f)
        path.lineTo(x + tall * .36f, y + tall * .4f)
        path.lineTo(x - tall * .36f, y + tall * .4f)
        path.close()
        stroke(BLACK, 5f)
        canvas.drawPath(path, paint)
    }

    /** What the game has beside its small map: the street or the building, and the badges for what the police think of him. */
    private fun Pen.strip(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        box(x, y, w, STRIP, FRAME, 0f)
        box(x, y, w, 4f, BLACK, 0f)
        val place = line(0)
        val floor = line(1)
        if (place.isNotEmpty()) {
            // The badges take the rest.
            val room = w - 5 * 40f - 38f
            write(place, x + 14f, y + 42f, 27f, BLACK, room = room * if (floor.isEmpty()) 1f else .64f)
            if (floor.isNotEmpty()) write(floor, x + 14f + room, y + 42f, 27f, BLACK, RIGHT, room * .33f)
        }
        for (i in 0 until 5) {
            val at = x + w - 12f - (5 - i) * 40f
            val there = i < v[Field.Heat]
            if (!cut(BADGE, at, y + 11f, 38f, 38f, if (there) 0 else NO_BADGE)) box(at + 6f, y + 16f, 26f, 28f, if (there) RED else NO_BADGE, 0f)
        }
        // How far the police are with him, while they are after him.
        if (v[Field.Chase] >= 0) {
            box(x, y - 26f, w, 26f, BLACK, 0f)
            box(x, y - 20f, w * v[Field.Chase].coerceAtMost(1000) / 1000f, 16f, BRIGHT, 0f)
        }
    }

    // ---- The families ----

    private fun Pen.families(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        frame(x, y, w, h)
        val each = (w - 14f) / FAMILIES.size
        for ((i, family) in FAMILIES.withIndex()) {
            val all = v.values[Field.Points.ordinal + family.at]
            val left = x + 7f + i * each
            val shield = min(h - 88f, (each - 60f) * family.shield.h / family.shield.w)
            val wide = family.shield.w * shield / family.shield.h
            val high = y + 20f + (h - 88f - shield) / 2
            val from = left + (each - wide - 48f) / 2
            cut(family.shield, from, high, wide, shield)
            // The level of its vendetta, of the five that the game has.
            val level = all and 0xff
            val step = (shield - 4f) / LEVELS.size
            for (n in LEVELS.indices)
                box(from + wide + 14f, high + 2f + (LEVELS.size - 1 - n) * step, 34f, step - 4f, if (n <= level) LEVELS[n] else OFF, 0f)
            write(family.name, left + each / 2, y + h - 28f, 25f, if (all shr 8 and 1 != 0) BRIGHT else PALE, CENTER, each - 14f)
        }
    }

    // ---- Himself ----

    /** The game's own gauges, larger: the shield, the money, health with the rank's stripes, and respect with its level. */
    private fun Pen.gauges(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        // One dot of the game's sheet, across and down. The frame reaches from behind the shield to the right edge.
        val k = (w - 96f) / 118f
        val high = 38 * k + 104f
        val shield = high * CREST.w / CREST.h
        val left = x + 96f
        val under = y + 96f
        write("$%,d".format(Locale.US, v[Field.Money]), x + w, y + 66f, 50f, align = RIGHT, room = w - shield - 14f, title = true)
        val most = v[Field.Capacity].coerceAtLeast(1)
        val health = v[Field.Health].toFloat() / most
        val healing = v[Field.Healing].toFloat() / most
        box(left + 20 * k, under + 2 * k, 94 * k, 18 * k, BLACK, 10f)
        val room = 88 * k
        if (healing > health) box(left + 25 * k, under + 3 * k, room * healing, 16 * k, GREEN_BACK, 0f)
        if (health > 0) box(left + 25 * k, under + 3 * k, room * health, 16 * k, if (health <= .25f) RED else GREEN, 0f)
        box(left, under + 21 * k, 114 * k, 14 * k, BLACK, 0f)
        box(left, under + 21 * k, 81 * k * v[Field.Progress] / 1000f, 14 * k, BLUE, 0f)
        if (!pictures.part(canvas, "frames", 0, 0, 118, 38, left, under, 118 * k, 38 * k)) {
            stroke(FRAME, 5f)
            canvas.drawRect(left, under + 2 * k, left + 115 * k, under + 20 * k, paint)
            canvas.drawRect(left, under + 20 * k, left + 115 * k, under + 36 * k, paint)
        }
        write("${v[Field.Level]}", left + 100 * k, under + 28 * k + 15f, 30f, align = CENTER, room = 24 * k, title = true)
                cut(CREST, x, y, shield, high)
        write(RANKS[v[Field.Rank].coerceIn(RANKS.indices)], x, y + high + 42f, 27f, FAINT, room = w * .44f)
        write(line(3), x + w, y + high + 42f, 27f, FAINT, RIGHT, room = w * .52f)
    }

    // ---- What he carries ----

    private fun Pen.weapon(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        frame(x, y, w, h)
        val at = v[Field.Selected]
        val slot = if (at in 0 until WEAPONS) v.values[Field.Points.ordinal + CARRIED_AT + at] else 0
        if (slot == 0) {
            write("Unarmed", x + 24f, y + h / 2 + 16f, 32f, FAINT)
            return
        }
        write(line(2).ifEmpty { line(NAMES + at) }, x + 24f, y + 46f, 28f, room = w - 48f)
        if (slot shr 24 and 1 != 0) {
            val end = write("${v[Field.Clip]}", x + 24f, y + h - 24f, 52f, if (v[Field.Clip] == 0) BRIGHT else PALE)
            write("${v[Field.Reserve]}", x + 24f + end + 28f, y + h - 24f, 36f, FAINT)
        } else if (slot shr 8 and 0xffff > 1) {
            write("${slot shr 8 and 0xffff}", x + 24f, y + h - 24f, 52f)
        }
    }

    /** What there is to do, or without that, and after a tap, what else he carries. */
    private fun Pen.list(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        frame(x, y, w, h)
        val goals = lines.drop(NAMES + WEAPONS).filter { it.length > 1 }
        val rows = y + 7f + TAB
        val room = h - 20f - TAB
        if (goals.isEmpty() || armed) {
            tab("Weapons", x + 7f, y + 7f, w - 14f)
            val all = (0 until WEAPONS).map { it to v.values[Field.Points.ordinal + CARRIED_AT + it] }.filter { it.second != 0 }
            val step = min(room / max(all.size, 1), 58f)
            for ((n, one) in all.withIndex()) {
                val (at, slot) = one
                val base = rows + n * step + step * .5f + 13f
                val held = at == v[Field.Selected]
                val count = slot shr 8 and 0xffff
                val gun = slot shr 24 and 1 != 0
                val end = if (gun || count > 1) write("$count", x + w - 24f, base, 25f, if (held) BRIGHT else PALE, RIGHT) + 20f else 0f
                write(line(NAMES + at), x + 24f, base, 25f, if (held) BRIGHT else PALE, room = w - 48f - end)
            }
        } else {
            tab("Objectives", x + 7f, y + 7f, w - 14f)
            goals(goals, x + 24f, rows, w - 48f, room)
        }
        if (goals.isNotEmpty()) onTap(x, y, w, h) { armed = !armed }
    }

    /** All in the largest letters that let them fit. */
    private fun Pen.goals(goals: List<String>, x: Float, y: Float, w: Float, room: Float) {
        fun wide(s: String, h: Float): Float {
            val wide = pictures.width(LETTERS, s)
            if (wide > 0) return wide * h / 56f
            paint.textSize = h * 1.38f
            return paint.measureText(s)
        }
        var size = 28f
        var rows = emptyList<List<String>>()
        while (true) {
            rows = goals.map { wrapped(it.drop(1), w - 40f) { s -> wide(s, size) } }
            if (size <= 23f || rows.sumOf { it.size } * size * 1.6f + rows.size * 12f <= room) break
            size -= 1f
        }
        var base = y + size + 16f
        for ((i, texts) in rows.withIndex()) {
            val done = goals[i][0] == '+'
            if (done) cut(CHECK, x - 4f, base - 28f, 34f, 34f) else box(x + 4f, base - size * .8f, 16f, 16f, RED, 0f)
            for (text in texts) {
                if (base > y + room) return
                write(text, x + 40f, base, size, if (done) FAINT else PALE, room = w - 40f)
                base += size * 1.6f
            }
            base += 12f
        }
    }

    internal class Family(val name: String, val at: Int, val left: Int)

    private val Family.shield get() = if (at == 0) CREST else Cut(left, 206, left + 34, 254)

    internal companion object {
        const val BLACK = 0xff101010.toInt()
        const val PANEL = 0xff1b1b1b.toInt()
        const val SHADE = 0xff2c2c2c.toInt()
        const val OFF = 0xff3a3a3a.toInt()
        const val FRAME = 0xff9f9f9f.toInt()
        const val NO_BADGE = 0xff7c7c7c.toInt()
        const val PALE = 0xffdcdcdc.toInt()
        const val FAINT = 0xff9a9a9a.toInt()
        const val WHITE = 0xffffffff.toInt()
        const val RED = 0xffa3201f.toInt()
        const val BRIGHT = 0xffe5483f.toInt()
        const val GREEN = 0xff5f7445.toInt()
        const val GREEN_BACK = 0xff36422a.toInt()
        const val BLUE = 0xff5c6baa.toInt()

        /** The ground of the game's map. */
        const val LAND = 0xff3a5047.toInt()

        const val WIDTH = 1280f
        const val EDGE = 14f
        const val GAP = 14f
        const val SPLIT = 800f
        const val TAB = 48f
        const val STRIP = 58f

        /** The map in its own pixels, and where the picture of the whole city lies on it. */
        const val MAP_WIDTH = 2048f
        const val MAP_HEIGHT = 1536f
        const val CITY_SCALE = 4.0637f
        const val CITY_X = 1241.481f - 317.3956f * CITY_SCALE
        const val CITY_Y = 995.125f - 260.199f * CITY_SCALE
        const val CITY_WIDTH = 2030f
        const val CITY_LOW = 1440f
        const val NEAR = 1.7f

        const val LINE = 30
        const val NAMES = 4
        const val WEAPONS = 11
        const val MARKS = 15
        const val CARRIED_AT = 5
        const val MARKS_AT = 16

        /** The bit of Field.Shown for his own gauges. */
        const val GAUGES_SHOWN = 1

        /** The first two of the pictures that come from memory. */
        const val TEXTS_AND_PLACES = (GamePanelNative.DISC_PART shl 1) or (GamePanelNative.DISC_PART shl 2)

        val HOODS = mapOf(0 to "Little Italy", 2 to "Midtown", 6 to "Hell's Kitchen", 7 to "Brooklyn", 9 to "New Jersey")
        val RANKS = listOf("Outsider", "Associate", "Soldier", "Capo", "Underboss", "Don", "Don of NYC")

        /** The levels of a vendetta, in the colours of the game's report. */
        val LEVELS = intArrayOf(0xff4b8032.toInt(), 0xff2f5a15.toInt(), 0xff6a642c.toInt(), 0xff6a2a2a.toInt(), 0xffa43c3c.toInt())

        val FAMILIES = listOf(
            Family("Corleone", 0, 113), Family("Tattaglia", 4, 0), Family("Barzini", 1, 36), Family("Cuneo", 2, 72), Family("Stracci", 3, 108),
        )

        val LETTERS = Sheet(
            "letters", "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.,:;/+-%&'!?()$\"", 16, 56, 96, shaped = true, gap = 6, space = 16,
        )
        val HEADLINE = Sheet("headline", "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.,:/+-%&'!?()$", 16, 80, 80, shaped = true, gap = 7, space = 26)

        private val CREST = Cut(113, 128, 146, 176)
        private val BADGE = Cut(1, 185, 20, 204)
        private val CHECK = Cut(22, 187, 38, 203)

        /** A text in as many lines as it needs, with [measure] for how wide a text is. A word is never cut. */
        fun wrapped(text: String, room: Float, measure: (String) -> Float): List<String> {
            val lines = ArrayList<String>()
            var line = ""
            for (word in text.split(' ').filter { it.isNotEmpty() }) {
                val longer = if (line.isEmpty()) word else "$line $word"
                if (line.isNotEmpty() && measure(longer) > room) {
                    lines += line
                    line = word
                } else {
                    line = longer
                }
            }
            if (line.isNotEmpty()) lines += line
            return lines
        }
    }
}
