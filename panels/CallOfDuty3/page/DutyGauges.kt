// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Shader
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Call of Duty 3. The game's compass, large, with the marks that it has on it now, or all of the map that he drives by. Beside it
 * the goals from the menu, the weapon in hand with its rounds, and the grenades. The game shows most of this for a moment only and
 * then lets it fade.
 */
internal class DutyGauges : GameGauges() {
    override val bar = BarColours(GROUND, INK, GOLD)

    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Weapon, Item.Ammunition, Item.Health) +
            listOf("dial" to Item.Compass, "map" to Item.Map).filter { it.first in pictures }.map { it.second }

    /** Each mission that has a map has its own. */
    override val ofScene: Int get() = GamePanelNative.DISC_PART shl 3
    override fun stays(name: String) = name != "map"

    /** The names and the goals come again when they change. The emulator's side has them as its second picture. */
    override val changing: Int get() = GamePanelNative.DISC_PART shl 2
    override fun painted(v: GamePanelFrame): Int = CallOfDuty3Frame(v).goals

    /** Whether all goals are shown, over the weapon too. */
    private var listed = false

    /** Whether the map is as near as the game has it. */
    private var near = false

    override fun reset() {
        listed = false
        near = false
    }

    private val circle = Path()

    private var from: FloatArray? = null
    private var lines = emptyList<String>()

    private fun read(pictures: Pictures) {
        val rows = pictures.numbers("lines")
        if (rows === from) return
        from = rows
        lines = List((rows?.size ?: 0) / LINE) { row ->
            String(CharArray(LINE * 4) { (rows!![row * LINE + it / 4].toRawBits() ushr it % 4 * 8 and 0xff).toChar() }).substringBefore('\u0000').trimEnd()
        }
    }

    // ---- The ground and the letters ----

    override fun Pen.ground() {
        fill(0xffffffff.toInt())
        paint.shader = LinearGradient(0f, top, 0f, bottom, 0xff2a2c26.toInt(), 0xff11110d.toInt(), Shader.TileMode.CLAMP)
        canvas.drawRect(left, top, right, bottom, paint)
        paint.shader = null
    }

    /** Whether the game's letters are there and have all that [text] needs. */
    private fun Pen.has(font: String, at: FloatArray?, text: String) =
        at != null && at.size >= 7 * 96 && font in pictures && text.all { (it.code - FIRST) * 7 in 0..at.size - 7 }

    private fun wide(at: FloatArray, text: String) = text.sumOf { at[(it.code - FIRST) * 7 + 6].toRawBits() }

    /**
     * Writes in the game's letters: upright ones or, with [title], those of its headings. [y] is the line they stand on and [h] the
     * height of a capital. Returns how wide the text is.
     */
    private fun Pen.write(
        text: String, x: Float, y: Float, h: Float, color: Int = INK, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
        title: Boolean = false,
    ): Float {
        val font = if (title) "title" else "letters"
        val at = pictures.numbers(if (title) "titleAt" else "lettersAt")
        if (!has(font, at, text)) {
            label(text, x, y, h * 1.4f, color, align, bold = title, width = room)
            return min(room, paint.measureText(text))
        }
        val k = h / CAPITAL
        val natural = wide(at!!, text) * k
        val slim = min(1f, room / max(natural, 1f))
        var pen = x - when (align) {
            RIGHT -> natural * slim
            CENTER -> natural * slim / 2
            else -> 0f
        }
        val line = y - (if (title) TITLE_LINE else LETTER_LINE) * k
        for (letter in text) {
            fun of(i: Int) = at[(letter.code - FIRST) * 7 + i].toRawBits()
            if (letter != ' ') {
                pictures.part(
                    canvas, font, of(0), of(1), of(0) + of(2), of(1) + of(3), pen + of(4) * k * slim, line + of(5) * k, of(2) * k * slim, of(3) * k,
                    color,
                )
            }
            pen += of(6) * k * slim
        }
        return natural * slim
    }

    /** How wide [text] would be. */
    private fun Pen.measure(text: String, h: Float): Float {
        val at = pictures.numbers("lettersAt")
        if (has("letters", at, text)) return wide(at!!, text) * h / CAPITAL
        paint.textSize = h * 1.4f
        return paint.measureText(text)
    }

    /** A dark field between two gold rules, like the game's menus. */
    private fun Pen.field(x: Float, y: Float, w: Float, h: Float) {
        box(x, y, w, h, 0x90000000.toInt(), 0f)
        for (at in listOf(y, y + h - 3f)) {
            paint.shader = LinearGradient(x, 0f, x + w, 0f, GOLD, 0x30b89b5a, Shader.TileMode.CLAMP)
            box(x, at, w, 3f, 0xffffffff.toInt(), 0f)
            paint.shader = null
        }
    }

    // ---- The page ----

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = CallOfDuty3Frame(v)
        read(pictures)
        val height = bottom - top - 2 * EDGE
        val under = grow(112f, 236f)
        val side = height - under - GAP
        val y = top + EDGE
        val x = EDGE + side + GAP
        val w = WIDTH - EDGE - x
        val goals = lines.drop(2)
        val tank = panel.vehicle != 0
        // On a seat he has a weapon and no rounds of his own to count, and he neither stands nor lies.
        val seated = !tank && panel.pose == 0
        val rounds = panel.clip >= 0 || panel.reserve >= 0
        val names = lines.take(2).count { it.isNotEmpty() }
        val gun = if (rounds) grow(250f, 300f) else if (names > 0) 40f + names * 44f else 0f
        val thrown = if (panel.grenades >= 0) grow(140f, 170f) else 0f
        val low = if (listed || tank) 0f else (if (gun > 0) gun + GAP else 0f) + if (thrown > 0) thrown + GAP else 0f
        if (panel.radar != 0) {
            val high = if (seated) y + (under + GAP) / 2 else y
            if (panel.radar == BY_MAP) roads(v, EDGE, high, side) else compass(v, EDGE, high, side)
            if (!seated) stand(v, EDGE, y + side + GAP, side, under)
            goals(v, goals, x, y, w, height - low)
        } else {
            // The game has no compass now.
            val foot = if (seated) low else max(low, under + GAP)
            goals(v, goals, EDGE, y, WIDTH - 2 * EDGE, height - foot)
            if (!seated) stand(v, EDGE, bottom - EDGE - foot + GAP, if (low > 0f) side else WIDTH - 2 * EDGE, foot - GAP)
        }
        if (low == 0f) return
        if (gun > 0) weapon(v, x, y + height - low + GAP, w, gun)
        if (thrown > 0) grenades(v, x, bottom - EDGE - thrown, w, thrown)
    }

    /** The compass as the game has it: the dial turns, and what is up is ahead of him. */
    private fun Pen.compass(v: GamePanelFrame, x: Float, y: Float, side: Float) {
        val mx = x + side / 2
        val my = y + side / 2
        // The glass is 110 of the game's units wide, and a goal on its edge is a little over it.
        val k = side / 118f
        val size = GLASS * k
        if ("dial" !in pictures) {
            stroke(0xff6a5c3c.toInt(), 8f)
            canvas.drawCircle(mx, my, size / 2 - 4f, paint)
            return
        }
        pictures.part(canvas, "glass", 0, 0, DIAL, DIAL, mx - size / 2, my - size / 2, size, size)
        canvas.save()
        canvas.rotate(CallOfDuty3Frame(v).facing / 10f, mx, my)
        pictures.part(canvas, "dial", 0, 0, DIAL, DIAL, mx - size / 2, my - size / 2, size, size)
        canvas.restore()

        marks(v, mx, my, k, k, k, 0f)
    }

    /**
     * The marks around the place [mx], [my], turned by [turned]. [k] is the size of the game's unit for their places, [size] for the
     * goals themselves and [arrows] for the others.
     */
    private fun Pen.marks(v: GamePanelFrame, mx: Float, my: Float, k: Float, size: Float, arrows: Float, turned: Float) {
        val angle = Math.toRadians(turned.toDouble())
        val c = cos(angle).toFloat()
        val s = sin(angle).toFloat()
        val panel = CallOfDuty3Frame(v)
        val count = panel.nearby.coerceIn(0, MARKS)
        // In the game's order: friends, goals, foes and tanks.
        for (layer in listOf(FRIEND..FRIEND, GOAL..GOAL_BELOW, FOE..FOE, FRIEND_TANK..FOE_TANK)) {
            for (i in 0 until count) {
                val kind = panel.kind(i)
                if (kind !in layer) continue
                val right = panel.right(i) / 16f * k
                val down = panel.down(i) / 16f * k
                val px = mx + right * c - down * s
                val py = my + right * s + down * c
                val solid = panel.solid(i) / 15f
                if (kind >= GOAL) {
                    val ring = panel.ring(i)
                    if (ring > 0) mark(RING, px, py, 32f * size * panel.angleOrDiameter(i) / 100f, ring / 15f)
                    mark(kind, px, py, 32f * size, solid)
                } else {
                    canvas.save()
                    canvas.rotate(panel.angleOrDiameter(i) + turned, px, py)
                    mark(kind, px, py, 24f * arrows, solid)
                    canvas.restore()
                }
            }
        }
    }

    /**
     * The map of the roads: all of it, with the part in a circle that the game shows, or after a tap that part alone, turned as in
     * the game. The marks are those that the game has in its circle.
     */
    private fun Pen.roads(v: GamePanelFrame, x: Float, y: Float, side: Float) {
        val panel = CallOfDuty3Frame(v)
        val turned = panel.facing / 10f
        val mx = x + side / 2
        val my = y + side / 2
        val radius = if (near) side / 2 - 8f else side * SHOWN
        val whole = radius / SHOWN
        val left = if (near) mx - panel.east / MAP * whole else x
        val high = if (near) my - panel.north / MAP * whole else y
        val px = left + panel.east / MAP * whole
        val py = high + panel.north / MAP * whole
        // The game's circle is 110 of its units wide.
        val k = radius / 55f
        circle.rewind()
        circle.addCircle(px, py, radius, Path.Direction.CW)
        canvas.save()
        if (near) {
            canvas.clipPath(circle)
            canvas.rotate(turned, px, py)
        } else {
            canvas.clipRect(x, y, x + side, y + side)
        }
        if (!pictures.draw(canvas, "map", left, high, whole, whole)) box(x, y, side, side, 0xff3a3830.toInt(), 0f)
        canvas.restore()
        if (!near) {
            stroke(GOLD, 3f)
            canvas.drawRect(x, y, x + side, y + side, paint)
        }
        stroke(0xff14130f.toInt(), 9f)
        canvas.drawCircle(px, py, radius, paint)
        stroke(GOLD, 5f)
        canvas.drawCircle(px, py, radius, paint)
        val arrows = if (near) k else 3f
        marks(v, px, py, k, if (near) k else 1.6f, arrows, if (near) 0f else -turned)
        // He himself, as the game has him there.
        canvas.save()
        if (!near) canvas.rotate(-turned, px, py)
        mark(FRIEND, px, py, if (near) 24f * k else 100f, 1f)
        canvas.restore()
        onTap(x, y, side, side) { near = !near }
    }

    /** While a mark fades it has a single colour. */
    private fun Pen.mark(kind: Int, x: Float, y: Float, size: Float, solid: Float) {
        val color = if (solid >= 1f) 0 else (solid * 255).toInt() shl 24 or if (kind >= GOAL) 0xe0b84c else if (kind % 2 == 0) 0x58c860 else 0xb83028
        pictures.part(canvas, "marks", kind * MARK, 0, (kind + 1) * MARK, MARK, x - size / 2, y - size / 2, size, size, color)
    }

    /** Below the compass how he stands, or how much his tank can still take. */
    private fun Pen.stand(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = CallOfDuty3Frame(v)
        field(x, y, w, h)
        val middle = y + h / 2
        if (panel.vehicle != 0) {
            val size = h * .8f
            mark(FRIEND_TANK, x + 24f + size / 2, middle, size, 1f)
            val left = x + size + 48f
            val wide = w - size - 80f
            val part = panel.condition / 1000f
            box(left, middle - 22f, wide, 44f, 0xff0c0c0a.toInt(), 0f)
            box(left + 4f, middle - 18f, (wide - 8f) * part, 36f, if (part > .3f) INK else LOW, 0f)
            stroke(GOLD, 3f)
            canvas.drawRect(left, middle - 22f, left + wide, middle + 22f, paint)
            return
        }
        val step = w / 3
        for (pose in 0 until 3) {
            val now = panel.pose == pose + 1
            val size = min(h - 8f, step)
            pictures.part(
                canvas, "poses", pose * POSE, 0, (pose + 1) * POSE, POSE, x + step * (pose + .5f) - size / 2, middle - size / 2, size, size,
                if (now) INK else 0x30d8d4bc,
            )
        }
    }

    /** The goals as the game lists them. When not all have room, those that are done wait until a tap asks for them. */
    private fun Pen.goals(v: GamePanelFrame, all: List<String>, x: Float, y: Float, w: Float, h: Float) {
        field(x, y, w, h)
        write("Mission Objectives", x + 18f, y + 52f, 32f, GOLD, room = w - 118f, title = true)
        if (all.isEmpty()) return
        fun state(i: Int) = CallOfDuty3Frame(v).goalState(i and 15)
        fun inset(i: Int) = if (all[i].startsWith('\t')) 34f else 0f
        val open = all.indices.filter { state(it) != DONE }

        val area = h - 88f
        var size = if (w > 800f) 32f else 25f
        fun high(row: Pair<Int, List<String>>) = row.second.size * size * 1.6f + size * .5f
        fun rows(of: List<Int>) = of.map { i -> i to wrapped(all[i].trimStart('\t'), w - 84f - inset(i)) { measure(it, size) } }
        fun fits(rows: List<Pair<Int, List<String>>>) = rows.sumOf { high(it).toDouble() } <= area
        var shown = rows(all.indices.toList())
        val waits = !listed && !fits(shown)
        if (waits) shown = rows(open.ifEmpty { listOf(all.lastIndex) })
        while (!fits(shown) && size > 23f) {
            size -= 1f
            shown = rows(shown.map { it.first })
        }
        // The last ones are what he has to do now.
        while (shown.size > 1 && !fits(shown)) shown = shown.drop(1)

        var at = y + 74f
        for (row in shown) {
            val (i, texts) = row
            val left = x + 18f + inset(i)
            val box = size * 1.3f
            val line = at + size * 1.45f
            val cell = max(0, state(i) - 1)
            if (!pictures.part(canvas, "boxes", cell * BOX, 0, (cell + 1) * BOX, BOX, left, line - size * 1.15f, box, box)) {
                stroke(if (cell == 0) GOLD else DIM, 3f)
                canvas.drawRect(left, line - size * 1.1f, left + box, line + size * .2f, paint)
            }
            for ((n, text) in texts.withIndex()) {
                write(text, left + box + 12f, line + n * size * 1.6f, size, if (state(i) == DONE) DIM else INK, room = x + w - left - box - 24f)
            }
            at += high(row)
        }
        if (open.size < all.size) write("${all.size - open.size}/${all.size}", x + w - 18f, y + 52f, 24f, DIM, RIGHT)
        if (waits || listed) onTap(x, y, w, h) { listed = !listed }
    }

    /** The weapon in hand with its rounds on the game's own plate, and the name of the other one. */
    private fun Pen.weapon(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = CallOfDuty3Frame(v)
        field(x, y, w, h)
        val other = lines.getOrElse(1) { "" }
        write(lines.getOrElse(0) { "" }, x + 18f, y + 52f, 34f, GOLD, room = w - 36f, title = true)
        val clip = panel.clip
        val total = panel.reserve
        val low = h - if (other.isEmpty()) 18f else 62f
        if (clip >= 0 || total >= 0) {
            val high = low - 72f
            val wide = min(w - 36f, high * 4.6f)
            val left = x + (w - wide) / 2
            if (!pictures.part(canvas, "plate", 0, 0, PLATE, PLATE / 4, left, y + 72f, wide, high)) {
                stroke(GOLD, 3f)
                canvas.drawRect(left, y + 72f, left + wide, y + 72f + high, paint)
            }
            val size = high * .52f
            val line = y + 72f + high / 2 + size / 2
            if (clip >= 0) write("$clip", left + wide * .25f, line, size, if (clip <= panel.magazine * .2f) LOW else INK, CENTER, wide * .4f)
            if (total >= 0) {
                val middle = if (clip >= 0) .73f else .5f
                write("$total", left + wide * middle, line, size, if (total <= panel.magazine) LOW else INK, CENTER, wide * .4f)
            }
        }
        if (other.isNotEmpty()) write(other, x + w - 18f, y + h - 20f, 26f, DIM, RIGHT, w - 36f, title = true)
    }

    private fun Pen.grenades(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = CallOfDuty3Frame(v)
        field(x, y, w, h)
        for ((i, count) in listOf(panel.special, panel.grenades).withIndex()) {
            val left = x + w * (.07f + .48f * i)
            val cell = if (i == 0) 2 else panel.kit.coerceIn(0, 1)
            val high = h - 22f
            pictures.part(
                canvas, "grenades", cell * GRENADE, 0, (cell + 1) * GRENADE, GRENADE * 2, left, y + 11f, high / 2, high, if (count > 0) 0 else 0x60ffffff,
            )
            val color = if (count == 0) DIM else if (count == 1) LOW else INK
            write("x$count", left + high / 2 + 16f, y + h / 2 + 20f, 40f, color, room = w * .45f - high / 2 - 16f)
        }
    }

    companion object {
        /** A text in as many lines as it needs, with [measure] for how wide a text is. A word is never cut. */
        fun wrapped(text: String, room: Float, measure: (String) -> Float): List<String> {
            val rows = ArrayList<String>()
            var row = ""
            for (word in text.split(' ')) {
                val longer = if (row.isEmpty()) word else "$row $word"
                if (row.isNotEmpty() && measure(longer) > room) {
                    rows += row
                    row = word
                } else {
                    row = longer
                }
            }
            return rows + row
        }

        const val WIDTH = 1280f

        const val BY_MAP = 2 // of Radar
        const val MAP = 65536f // DUTY_MAP
        const val SHOWN = .1f // of the map's width is the radius of the part that the game shows
        const val EDGE = 16f
        const val GAP = 16f

        const val GROUND = 0xff1c1d18.toInt()
        const val INK = 0xffd8d4bc.toInt()
        const val GOLD = 0xffb89b5a.toInt()
        const val DIM = 0xff8a866f.toInt()
        const val LOW = 0xffc84a3c.toInt()

        const val LINE = 24 // numbers of a text
        const val FIRST = 32
        const val CAPITAL = 28f // of the pictures of both fonts
        const val TITLE_LINE = 29f // from their upper edge to the line
        const val LETTER_LINE = 31f

        const val DIAL = 128
        const val GLASS = 110f
        const val MARK = 32
        const val MARKS = 32
        const val POSE = 64
        const val BOX = 16
        const val PLATE = 128
        const val GRENADE = 32

        // DutyMark
        const val FRIEND = 0
        const val FOE = 1
        const val FRIEND_TANK = 2
        const val FOE_TANK = 3
        const val GOAL = 4
        const val GOAL_BELOW = 6
        const val RING = 7

        const val DONE = 2
    }
}
