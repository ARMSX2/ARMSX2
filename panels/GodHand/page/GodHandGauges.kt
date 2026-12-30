// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.DIM
import com.armsx2.gamepanel.Pen.Companion.GOLD
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * God Hand: the moves the player has put together, by button, and the wheel with what each move costs and the orbs he has.
 * The game shows these only in its menu and while the wheel is open. Above them are the level, health, tension, gold and the
 * radar. The walls, frames and letters are the game's own.
 */
internal class GodHandGauges : GameGauges() {
    /** A picture that is cut out of one of the game's. [soft] is how many of its pixels fade at the edge. */
    private class Cut(val from: String, val x: Int, val y: Int, val w: Int, val h: Int, val soft: Int = 0)

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        for (name in WHOLE) textures[name]?.let { put(name, it) }
        for ((name, cut) in CUTS) textures[cut.from]?.let { put(name, cut(it, cut)) }
        // The upper half of each is the name as it is, and the lower one the same lit.
        for (i in 0 until WHEEL_MOVES) textures["wheel$i"]?.let {
            put("wheel$i", Bitmap.createBitmap(it, 0, 0, LABEL_WIDTH, LABEL_HEIGHT))
            put("lit$i", Bitmap.createBitmap(it, 0, LABEL_HEIGHT, LABEL_WIDTH, LABEL_HEIGHT))
        }
    }

    private fun cut(from: Bitmap, cut: Cut): Bitmap {
        if (cut.soft == 0) return Bitmap.createBitmap(from, cut.x, cut.y, cut.w, cut.h)
        val pixels = IntArray(cut.w * cut.h)
        from.getPixels(pixels, 0, cut.w, cut.x, cut.y, cut.w, cut.h)
        for (i in pixels.indices) {
            val x = i % cut.w
            val y = i / cut.w
            val edge = minOf(minOf(x, cut.w - 1 - x), minOf(y, cut.h - 1 - y), cut.soft)
            pixels[i] = pixels[i] and 0xffffff or ((pixels[i] ushr 24) * edge / cut.soft shl 24)
        }
        return Bitmap.createBitmap(pixels, cut.w, cut.h, Bitmap.Config.ARGB_8888)
    }

    override val bar = BarColours(GROUND, INK, COPPER)

    /** When the readings began, or -1 before that. */
    private var since = -1L

    /** Whether the names of the moves may still be loading, which come with the first of the game's pictures. */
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
    }

    /** What the page has: all of it, only the gauges when there are no names for the moves, or nothing yet. */
    internal enum class Content { Nothing, Gauges, All }

    internal fun content(hasNames: Boolean): Content = if (hasNames) Content.All else if (waiting) Content.Nothing else Content.Gauges

    override fun draws(pictures: Pictures): Set<Item> =
        if (content(NAMES in pictures) == Content.Nothing) emptySet()
        else setOf(Item.Health, Item.Adrenaline, Item.Rank, Item.Magic, Item.Money, Item.Map)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        if (picture("wall", -160f, pick(-180f, -200f), 1600f, pick(1160f, 1200f))) canvas.drawColor(0x99100b08.toInt())
    }

    override fun Pen.draw(v: GamePanelFrame) {
        when (content(NAMES in pictures)) {
            Content.Nothing -> {}
            Content.All -> {
                if (high) {
                    // Here the gold has its place below the gauges.
                    enlarged(1.35f, 20f, 10f, 14f, -100f) { level(v) }
                    enlarged(1.3f, 212f, 22f, 268f, -98f) { gauges(v) }
                    enlarged(1.1f, 1064f, 24f, 990f, 100f) { gold(v[Field.Money]) }
                    enlarged(1.35f, 1266f, 0f, 1268f, -104f) { radar(v) }
                } else {
                    level(v)
                    gauges(v)
                    gold(v[Field.Money])
                    radar(v)
                }
                moves(v)
                wheel(v)
                label("ORBS", FRAME_LEFT + 8f, pick(746f, 854f), pick(32f, 38f), COPPER, bold = true)
                for (i in 0 until v[Field.OrbsCap].coerceAtMost(MOST_ORBS)) orb(FRAME_LEFT + 142f + i * 66f, pick(734f, 840f), pick(28f, 32f), i < v[Field.Orbs])
            }
            Content.Gauges -> {
                enlarged(pick(2.05f, 2.35f), 20f, 10f, 50f, pick(40f, -80f)) { level(v) }
                enlarged(pick(2.05f, 2.3f), 1073f, 0f, pick(840f, 800f), pick(40f, -80f)) { radar(v) }
                enlarged(pick(1.5f, 2.2f), 212f, 0f, 60f, pick(500f, 480f)) { gauges(v) }
                enlarged(1.4f, 960f, 24f, 640f, pick(70f, -40f)) { gold(v[Field.Money]) }
                val y = pick(306f, 230f)
                label("ORBS", 640f, y - 70f, 36f, COPPER, CENTER, bold = true)
                val places = v[Field.OrbsCap].coerceAtMost(MOST_ORBS)
                for (i in 0 until places) {
                    val row = min(places - i / 3 * 3, 3)
                    orb(640f + (i % 3 - (row - 1) / 2f) * 104f, y + i / 3 * 104f, 44f, i < v[Field.Orbs])
                }
            }
        }
    }

    private fun Pen.gauges(v: GamePanelFrame) {
        gauge("HEALTH", 22f, v[Field.Health], v[Field.Capacity], if (v[Field.Health] * 4 <= v[Field.Capacity]) RED else AMBER)
        val out = v[Field.Unleashed] != 0
        val ready = v[Field.Tension] >= v[Field.TensionNeeded]
        val end = gauge("TENSION", 104f, v[Field.Tension], v[Field.TensionCap], if (out || ready) HOT else DULL, v[Field.TensionNeeded])
        if (high) {
            // Beside the caption, as there is no room beside a long meter.
            if (ready && !out) button("r2", 398f, 98f, 30f)
            if (out || ready) label("GOD HAND", if (out) 402f else 434f, 122f, 26f, if (out) HOT else GOLD, bold = true)
            return
        }
        if (out) label("GOD HAND", end + 16f, 157f, 28f, HOT, bold = true)
        if (ready && !out) {
            button("r2", end + 14f, 128f, 38f)
            label("GOD HAND", end + 60f, 157f, 28f, GOLD, bold = true)
        }
    }

    /** The game's emblem: a skull whose colour goes with the level, and around it how far it is to the next one. */
    private fun Pen.level(v: GamePanelFrame) {
        val level = v[Field.Level].coerceIn(1, LEVELS)
        disc(98f, 92f, 70f, Pen.BLACK)
        // It fills from below, up the left side.
        val steps = v[Field.Progress].coerceIn(0, 1000) * ARC / 1000
        for (i in 0 until steps) {
            val turn = (PI * (0.5 + 1.0 * i / ARC)).toFloat()
            val next = (PI * (0.5 + 1.0 * (i + 1) / ARC)).toFloat()
            path.rewind()
            path.moveTo(98f + 70f * cos(turn), 92f + 70f * sin(turn))
            path.lineTo(98f + 70f * cos(next), 92f + 70f * sin(next))
            path.lineTo(98f + 42f * cos(next), 92f + 42f * sin(next))
            path.lineTo(98f + 42f * cos(turn), 92f + 42f * sin(turn))
            path.close()
            fill(VIOLET)
            canvas.drawPath(path, paint)
        }
        if (!picture("ring", 20f, 14f, 172f, 162f)) {
            stroke(BRONZE, 7f)
            canvas.drawCircle(98f, 92f, 73f, paint)
        }
        if (!picture("skull$level", 72f, 48f, 66f, 97f)) disc(98f, 92f, 38f, SKULLS[level - 1])
        if (level == LEVELS) picture("crown", 58f, 10f, 92f, 76f)
        if (level == LEVELS) {
            if (!picture("die", 80f, 104f, 124f, 90f)) label("DIE", 196f, 182f, 52f, RED, RIGHT, bold = true)
        } else if (!pictures.text(canvas, LEVEL, "$level", 146f, 118f, 62f, 62f, 0)) {
            label("$level", 194f, 182f, 64f, PINK, RIGHT, bold = true)
        } else {
            picture("lv", 108f, 150f, 46f, 31f)
        }
    }

    /**
     * A meter in the game's own frame, which is longer the more he can have, as in the game. The game has no number for either
     * and so there is none here. Returns where it ends.
     */
    private fun Pen.gauge(name: String, y: Float, value: Int, most: Int, color: Int, mark: Int = 0): Float {
        val left = 278f
        val room = (most * 1.6f).coerceIn(150f, 340f)
        val top = y + 24f
        label(name, left, y + 20f, 24f, COPPER, bold = true)
        box(left - 2f, top + 14f, room + 4f, 30f, Pen.BLACK, 0f)
        if (value > 0 && most > 0) {
            val w = (room * value / most).coerceIn(3f, room)
            box(left, top + 16f, w, 26f, color, 0f)
            box(left, top + 20f, w, 7f, 0x66ffffff, 0f)
        }
        if (mark in 1 until most) line(left + room * mark / most, top + 14f, left + room * mark / most, top + 44f, INK, 3f)
        if (picture("knob", left - 66f, top, 66f, 52f)) {
            picture("rail", left, top, room, 52f)
            picture("cap", left + room, top, 32f, 52f)
        } else {
            stroke(BRONZE, 4f)
            canvas.drawRoundRect(left - 4f, top + 12f, left + room + 4f, top + 46f, 4f, 4f, paint)
        }
        return left + room + 32f
    }

    private fun Pen.gold(gold: Int) {
        val text = "$gold"
        val cell = 58f
        val width = pictures.width(NUMBERS, text) * cell / NUMBERS.width
        if (width > 0 && pictures.text(canvas, NUMBERS, text, 1012f - width, 24f, cell, cell, 0)) {
            picture("g", 1016f, 24f, 48f, 58f)
        } else {
            label("$text G", 1056f, 72f, 52f, GOLD, RIGHT, bold = true, width = 380f)
        }
    }

    /** As on the game's screen, where he is not quite in the middle and looks up. Its marks are the ones the game has there. */
    private fun Pen.radar(v: GamePanelFrame) {
        val k = 1.78f
        val x = 1168f
        val y = 114f
        if (!picture("scope", x - 53f * k, y - 64f * k, 108f * k, 106f * k)) {
            disc(x, y - 11f * k, 48f * k, BRONZE)
            disc(x, y - 11f * k, 42f * k, 0xff342c2c.toInt())
            path.rewind()
            path.moveTo(x, y)
            path.lineTo(x - 36f * k, y - 34f * k)
            path.lineTo(x + 36f * k, y - 34f * k)
            path.close()
            fill(0x66cbbb70)
            canvas.drawPath(path, paint)
        }
        for (i in 0 until v[Field.Nearby]) {
            val mark = HandMark(v, i)
            if (mark.kind >= HandMark.RIM) {
                triangle(x + mark.right * 43f * k, y - 11f * k - mark.ahead * 43f * k, mark, if (mark.kind == HandMark.RIM) YELLOW else INK)
                continue
            }
            val px = x + mark.right * 38f * k
            val py = y - mark.ahead * 38f * k
            // As small as the game has them they would be lost here.
            val size = if (mark.kind == HandMark.STAR) 26f else 15f
            val color = MARKS[mark.kind.coerceAtMost(MARKS.size - 1)] and 0xffffff or (mark.strength * 255 / HandMark.FULL shl 24)
            val tint = if (mark.strength == HandMark.FULL) 0 else color
            if (!picture("mark${mark.kind}", px - size / 2, py - size / 2, size, size, tint)) disc(px, py, 6f, color)
        }
    }

    private fun Pen.triangle(x: Float, y: Float, mark: HandMark, color: Int) {
        val turn = atan2(-mark.ahead, mark.right)
        path.rewind()
        for (corner in 0..2) {
            val at = turn + corner * 2 * PI.toFloat() / 3
            val reach = if (corner == 0) 13f else 9f
            val cornerX = x + reach * cos(at)
            val cornerY = y + reach * sin(at)
            if (corner == 0) path.moveTo(cornerX, cornerY) else path.lineTo(cornerX, cornerY)
        }
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    private fun Pen.moves(v: GamePanelFrame) {
        enlarged(pick(1f, 1.15f), 22f, 196f, pick(22f, 16f), pick(196f, 166f)) {
            if (!picture("movestitle", 22f, 196f, 262f, 76f)) label("TECHNIQUES", 30f, 254f, 44f, COPPER, bold = true)
        }
        val names = pictures.numbers(NAMES) ?: return
        val chain = (0 until CHAIN).map { v.values[Field.Points.ordinal + it] }.takeWhile { it >= 0 }
        val first = pick(288f, 268f)
        val row = pick(83f, 107f)
        val half = rowHeight / 2
        for ((i, move) in chain.withIndex()) {
            val y = first + i * row
            button("square", 22f, y + half - 21f, 42f)
            plate(74f, y, 292f, rowHeight)
            write(name(names, move), 90f, y, 262f)
            if (i + 1 < chain.size) arrow(43f, y + half + row / 2 + .5f)
        }
        for (i in 0 until BUTTONS.size) {
            val move = v.values[Field.Points.ordinal + CHAIN + i]
            val y = first + i * row
            if (i >= 2) back(384f, y + half)
            button(BUTTONS[i], 424f, y + half - 21f, 42f)
            plate(476f, y, 266f, rowHeight)
            if (move >= 0) write(name(names, move), 490f, y, 240f)
        }
    }

    /** The stick pulled back, together with the button after it. */
    private fun Pen.back(x: Float, y: Float) {
        line(x, y - 13f, x, y + 4f, INK, 6f)
        arrow(x, y + 5f, INK)
        line(x + 17f, y, x + 33f, y, INK, 5f)
        line(x + 25f, y - 8f, x + 25f, y + 8f, INK, 5f)
    }

    private fun Pen.arrow(x: Float, y: Float, color: Int = COPPER) {
        path.rewind()
        path.moveTo(x - 11f, y - 5f)
        path.lineTo(x + 11f, y - 5f)
        path.lineTo(x, y + 7f)
        path.close()
        fill(color)
        canvas.drawPath(path, paint)
    }

    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float) {
        if (picture("plate", x, y, w, h)) return
        box(x, y, w, h, 0xff6b5a4a.toInt(), 6f)
        box(x + 3f, y + 3f, w - 6f, h - 6f, PLATE, 5f)
    }

    /** Text in the middle of a row that starts at [y], in the game's letters. In a high page a long one has two lines. */
    private fun Pen.write(text: String, x: Float, y: Float, width: Float) {
        val natural = pictures.width(LETTERS, text)
        val middle = y + rowHeight / 2
        if (high && natural * 46f / LETTERS.width > width) {
            // Where the longer line is the shortest.
            val cut = text.indices.filter { text[it] == ' ' }.minByOrNull { max(it, text.length - 1 - it) }
            if (cut != null) {
                val lines = listOf(text.take(cut), text.drop(cut + 1))
                val cell = min(45f, width * LETTERS.width / lines.maxOf { pictures.width(LETTERS, it) })
                lines.forEachIndexed { i, line -> pictures.text(canvas, LETTERS, line, x, middle - 1f + (i - 1) * cell * .92f, cell, cell, INK) }
                return
            }
        }
        val cell = if (natural > 0) min(pick(42f, 50f), width * LETTERS.width / natural) else 0f
        if (cell > 0 && pictures.text(canvas, LETTERS, text, x, middle - cell / 2 - 1f, cell, cell, INK)) return
        label(text, x, middle + 10f, pick(28f, 32f), INK, bold = true, width = width)
    }

    private fun Pen.button(name: String, x: Float, y: Float, size: Float) {
        if (picture(name, x, y, size, size)) return
        val r = size / 2
        disc(x + r, y + r, r, 0xff5b5b5b.toInt())
        when (name) {
            "square" -> {
                stroke(PINK, 4f)
                canvas.drawRoundRect(x + r - 10f, y + r - 10f, x + r + 10f, y + r + 10f, 1f, 1f, paint)
            }
            "triangle" -> {
                path.rewind()
                path.moveTo(x + r, y + r - 12f)
                path.lineTo(x + r + 11f, y + r + 8f)
                path.lineTo(x + r - 11f, y + r + 8f)
                path.close()
                stroke(0xff4fe39b.toInt(), 4f)
                canvas.drawPath(path, paint)
            }
            "cross" -> {
                line(x + r - 9f, y + r - 9f, x + r + 9f, y + r + 9f, 0xff7ea6ff.toInt(), 4f)
                line(x + r - 9f, y + r + 9f, x + r + 9f, y + r - 9f, 0xff7ea6ff.toInt(), 4f)
            }
            else -> label(name.uppercase(), x + r, y + r + 7f, 20f, Pen.BLACK, CENTER, bold = true)
        }
    }

    private fun Pen.wheel(v: GamePanelFrame) {
        // What the colours cost is easier to read when it is larger, and the title is so even when it is smaller.
        if (!picture("wheeltitle", 752f, pick(196f, 180f), pick(290f, 246f), pick(78f, 66f))) label("ROULETTE", 768f, pick(254f, 236f), 44f, COPPER, bold = true)
        picture("costs", pick(1062f, 1002f), pick(204f, 160f), pick(200f, 262f), pick(80f, 105f))
        if (!picture("frame", FRAME_LEFT, frameTop, FRAME_WIDTH, 240 * frameScale)) {
            for (i in 0 until PLACES) box(slotX(i), slotY(i), SLOT_WIDTH, slotHeight, PLATE, 6f)
        }
        val names = pictures.numbers(NAMES) ?: return
        val orbs = v[Field.Orbs]
        for (i in 0 until PLACES) {
            val place = v.values[Field.Points.ordinal + WHEEL + i]
            if (place < 0) continue
            val move = place and 0xff
            val cost = place shr 8
            val x = slotX(i)
            val y = slotY(i)
            val chosen = v[Field.Selected] == i
            // What he cannot pay for is grey, and shows how many orbs are missing.
            val short = cost > orbs
            if (chosen && !picture("choice", x - 2f, y - 2f, SLOT_WIDTH + 4f, slotHeight + 4f))
                box(x, y, SLOT_WIDTH, slotHeight, 0xff8a5a10.toInt(), 6f)
            if (short) box(x + 3f, y + 3f, SLOT_WIDTH - 6f, slotHeight - 6f, 0xc00d0a09.toInt(), 6f)
            val color = if (short) GREY else COSTS[(cost - 1).coerceIn(0, 2)]
            // In a high page the orbs are below the name, which has all of the width then.
            if (!picture((if (chosen) "lit" else "wheel") + move, x + pick(2f, 7f), y + pick(9f, 4f), pick(172f, 218f), pick(44f, 55f), if (short) GREY else 0)) {
                label(name(names, MOVES + move), x + 12f, y + pick(40f, 44f), pick(24f, 30f), color, bold = true, width = pick(156f, 208f))
            }
            for (k in 0 until cost) {
                if (high) orb(x + SLOT_WIDTH / 2 + (k - (cost - 1) / 2f) * 24f, y + 69f, 10f, k < orbs)
                else orb(x + SLOT_WIDTH - 17f - (cost - 1 - k) * 17f, y + slotHeight / 2, 8f, k < orbs)
            }
        }
    }

    private fun Pen.orb(x: Float, y: Float, r: Float, full: Boolean) {
        if (picture(if (full) "orb" else "noorb", x - r, y - r, 2 * r, 2 * r)) return
        disc(x, y, r, if (full) 0xffe9b2aa.toInt() else BRONZE)
        disc(x, y, r * .82f, if (full) 0xffb0605c.toInt() else 0xff2c2622.toInt())
        if (full) disc(x - r * .25f, y - r * .25f, r * .35f, INK)
    }

    private fun slotX(i: Int) = FRAME_LEFT + (if (i < PLACES / 2) 8 else 166) * FRAME_SCALE
    private fun Pen.slotY(i: Int) = frameTop + (7.5f + i % (PLACES / 2) * 46.5f) * frameScale

    companion object {
        const val CHAIN = 6
        const val WHEEL = 11
        const val PLACES = 10
        const val LEVELS = 4
        const val MOST_ORBS = 6
        const val MOVES = 114
        private const val WHEEL_MOVES = 31

        /** After this time without their names the page does without the moves. */
        const val WAIT_MS = 4000L
        private const val NAMES = "moves"
        private const val NAME = 6 // numbers of four characters each
        private const val LABEL_WIDTH = 128
        private const val LABEL_HEIGHT = 32
        private const val ARC = 48

        private val Pen.rowHeight get() = pick(64f, 92f)

        /** The frame of the wheel, whose picture is 322 by 240 pixels, and how large one of them is across and down. */
        private const val FRAME_LEFT = 762f
        private val Pen.frameTop get() = pick(288f, 268f)
        private const val FRAME_SCALE = 1.55f
        private val Pen.frameScale get() = pick(FRAME_SCALE, 2.17f)
        private const val FRAME_WIDTH = 322 * FRAME_SCALE
        private const val SLOT_WIDTH = 149 * FRAME_SCALE
        private val Pen.slotHeight get() = 39 * frameScale

        private val BUTTONS = arrayOf("triangle", "cross", "square", "triangle", "cross")

        private val GROUND = 0xff17110d.toInt()
        private val PLATE = 0xff2a2522.toInt()
        private val COPPER = 0xffe08a4a.toInt()
        private val BRONZE = 0xff8a745c.toInt()
        private val AMBER = 0xfff0b43c.toInt()
        private val RED = 0xffe5402c.toInt()
        private val HOT = 0xffff9a5e.toInt()
        private val DULL = 0xff96485a.toInt()
        private val VIOLET = 0xff5a57b8.toInt()
        private val PINK = 0xffe070c8.toInt()
        private val YELLOW = 0xffffe24a.toInt()
        private val GREY = 0xff8f8780.toInt()
        private val SKULLS = intArrayOf(0xff52c43a.toInt(), 0xff3f7fe0.toInt(), 0xffd05050.toInt(), 0xffc8c8c8.toInt())

        /** The colours of the marks on the radar, by the game's numbers for them. */
        private val MARKS = intArrayOf(
            0xff4f86f0.toInt(), 0xffffb040.toInt(), 0xffffffff.toInt(), YELLOW, YELLOW, RED, 0xffb060e0.toInt(),
        )

        /** The game's own colours for what costs one, two and three orbs. */
        private val COSTS = intArrayOf(0xfff3d655.toInt(), 0xffb0a4f0.toInt(), 0xfff08a80.toInt())

        private val WHOLE = arrayOf(NAMES, "letters", "numbers", "level")
        private val CUTS = mapOf(
            "wall" to Cut("techniques", 112, 78, 400, 290),
            "movestitle" to Cut("techniques", 13, 14, 212, 62, 8),
            "plate" to Cut("techniques", 143, 450, 160, 32),
            "wheeltitle" to Cut("roulette", 10, 14, 232, 62, 8),
            "costs" to Cut("roulette", 340, 20, 160, 64, 8),
            "frame" to Cut("roulette", 15, 104, 322, 240),
            "choice" to Cut("roulette", 43, 449, 142, 34),
            "ring" to Cut("ring", 0, 0, 80, 75),
            "knob" to Cut("ring", 0, 82, 33, 24),
            "rail" to Cut("ring", 34, 82, 20, 24),
            "cap" to Cut("ring", 113, 82, 15, 24),
            "crown" to Cut("die", 0, 11, 46, 38),
            "die" to Cut("die", 0, 52, 56, 40),
            "circle" to Cut("buttons", 0, 0, 32, 32),
            "triangle" to Cut("buttons", 32, 0, 32, 32),
            "square" to Cut("buttons", 64, 0, 32, 32),
            "cross" to Cut("buttons", 96, 0, 32, 32),
            "r2" to Cut("buttons", 32, 32, 32, 32),
            "skull1" to Cut("skulls", 39, 0, 36, 50),
            "skull2" to Cut("skulls", 79, 0, 36, 50),
            "skull3" to Cut("skulls2", 39, 0, 36, 50),
            "skull4" to Cut("skulls", 0, 0, 36, 50),
            "lv" to Cut("level", 67, 70, 26, 20),
            "g" to Cut("gold", 100, 0, 28, 34),
            "orb" to Cut("orbs", 0, 0, 16, 17),
            "noorb" to Cut("orbs", 16, 17, 15, 14),
            "scope" to Cut("radar", 0, 0, 108, 106),
            "mark0" to Cut("radar", 112, 32, 16, 16),
            "mark1" to Cut("radar", 111, 142, 16, 16),
            "mark2" to Cut("radar", 112, 48, 16, 16),
            "mark3" to Cut("radar", 112, 0, 16, 16),
            "mark5" to Cut("radar", 112, 16, 16, 16),
            "mark6" to Cut("radar", 112, 64, 16, 16),
        )

        private val NUMBERS = Sheet("numbers", "0123456789x:/.-+", 4, 32, 32, shaped = true, gap = 1)
        private val LEVEL = Sheet("level", "0123456789", 4, 32, 32)

        // In the order of the game's own numbers for them, from the first digit on. The rest of the sheet is not used.
        private val LETTERS = Sheet(
            "letters",
            "\u0001".repeat(31) + "-\u0001\u0001\u0001!" + "\u0001".repeat(18) + "0123456789" + String(CharArray(26) { 'A' + it }) +
                String(CharArray(26) { 'a' + it }),
            16, 32, 32, shaped = true, gap = 2, space = 9,
        )

        /** A name out of the game's own [names]: those of the [MOVES] and then those on the wheel. */
        internal fun name(names: FloatArray, move: Int): String {
            if (names.size < (move + 1) * NAME) return ""
            val letters = CharArray(NAME * 4) { (names[move * NAME + it / 4].toRawBits() ushr it % 4 * 8 and 0xff).toChar() }
            return String(letters).substringBefore('\u0000')
        }
    }
}
