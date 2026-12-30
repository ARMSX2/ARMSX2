// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Path
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.max
import kotlin.math.min

/**
 * Onimusha 3: the game's own map with where the hero is and has been, its gauge with the souls, the weapon in hand and the others with
 * the magic in each, the arrows, and the things that he carries. The game has the map, the weapons and the things only in its menus.
 * A tap on the map brings it near, and one on the things goes on to the next ones. The pictures and the lettering are the game's.
 */
internal class SamuraiGauges : GameGauges() {
    /** The numbers of the map, as the emulator's side describes them. */
    private class MapForm(pictures: Pictures) {
        class Room(val x: Float, val y: Float, val across: Float, val down: Float) {
            val floor = Path()
            val outline = Path()
            var left = 512f
            var top = 448f
            var right = 0f
            var bottom = 0f
        }
        class Piece(n: FloatArray, at: Int) {
            val rooms = n[at].toInt()
            val over = n[at + 1] > 0
            val sheet = "sheet${n[at + 2].toInt()}"
            val u = n[at + 3].toInt()
            val v = n[at + 4].toInt()
            val w = n[at + 5].toInt()
            val h = n[at + 6].toInt()
            val x = n[at + 7]
            val y = n[at + 8]
        }

        val rooms: List<Room>
        val pieces: List<Piece>

        init {
            val outlines = pictures.numbers("outlines") ?: NONE
            val floors = pictures.numbers("floors") ?: NONE
            val places = pictures.numbers("rooms") ?: NONE
            rooms = List(places.size / 4) { Room(places[it * 4], places[it * 4 + 1], places[it * 4 + 2], places[it * 4 + 3]) }
            for (i in floors.indices step 7) {
                val floor = rooms.getOrNull(floors[i].toInt())?.floor ?: continue
                floor.moveTo(floors[i + 1], floors[i + 2])
                floor.lineTo(floors[i + 3], floors[i + 4])
                floor.lineTo(floors[i + 5], floors[i + 6])
                floor.close()
            }
            for (i in outlines.indices step 5) {
                val room = rooms.getOrNull(outlines[i].toInt()) ?: continue
                room.outline.moveTo(outlines[i + 1], outlines[i + 2])
                room.outline.lineTo(outlines[i + 3], outlines[i + 4])
                for (end in listOf(1, 3)) {
                    room.left = min(room.left, outlines[i + end])
                    room.right = max(room.right, outlines[i + end])
                    room.top = min(room.top, outlines[i + end + 1])
                    room.bottom = max(room.bottom, outlines[i + end + 1])
                }
            }
            val cuts = pictures.numbers("pieces") ?: NONE
            pieces = List(cuts.size / 9) { Piece(cuts, it * 9) }
        }
    }

    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override val bar = BarColours(GROUND, IVORY, FLAME)
    override fun stays(name: String) = name == "stones" || name == "signs" || name == "bars" || name == "letters" || name == "things" || name == "thingnumbers"

    /** The stone is grey in the picture, and the game gives it the colour of the weapon in hand. */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> {
        val stones = textures["stones"] ?: return textures
        val grey = IntArray(STONE_SIZE * STONE_SIZE)
        stones.getPixels(grey, 0, STONE_SIZE, 184, 44, STONE_SIZE, STONE_SIZE)
        return textures + (ELEMENTS.values.plus(0).associate { "$STONE$it" to STONES[it] } + (VIOLET to CHANGED)).mapValues { (_, color) ->
            fun lit(pixel: Int, shift: Int) = ((pixel ushr shift and 255) * (color ushr shift and 255) / 255) shl shift
            val stone = Bitmap.createBitmap(STONE_SIZE, STONE_SIZE, Bitmap.Config.ARGB_8888)
            stone.setPixels(IntArray(grey.size) { grey[it] and (255 shl 24) or lit(grey[it], 16) or lit(grey[it], 8) or lit(grey[it], 0) }, 0, STONE_SIZE, 0, 0, STONE_SIZE, STONE_SIZE)
            stone
        }
    }

    // ---- What the page keeps ----

    private var near = false
    private var firstThing = 0
    private var menu = false

    /** When the readings began, or -1 before that, and whether the game's pictures may still be loading. They come all together. */
    private var since = -1L
    private var waiting = true

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        if (since < 0) since = now
        val before = waiting
        waiting = now - since < WAIT_MS
        menu = Onimusha3Frame(v).inMenu != 0
        return waiting != before
    }

    override fun reset() {
        since = -1L
        waiting = true
        menu = false
        near = false
        firstThing = 0
    }

    private fun empty(pictures: Pictures) = waiting && "frame" !in pictures

    /** The game's menu shows the same gauge with the same drawing. */
    override fun draws(pictures: Pictures): Set<Item> =
        if (menu || empty(pictures)) emptySet() else setOf(Item.Health, Item.Magic, Item.Energy, Item.Ammunition, Item.Clock)

    private var formOf: Pictures? = null
    private var form: MapForm? = null

    private fun formOf(pictures: Pictures): MapForm {
        val known = form
        if (known != null && formOf === pictures) return known
        formOf = pictures
        return MapForm(pictures).also { form = it }
    }

    // ---- Small helpers ----

    private fun Pen.cut(from: String, x: Int, y: Int, w: Int, h: Int, toX: Float, toY: Float, toW: Float, toH: Float, color: Int = 0) =
        pictures.part(canvas, from, x, y, x + w, y + h, toX, toY, toW, toH, color)

    /** Writes in the game's letters, [h] high, or in the panel's own when they are missing. Returns how wide it is. */
    private fun Pen.write(text: String, x: Float, y: Float, h: Float, color: Int, align: android.graphics.Paint.Align = android.graphics.Paint.Align.LEFT, most: Float = Float.MAX_VALUE): Float {
        val natural = pictures.width(LETTERS, text) * h / LETTERS.height
        val k = if (natural > most) most / natural else 1f
        val wide = natural * k
        val from = if (align == RIGHT) x - wide else if (align == CENTER) x - wide / 2 else x
        if (natural > 0 && pictures.text(canvas, LETTERS, text, from, y + h * (1 - k) / 2, h * k * LETTERS.width / LETTERS.height, h * k, color)) return wide
        label(text, x, y + h * .8f, max(h * .8f, 32f), color, align, bold = true, width = most)
        return text.length * h * .45f
    }

    private fun share(some: Int, all: Int) = if (all > 0) some.coerceIn(0, all).toFloat() / all else 0f

    /** One of the icons in a picture with cells, in the middle of a box. False without the picture. */
    private fun Pen.icon(from: String, number: Int, x: Float, y: Float, w: Float, h: Float): Boolean {
        val k = min(w / ICON_WIDTH, h / ICON_HEIGHT)
        return cut(from, number % ICON_COLUMNS * ICON_WIDTH, number / ICON_COLUMNS * ICON_HEIGHT, ICON_WIDTH, ICON_HEIGHT,
            x + (w - ICON_WIDTH * k) / 2, y + (h - ICON_HEIGHT * k) / 2, ICON_WIDTH * k, ICON_HEIGHT * k)
    }

    // ---- The page ----

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        if (empty(pictures)) return
        val hero = Onimusha3Frame(v).hero.coerceIn(ARMS.indices)
        val k = grow(3.05f, 3.4f)
        val upper = top + 59 * k + 6f
        val things = things(v)
        val lower = if (things.isEmpty()) bottom - 10f else bottom - grow(108f, 142f)
        gauge(v, hero, 14f, top + 2f - (if (hero >= 2) 6 * k else 0f), k)
        title(v, 740f + (k - 3.05f) * 230, top, 520f - (k - 3.05f) * 230, upper - top - 8f)
        map(v, 12f, upper, SPLIT - 24f, lower - upper)
        arms(v, hero, SPLIT, upper, 1268f - SPLIT, lower - upper)
        if (things.isNotEmpty()) things(things, 12f, lower, 1256f, bottom - lower)
    }

    // ---- The gauge ----

    /** The game's gauge out of its pieces. Its bars grow in the game, and here they always have the same length. */
    private fun Pen.gauge(v: GamePanelFrame, hero: Int, x: Float, y: Float, k: Float) {
        val panel = Onimusha3Frame(v)
        val long = 226
        fun piece(px: Int, py: Int, w: Int, h: Int, u: Int, t: Int, tw: Int = w, th: Int = h) =
            cut("frame", u, t, tw, th, x + px * k, y + py * k, w * k, h * k)
        val simple = hero >= 2
        val barY = if (simple) 27 else 21
        val life = share(panel.health, panel.capacity)
        val magic = share(panel.magic, panel.magicCap)
        val changed = panel.triggered != 0
        val level = share(panel.experience, panel.experienceCap)
        box(x + 46 * k, y + (barY - 2) * k, (long - 46) * k, (if (simple) 9 else 14) * k, PIT, 0f)
        box(x + 72 * k, y + 37 * k, 68 * k, 4 * k, PIT, 0f)
        if (simple) {
            piece(10, 15, 67, 37, 61, 72, 67, 38)
            piece(77, 33, 99, 22, 77, 49)
            piece(77, 24, long - 77, 11, 212, 2, 3, 11)
            piece(long, 24, 5, 11, 216, 2, 6, 11)
        } else {
            if (hero == 1) {
                piece(0, 0, 55, 24, 0, 72)
                piece(55, 0, 121, 24, 55, 16)
                piece(0, 24, 176, 31, 0, 39)
            } else {
                piece(0, 0, 176, 55, 0, 16)
            }
            piece(176, 17, long - 176, 10, 212, 2, 3, 10)
            piece(176, 27, long - 176, 8, 223, 4, 3, 8)
            piece(long, 17, 5, 10, 216, 2, 6, 10)
            piece(long, 27, 5, 8, 227, 4, 6, 8)
        }
        if ("frame" !in pictures) {
            stroke(BRONZE, 3f)
            canvas.drawRect(x + 46 * k, y + (barY - 2) * k, x + long * k, y + (barY + 7) * k, paint)
        }
        bar(x + 74 * k, y + 38 * k, 65 * k * level, 2.4f * k, RED_SOULS)
        if (changed) {
            // The two bars become one, for the time that he stays so.
            val left = share(panel.tension, panel.tensionCap)
            box(x + 47 * k, y + 20 * k, (long - 47) * k, 11 * k, PIT, 0f)
            bar(x + 48 * k, y + 20.5f * k, (long - 48) * k * left, 10 * k, CHANGED)
        } else {
            bar(x + 48 * k, y + (if (simple) 27f else 20.5f) * k, (long - 48) * k * life, 5 * k, LIFE)
        }
        if (!simple) {
            val element = elementOf(panel.held)
            if (!changed) bar(x + 48 * k, y + 28.5f * k, (long - 48) * k * magic, 3 * k, STONES[element])
            if (!picture(if (changed) VIOLET else "$STONE$element", x + 20 * k, y + 16 * k, 18 * k, 18 * k)) disc(x + 29 * k, y + 25 * k, 8.4f * k, if (changed) CHANGED else STONES[element])
            for ((i, at) in SOULS.withIndex()) {
                if (i >= panel.orbs && !changed) break
                if (!cut("signs", 166, 3, 8, 8, x + at.first * k, y + at.second * k, 8 * k, 8 * k)) disc(x + (at.first + 4) * k, y + (at.second + 4) * k, 4 * k, PURPLE)
            }
        }
        write("${panel.level}", x + 153 * k, y + 36.5f * k, 12 * k, IVORY, CENTER, 22 * k)
    }

    /** The game's bars are a little lighter in the middle than at their edges. */
    private fun Pen.bar(x: Float, y: Float, w: Float, h: Float, color: Int) {
        if (w <= 0) return
        fill(color)
        canvas.drawRect(x, y, x + w, y + h, paint)
        fill(0x30000000)
        canvas.drawRect(x, y, x + w, y + h * .2f, paint)
        canvas.drawRect(x, y + h * .8f, x + w, y + h, paint)
    }

    /** What the place on the map is called, as it stands there, or the clock when there is so much time only. */
    private fun Pen.title(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = Onimusha3Frame(v)
        val seconds = panel.timeLeft / 100
        if (panel.timeLeft >= 0) {
            write("${seconds / 60}:${"%02d".format(Locale.ROOT, seconds % 60)}", x + w / 2, y + h * .12f, h * .8f, if (seconds >= 60) IVORY else LAST_MINUTE, CENTER, w)
            return
        }
        val k = min(w / 180, h / 30)
        cut("sheet0", 36, 3, 180, 30, x + (w - 180 * k) / 2, y + (h - 30 * k) / 2, 180 * k, 30 * k)
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = Onimusha3Frame(v)
        val form = formOf(pictures)
        fun state(room: Int) = Onimusha3Frame(v).roomState(room)
        val here = form.rooms.indices.firstOrNull { state(it) == 3 }
        canvas.save()
        canvas.clipRect(x, y, x + w, y + h)
        if (!picture("ground", x, y, w, h)) box(x, y, w, h, FELT, 0f)
        val known = form.rooms.indices.filter { state(it) > 0 }
        if (known.isNotEmpty()) {
            val shown = form.pieces.filter { p -> known.sumOf { 1 shl it } and p.rooms == p.rooms }
            val rooms = known.map { form.rooms[it] }
            val left = min(rooms.minOf { it.left }, shown.minOfOrNull { it.x } ?: 512f)
            val right = max(rooms.maxOf { it.right }, shown.maxOfOrNull { it.x + it.w } ?: 0f)
            val high = min(rooms.minOf { it.top }, shown.minOfOrNull { it.y } ?: 448f)
            val low = max(rooms.maxOf { it.bottom }, shown.maxOfOrNull { it.y + it.h } ?: 0f)
            val whole = min((w - 60f) / ((right - left) * DOT), (h - 60f) / (low - high)).coerceAtMost(2.6f)
            val k = if (near) max(whole * 1.8f, 3f) else whole
            val room = here?.let { form.rooms[it] }
            val hisX = room?.let { it.x + panel.east * it.across } ?: ((left + right) / 2)
            val hisY = room?.let { it.y + panel.north * it.down } ?: ((high + low) / 2)
            val middleX = if (near) hisX else (left + right) / 2
            val middleY = if (near) hisY else (high + low) / 2
            val toX = x + w / 2 - middleX * DOT * k
            val toY = y + h / 2 - middleY * k
            canvas.save()
            canvas.translate(toX, toY)
            canvas.scale(DOT * k, k)
            fun pieces(over: Boolean) {
                for (p in shown) if (p.over == over) cut(p.sheet, p.u, p.v, p.w, p.h, p.x, p.y, p.w.toFloat(), p.h.toFloat())
            }
            pieces(false)
            for (i in known) {
                fill(FLOORS[state(i)])
                canvas.drawPath(form.rooms[i].floor, paint)
            }
            for (i in known) {
                stroke(OUTLINE, 1.6f)
                canvas.drawPath(form.rooms[i].outline, paint)
            }
            pieces(true)
            canvas.restore()
            if (room != null) {
                val size = 2.5f
                val atX = toX + hisX * DOT * k
                val atY = toY + hisY * k
                canvas.save()
                canvas.rotate(panel.facing.toFloat(), atX, atY)
                if (!cut("sheet0", 0, 0, 13, 30, atX - 6.5f * size, atY - 24 * size, 13 * size, 30 * size)) disc(atX, atY, 12f, FLAME)
                canvas.restore()
            }
        } else {
            label("NO MAP", x + w / 2, y + h / 2 + 20f, 60f, IVORY, CENTER, bold = true)
        }
        canvas.restore()
        if (known.isNotEmpty()) onTap(x, y, w, h, holds = false) { near = !near }
    }

    // ---- The weapons ----

    /** The game's number for a weapon goes to the colour of the stone: thunder, fire and so on. */
    private fun elementOf(held: Int) = ELEMENTS[held] ?: 0

    private fun Pen.arms(v: GamePanelFrame, hero: Int, x: Float, y: Float, w: Float, h: Float) {
        val panel = Onimusha3Frame(v)
        val mine = ARMS[hero]
        val held = mine.firstOrNull { it.number == panel.held }
        val others = mine.filter { it !== held && panel.owned(it.slot) }
        // The arrows or the grenades have a line of their own at the lower end.
        val shot = panel.special.coerceIn(0, GRENADES)
        val first = if (shot == GRENADES) GRENADES else 1
        val shots = if (shot == 0) emptyList() else (first..if (shot == GRENADES) shot else shot.coerceAtLeast(5)).filter { it == shot || panel.shots(it - 1) > 0 }
        val line = if (shots.isEmpty()) 0f else 92f
        val big = (h - line) * if (others.size > 6) .36f else .44f
        plate(x, y, w, big)
        if (held != null) arm(v, held, x + 8f, y + 6f, w - 16f, big - 12f, 44f)
        val columns = if (others.size > 4) 3 else 2
        val rows = max((others.size + columns - 1) / columns, 2)
        val stepX = w / columns
        val stepY = (h - big - line - 10f) / rows
        for ((i, other) in others.withIndex()) arm(v, other, x + i % columns * stepX + 4f, y + big + 8f + i / columns * stepY, stepX - 8f, stepY - 6f, 32f)
        for ((i, kind) in shots.withIndex()) {
            val step = w / max(shots.size, 3)
            val left = x + i * step
            val above = y + h - line + 4f
            if (kind == shot && shots.size > 1) plate(left, above, step - 4f, line - 4f)
            icon("arms", if (kind == GRENADES) 4 else 15 + kind, left, above + 2f, step - 4f, line - 8f)
            val count = if (kind == shot) panel.clip else panel.shots(kind - 1)
            if (count >= 0 || !cut("frame", 137, 3, 14, 10, left + step - 66f, above + line - 48f, 56f, 40f)) write(if (count < 0) "-" else "$count", left + step - 10f, above + line - 48f, 38f, IVORY, RIGHT)
        }
    }

    /** A weapon with how far it has got and, when it has an element, the magic that is in it. */
    private fun Pen.arm(v: GamePanelFrame, arm: Arm, x: Float, y: Float, w: Float, h: Float, size: Float) {
        val panel = Onimusha3Frame(v)
        val level = panel.armLevel(arm.slot)
        val magic = elementOf(arm.number) != 0
        val held = arm.number == panel.held
        if (!icon("arms", arm.icon + min(level, arm.levels - 1), x, y, w, h - 12f)) disc(x + w / 2, y + h / 2, h * .2f, BRONZE)
        if (arm.levels > 1) write("Lv${level + 1}", x + 4f, y + h - 14f - size, size, IVORY)
        if (!magic) return
        val left = share(if (held) panel.magic else panel.armMagic(arm.slot), panel.magicCap)
        box(x + 4f, y + h - 9f, w - 8f, 7f, PIT, 0f)
        box(x + 4f, y + h - 9f, (w - 8f) * left, 7f, STONES[elementOf(arm.number)], 0f)
    }

    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float) = box(x, y, w, h, FELT, 8f)

    // ---- The things ----

    private class Thing(val number: Int, val count: Int)

    private fun things(v: GamePanelFrame): List<Thing> {
        val panel = Onimusha3Frame(v)
        return buildList {
            for (i in 0 until Onimusha3Frame.ITEMS) {
                val number = panel.item(i)
                val count = panel.itemCount(i)
                if (number == 0 && count == 0) break
                add(Thing(number, count))
            }
        }
    }

    private fun Pen.things(all: List<Thing>, x: Float, y: Float, w: Float, h: Float) {
        val above = y + 8f
        val high = h - 14f
        val numbers = pictures.numbers("thingnumbers")
        val most = 9
        if (firstThing >= all.size) firstThing = 0
        val shown = if (all.size <= most) all else all.drop(firstThing).take(most)
        if (all.size > most) onTap(x, y, w, h, holds = false) { firstThing = if (firstThing + most < all.size) firstThing + most else 0 }
        val step = w / most
        for ((i, thing) in shown.withIndex()) {
            val left = x + i * step
            val cell = numbers?.indexOfFirst { it.toInt() == thing.number } ?: -1
            if (cell < 0 || !icon("things", cell, left, above, step - 12f, high)) box(left + 20f, above + 10f, step - 52f, high - 20f, FELT, 12f)
            if (thing.count > 1) write("${thing.count}", left + step - 14f, above + high - 48f, 44f, IVORY, RIGHT)
        }
    }

    /** A weapon: its place in the emulator's list, the game's number for it, and its first icon with how many there are for its levels. */
    private class Arm(val slot: Int, val number: Int, val icon: Int, val levels: Int = 1)

    companion object {
        /** After this time without the game's pictures the page comes without them. */
        const val WAIT_MS = 4000L

        private const val SPLIT = 840f

        /** How much wider than high a dot of the game's screen is. */
        private const val DOT = 640f / 512f / (480f / 448f)

        private const val GRENADES = 6
        private val NONE = FloatArray(0)

        private const val ICON_WIDTH = 152
        private const val ICON_HEIGHT = 104
        private const val ICON_COLUMNS = 6
        private const val STONE = "stone of "
        private const val VIOLET = "violet stone"
        private const val STONE_SIZE = 18

        private val LETTERS = Sheet("letters", " !\"#\$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[¥]^_`abcdefghijklmnopqrstuvwxyz{|}~", 16, 16, 20, shaped = true, gap = 1, space = 8)

        private val GROUND = 0xff15100d.toInt()
        private val PIT = 0xff0b0909.toInt()
        private val FELT = 0xff2a2019.toInt()
        private val IVORY = 0xfff0e6cf.toInt()
        private val BRONZE = 0xffa08a60.toInt()
        private val FLAME = 0xffff9a4a.toInt()

        private val LIFE = 0xffdc8e0a.toInt()
        private val RED_SOULS = 0xffd24890.toInt()
        private val LAST_MINUTE = 0xffff5040.toInt()
        private val CHANGED = 0xffc8a0ff.toInt()
        private val PURPLE = 0xff8040ff.toInt()

        /** Of the map's rooms, as the game has them: one that is only on the map, one that he has been in, and where he is. */
        private val FLOORS = intArrayOf(0, 0xff665844.toInt(), 0xffccb088.toInt(), 0xffff7060.toInt())
        private val OUTLINE = 0xff383828.toInt()

        private val SOULS = listOf(8 to 22, 13 to 32, 22 to 40, 34 to 38, 46 to 40)

        /** The colours that the game gives the stone: here they are half as bright again. */
        private val STONES = intArrayOf(0x606060, 0x0f2f7f, 0x7f1f3f, 0x1f7f3f, 0x7f7f4f, 0x7f3f0f, 0x4f7f7f, 0x7f1f3f, 0x0f2f7f, 0x4f377f, 0x654b7f, 0x654b7f, 0x5a6c7e, 0x7f1f0f)
            .map { grey -> listOf(16, 8, 0).fold(0xff) { all, shift -> all shl 8 or (grey ushr shift and 255) * 3 / 2 } }.toIntArray()
        private val ELEMENTS = mapOf(0x0d to 1, 0x0e to 2, 0x0f to 3, 0x01 to 4, 0x02 to 6, 0x03 to 5, 0x04 to 10, 0x11 to 7, 0x15 to 8, 0x12 to 9, 0x1b to 11)

        private val ARMS = listOf(
            listOf(Arm(0, 0x00, 0), Arm(1, 0x0d, 1), Arm(2, 0x0e, 2), Arm(3, 0x0f, 3), Arm(4, 0x01, 4, 3), Arm(5, 0x02, 7, 3), Arm(6, 0x03, 10, 3), Arm(7, 0x04, 13), Arm(8, 0x39, 14), Arm(9, 0x3a, 15)),
            listOf(Arm(10, 0x17, 0), Arm(11, 0x10, 1), Arm(12, 0x11, 2, 3), Arm(13, 0x15, 5, 3), Arm(14, 0x12, 8, 3), Arm(15, 0x1b, 11)),
            listOf(Arm(16, 0x20, 0), Arm(17, 0x26, 1), Arm(19, 0x23, 2), Arm(20, 0x24, 3)),
            listOf(Arm(18, 0x28, 0)),
        )
    }
}
