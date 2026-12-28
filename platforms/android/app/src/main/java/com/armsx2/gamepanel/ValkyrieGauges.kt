// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Valkyrie Profile 2: the party as the game's menu has it, and beside it the whole map of a dungeon with the room that the player is
 * in below, and what the sealstones do that work here. The lettering, the stone, the faces and the names are the game's.
 */
internal class ValkyrieGauges(private val japanese: Boolean = false) : GameGauges() {
    /** The maps go by the dungeon and by the battlefield, and what the party wears and has learned by itself. */
    override val changing: Int get() = (GamePanelNative.DISC_PART shl 1) or (GamePanelNative.DISC_PART shl 2) or (GamePanelNative.DISC_PART shl 3)
    override fun painted(v: GamePanelFrame): Int = v[Field.Mapped] * 31 + v[Field.Outfit]

    override val bar = BarColours(NIGHT, WHITE, GOLD)

    private var place = 0
    private var mapped = 0

    /** The button of the one whose equipment and skills are open, or -1 for the map. */
    private var open = -1

    /** Whether somebody's window has all of the skills, and nothing else. */
    private var allSkills = false

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val before = place to mapped
        place = v[Field.ValkyriePlace]
        mapped = v[Field.Mapped]
        return before != place to mapped
    }

    override fun reset() {
        place = 0
        mapped = 0
    }

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if (place != FIGHT && open < 0 && mapped != 0 && map(pictures) != null) add(Item.Map)
        if (place == FIGHT) {
            addAll(listOf(Item.Heat, Item.Energy))
            // Keep the names on the game screen when the panel has no table for them.
            if (!japanese) addAll(listOf(Item.Health, Item.Foe))
            if (field(pictures)) add(Item.Map)
        }
    }

    // ---- What comes as numbers ----

    /** One of the game's names or texts with what belongs to it. */
    private class Line(val numbers: IntArray, val text: String)

    private val tables = HashMap<String, Pair<FloatArray, List<Line>>>()

    private fun line(pictures: Pictures, table: String, index: Int): Line? {
        val from = pictures.numbers(table) ?: return null
        val known = tables[table]?.takeIf { it.first === from } ?: (from to List(from.size / LINE) { row ->
            val text = CharArray((LINE - 3) * 3) { (from[row * LINE + 3 + it / 3].toInt() ushr it % 3 * 8 and 0xff).toChar() }
            Line(IntArray(3) { from[row * LINE + it].toInt() }, String(text).substringBefore('\u0000'))
        }).also { tables[table] = it }
        return known.second.getOrNull(index)
    }

    private fun text(pictures: Pictures, table: String, index: Int): String = line(pictures, table, index)?.text.orEmpty()

    /** A room of the map: its layer, its part of the pictures, that part in the room's own unit, and its place on the whole map. */
    private class Room(val number: Int, val layer: Int, val cut: IntArray, val x: Float, val y: Float, val w: Float, val h: Float, val mapX: Float, val mapY: Float)

    /** A way out of a room, or something in it that the map has a sign for. */
    private class Exit(val room: Int, val x: Float, val y: Float, val form: Int, val to: Int, val toX: Float, val toY: Float)

    private class Dungeon(val from: FloatArray, val rooms: List<Room>, val exits: List<Exit>)

    private var dungeon: Dungeon? = null

    /** The map of the dungeon that he is in, or null as long as the one there is belongs to another. */
    private fun map(pictures: Pictures): Dungeon? {
        val from = pictures.numbers("rooms")?.takeIf { it.size > ROOM && it[0].toInt() == mapped } ?: return null
        dungeon?.takeIf { it.from === from }?.let { return it }
        val rooms = List(from.size / ROOM - 1) { i ->
            val at = (i + 1) * ROOM
            Room(
                from[at].toInt(), from[at + 1].toInt(), IntArray(4) { from[at + 2 + it].toInt() }, from[at + 6], from[at + 7],
                max(1f, from[at + 8] - from[at + 6]), max(1f, from[at + 9] - from[at + 7]), from[at + 10], from[at + 11],
            )
        }
        val ways = pictures.numbers("exits") ?: FloatArray(0)
        val exits = List(ways.size / EXIT) { i ->
            val at = i * EXIT
            Exit(ways[at].toInt(), ways[at + 1], ways[at + 2], ways[at + 3].toInt(), ways[at + 4].toInt(), ways[at + 5], ways[at + 6])
        }.filter { it.room in rooms.indices }
        return Dungeon(from, rooms, exits).also { dungeon = it }
    }

    /** Whether the picture of the battlefield is there, and not the one of the last fight. */
    private fun field(pictures: Pictures): Boolean = mapped != 0 && pictures.numbers("field")?.firstOrNull()?.toInt() == mapped

    private fun GamePanelFrame.word(at: Int): Int = values[Field.Points.ordinal + at]
    private fun GamePanelFrame.byte(at: Int, index: Int): Int = word(at + index / 4) ushr index % 4 * 8 and 0xff

    private class Member(val health: Int, val most: Int, val next: Int, val name: Int, val level: Int, val button: Int, val ill: Int)

    private fun members(v: GamePanelFrame): List<Member> = List(v[Field.Members].coerceIn(0, 4)) {
        val who = v.word(it * 4 + 3)
        Member(v.word(it * 4), v.word(it * 4 + 1), v.word(it * 4 + 2), who and 0xff, who ushr 8 and 0xff, who ushr 16 and 3, who ushr 24)
    }

    /** Whether the map has its place on the page. Between two rooms of a dungeon there is none for a moment, and its window stays. */
    private fun mapped(v: GamePanelFrame): Boolean = v[Field.ValkyriePlace] == DUNGEON || v[Field.Mapped] != 0

    // ---- Shapes ----

    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
        // The dark rock behind the game's menu.
        var y = -200f
        while (y < 1100f) {
            var x = -120f
            while (x < WIDTH + 120f) {
                if (!pictures.draw(canvas, "rock", x, y, 1024f, 512f, ROCK)) return
                x += 1024f
            }
            y += 512f
        }
    }

    /** A window of the game's menu: dark blue with a frame of worn metal. */
    private fun Pen.window(x: Float, y: Float, w: Float, h: Float, top: Int = BLUE_TOP, low: Int = BLUE_LOW) {
        box(x, y, w, h, FRAME_DARK, 6f)
        box(x + 2f, y + 2f, w - 4f, h - 4f, FRAME, 5f)
        box(x + 5f, y + 5f, w - 10f, h - 10f, FRAME_DARK, 3f)
        fill(WHITE)
        paint.shader = LinearGradient(0f, y, 0f, y + h, top, low, Shader.TileMode.CLAMP)
        canvas.drawRect(x + 7f, y + 7f, x + w - 7f, y + h - 7f, paint)
        paint.shader = null
    }

    /** Writes in the game's letters. [y] is the middle of the capitals and [h] their height. Returns the width. */
    private fun Pen.write(
        text: String, x: Float, y: Float, h: Float, color: Int = WHITE, align: Paint.Align = Paint.Align.LEFT, room: Float = Float.MAX_VALUE,
    ): Float {
        val scale = h / CAPITAL
        val natural = pictures.width(LETTERS, text) * scale
        if (natural > 0) {
            val k = min(1f, room / natural)
            val w = natural * k
            val at = when (align) {
                RIGHT -> x - w
                CENTER -> x - w / 2
                else -> x
            }
            if (pictures.text(canvas, LETTERS, text, at, y - MIDDLE * scale, LETTERS.width * scale * k, LETTERS.height * scale, color)) return w
        }
        label(text, x, y + h * .5f, h * 1.36f, color, align, width = room)
        return min(room, paint.measureText(text))
    }

    /** The sign of the button that somebody has in a fight. */
    private fun Pen.button(which: Int, x: Float, y: Float, r: Float) {
        disc(x, y, r, 0xff201d1a.toInt())
        stroke(BUTTONS[which], r * .2f)
        when (which) {
            0 -> canvas.drawRect(x - r * .44f, y - r * .44f, x + r * .44f, y + r * .44f, paint)
            1 -> {
                canvas.drawLine(x - r * .44f, y - r * .44f, x + r * .44f, y + r * .44f, paint)
                canvas.drawLine(x + r * .44f, y - r * .44f, x - r * .44f, y + r * .44f, paint)
            }
            2 -> {
                path.rewind()
                path.moveTo(x, y - r * .56f)
                path.lineTo(x + r * .54f, y + r * .36f)
                path.lineTo(x - r * .54f, y + r * .36f)
                path.close()
                canvas.drawPath(path, paint)
            }
            else -> canvas.drawCircle(x, y, r * .5f, paint)
        }
    }

    private fun Pen.gauge(x: Float, y: Float, w: Float, h: Float, now: Int, most: Int, low: Boolean) {
        box(x, y, w, h, 0xff0c0b0a.toInt(), h / 2)
        val part = (w - 4f) * now.coerceIn(0, max(1, most)) / max(1, most)
        if (now > 0) box(x + 2f, y + 2f, max(part, h - 4f), h - 4f, if (low) ALARM else HEALTH, h / 2)
    }

    // ---- The page ----

    override fun Pen.draw(v: GamePanelFrame) {
        if (v[Field.ValkyriePlace] == FIGHT) {
            fight(v)
            return
        }
        val head = grow(76f, 92f)
        head(v, top + 8f, head)
        val from = top + 8f + head + 10f
        val until = bottom - 10f
        val members = members(v)
        val w = SIDE - GAP - EDGE
        // Where there is no map there is always somebody's equipment.
        val shown = if (open >= 0 || mapped(v)) open else members.firstOrNull()?.button ?: -1
        party(v, members, SIDE, from, WIDTH - EDGE - SIDE, until - from, shown)
        val stones = grow(190f, 226f)
        if (shown == STONES) {
            // All that they do, in the place of the map and of the short lists.
            effects(v, EDGE, from, w, until - from)
            return
        }
        val left = until - from - stones - 10f
        val member = members.firstOrNull { it.button == shown }
        if (member != null) outfit(v, member, EDGE, from, w, left) else map(v, EDGE, from, w, left)
        effects(v, EDGE, until - stones, w, stones)
    }

    private fun Pen.head(v: GamePanelFrame, y: Float, h: Float) {
        // The dark band with the name of the place, torn off at its end, as on the game's own map.
        val end = 800f
        path.rewind()
        path.moveTo(left, y)
        path.lineTo(end, y)
        path.lineTo(end - 16f, y + h * .3f)
        path.lineTo(end - 22f, y + h * .55f)
        path.lineTo(end - 40f, y + h)
        path.lineTo(left, y + h)
        path.close()
        fill(BAND)
        canvas.drawPath(path, paint)
        line(left, y + h, end - 40f, y + h, RED_LINE, 3f)
        val middle = y + h / 2
        write(text(pictures, "places", v[Field.Room]), EDGE + 22f, middle, 27f, room = 690f)

        val from = SIDE
        crystal(from + 22f, middle, 25f)
        write("%,d".format(Locale.US, v[Field.Crystals]), from + 46f, middle, 25f, room = 120f)
        val coin = 60f
        if (!pictures.part(canvas, "plate", 434, 100, 478, 128, WIDTH - EDGE - coin, middle - 19f, coin, 38f)) write("OTH", WIDTH - EDGE, middle, 20f, GOLD, RIGHT)
        write("%,d".format(Locale.US, v[Field.Money]), WIDTH - EDGE - coin - 10f, middle, 25f, align = RIGHT, room = 190f)
    }

    /** The sign for the magic crystals: white, with its right side in the shade. */
    private fun Pen.crystal(x: Float, y: Float, h: Float) {
        for ((side, color) in listOf(-1f to 0xffeef0f4.toInt(), 1f to 0xff56609c.toInt())) {
            path.rewind()
            path.moveTo(x, y - h)
            path.lineTo(x + side * h * .56f, y - h * .55f)
            path.lineTo(x + side * h * .4f, y + h * .6f)
            path.lineTo(x, y + h)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
    }

    // ---- The party ----

    private fun Pen.party(v: GamePanelFrame, members: List<Member>, x: Float, y: Float, w: Float, h: Float, shown: Int) {
        val each = min(h / max(1, members.size), grow(176f, 232f))
        for ((i, member) in members.withIndex()) {
            val at = y + i * each
            person(member, x, at, w, each - 8f)
            if (member.button == shown) {
                stroke(GOLD, 3f)
                canvas.drawRoundRect(x + 1f, at + 1f, x + w - 1f, at + each - 9f, 8f, 8f, paint)
            }
            onTap(x, at, w, each - 8f, holds = false) { open = if (open == member.button && mapped(v)) -1 else member.button }
        }
    }

    /** One of the game's stone plates, with as much of its middle as it takes. */
    private fun Pen.plate(x: Float, y: Float, w: Float, h: Float, shade: Int = SHADE) {
        if (!pictures.part(canvas, "plate", 6, 1, 446, 95, x, y, w, h)) {
            box(x, y, w, h, STONE, 8f)
            return
        }
        if (shade != 0) pictures.part(canvas, "plate", 6, 1, 446, 95, x, y, w, h, shade)
    }

    private fun Pen.person(member: Member, x: Float, y: Float, w: Float, h: Float) {
        plate(x, y, w, h)
        val fallen = member.health == 0
        val size = min(h - 6f, 168f)
        val index = if (member.name < 17) member.name - 1 else member.name - 4
        val left = index % 8 * 128
        val top = index / 8 * 128
        val face = x + w - size - 14f
        if (index >= 0) pictures.part(canvas, "faces", left, top, left + 128, top + 128, face, y + h - size - 3f, size, size, if (fallen) FALLEN else 0)
        val r = 17f
        button(member.button, x + 32f, y + h * .17f, r)
        write(text(pictures, "people", member.name), x + 58f, y + h * .17f, 25f, room = face - x - 40f)
        box(x + w - 124f, y + h - 47f, 108f, 38f, 0xb0100f0d.toInt(), 8f)
        write("LV ${member.level}", x + w - 24f, y + h - 28f, DIGITS, align = RIGHT)
        line(x + 18f, y + h * .32f, face + 22f, y + h * .32f, 0xa0c9c2b0.toInt(), 2f)

        if (!fallen) ills(member, x + w - 46f, y + h * .17f - 17f, 34f, -40f)

        val until = face + 22f
        val low = member.health * 4 < member.most
        val cap = write("${member.most}", until, y + h * .47f, DIGITS, if (fallen) FALLEN else WHITE, RIGHT)
        write("/", until - cap - 6f, y + h * .47f, DIGITS, WHITE, RIGHT)
        write("${member.health}", until - cap - 20f, y + h * .46f, 27f, if (low) ALARM else WHITE, RIGHT, until - cap - 20f - x - 62f)
        write("HP", x + 24f, y + h * .47f, CAPTION, SKY)
        gauge(x + 24f, y + h * .6f, until - x - 24f, 14f, member.health, member.most, low)
        write("Next", x + 24f, y + h * .82f, CAPTION, SKY)
        write("%,d".format(Locale.US, member.next), until, y + h * .82f, DIGITS, align = RIGHT, room = until - x - 104f)
    }

    /** The table of what everybody has, or null as long as it is the one from before a change. */
    private fun Pen.outfits(v: GamePanelFrame): FloatArray? = pictures.numbers("outfits")?.takeIf { it.isNotEmpty() && it[0].toInt() == v[Field.Outfit] }

    /** What somebody can do, wears and has learned, as the game's menu has it on several pages. */
    private fun Pen.outfit(v: GamePanelFrame, member: Member, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        val outfits = outfits(v)
        val row = (1 + member.button) * OUTFIT
        write(text(pictures, "people", member.name), x + 24f, y + 34f, 25f, GOLD)
        val high = min(42f, (h * .52f - 60f) / 5)
        val worn = y + 118f
        if (mapped(v)) {
            // Below, a tap can be for the skills.
            onTap(x, y, w, worn + 5 * high - y, holds = false) { open = -1 }
            write("Map", x + w - 24f, y + 34f, 22f, SKY, RIGHT)
        }
        line(x + 18f, y + 58f, x + w - 18f, y + 58f, RED_LINE, 2f)
        if (outfits == null || row + OUTFIT > outfits.size) return
        val skills = List(SKILLS) { it to outfits[row + 15 + it].toInt() }.filter { it.second > 0 }
        if (allSkills) {
            onTap(x, worn + 5 * high, w, y + h - worn - 5 * high, holds = false) { allSkills = false }
            skills(skills, x, y + 70f, w, y + h - 12f, 4)
            return
        }

        val abilities = listOf("STR" to 0, "INT" to 2, "DEX" to 4, "AGL" to 3, "CON" to 1)
        val each = (w - 48f) / abilities.size
        for ((i, ability) in abilities.withIndex()) {
            val at = x + 24f + i * each
            val named = write(ability.first, at, y + 86f, CAPTION, SKY)
            write("${outfits[row + 1 + ability.second].toInt()}", at + named + 10f, y + 86f, DIGITS)
        }

        // The weapon and the four parts of the armour on the left, and beside them the accessories, whose runes teach the skills.
        val wide = (w - 48f) / 2
        for (i in 0 until 9) {
            val item = outfits[row + 6 + i].toInt()
            val column = if (i < 5) 0 else 1
            val at = worn + (if (i < 5) i else i - 5) * high
            val left = x + 24f + column * wide
            write(if (item == 0) "-" else text(pictures, "items", item), left, at + high / 2, 21f, if (item == 0) DIM else WHITE, room = wide - 24f)
        }

        val from = worn + 5 * high + 10f
        line(x + 18f, from, x + w - 18f, from, RED_LINE, 2f)
        if (!skills(skills, x, from + 14f, w, y + h - 12f, 3)) onTap(x, worn + 5 * high, w, y + h - worn - 5 * high, holds = false) { allSkills = true }
    }

    /** First the skills that somebody is still learning, each with how far, then the others in [columns]. Those in use are golden. Returns whether all fit. */
    private fun Pen.skills(skills: List<Pair<Int, Int>>, x: Float, y: Float, w: Float, until: Float, columns: Int): Boolean {
        val learning = skills.filter { it.second % IN_USE < 1000 }.sortedByDescending { it.second }
        val learned = skills.filter { it.second % IN_USE >= 1000 }.sortedByDescending { it.second >= IN_USE }
        val wide = (w - 48f) / 2
        val row = 40f
        val lines = max(1, ((until - y - (if (learned.isEmpty()) 0f else 33f)) / row).toInt())
        val shown = learning.take(lines * 2)
        for ((i, skill) in shown.withIndex()) {
            val left = x + 24f + i % 2 * wide
            val at = y + i / 2 * row
            write(text(pictures, "skills", skill.first), left, at + 14f, 20f, if (skill.second >= IN_USE) GOLD else WHITE, room = wide - 110f)
            write("${skill.second % IN_USE / 10}%", left + wide - 24f, at + 14f, DIGITS, WHITE, RIGHT)
            box(left, at + 29f, wide - 24f, 6f, 0xff0c0b0a.toInt(), 3f)
            box(left, at + 29f, (wide - 24f) * (skill.second % IN_USE) / 1000, 6f, GOLD, 3f)
        }
        val from = y + (shown.size + 1) / 2 * row
        val room = max(0, ((until - from) / 33f).toInt()) * columns
        val each = (w - 48f) / columns
        for ((i, skill) in learned.take(room).withIndex()) {
            val more = i == room - 1 && learned.size > room
            val name = if (more) "+${learned.size - room + 1}" else text(pictures, "skills", skill.first)
            write(name, x + 24f + i % columns * each, from + i / columns * 33f + 16f, if (more) DIGITS else CAPTION, if (more) SKY else if (skill.second >= IN_USE) GOLD else DIM, room = each - 14f)
        }
        return shown.size == learning.size && learned.size <= room
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h, SAND_TOP, SAND_LOW)
        val dungeon = map(pictures) ?: return
        val here = dungeon.rooms.indexOfFirst { it.number == v[Field.Room] }
        val seen = dungeon.rooms.indices.filter { v.word(REST + it / 32) ushr it % 32 and 1 != 0 || it == here }
        if (seen.isEmpty()) return
        val split = h * .52f
        canvas.save()
        canvas.clipRect(x + 7f, y + 7f, x + w - 7f, y + h - 7f)
        whole(v, dungeon, seen, here, x + 18f, y + 18f, w - 36f, split - 24f)
        line(x + 7f, y + split, x + w - 7f, y + split, WALL, 3f)
        if (here >= 0) room(v, dungeon, seen.toSet(), here, x + 7f, y + split + 2f, w - 14f, h - split - 9f)
        canvas.restore()
        // As on the game's own map: how much of the treasure and how many of the rooms he has found.
        if (v[Field.Explored] < 0) return
        var right = x + w - 22f
        right -= write("${v[Field.Explored]}%", right, y + 32f, DIGITS, CREAM, RIGHT) + 10f
        right -= write("Map", right, y + 32f, CAPTION, SAND_DARK, RIGHT) + 26f
        if (v[Field.Treasures] < 0) return
        right -= write("${v[Field.Treasures]}%", right, y + 32f, DIGITS, CREAM, RIGHT) + 10f
        write("Treasure", right, y + 32f, CAPTION, SAND_DARK, RIGHT)
    }

    private fun Pen.cut(name: String, room: Room, x: Float, y: Float, w: Float, h: Float, color: Int) {
        pictures.part(canvas, name, room.cut[0], room.cut[1], room.cut[2], room.cut[3], x, y, w, h, color)
    }

    /**
     * All rooms that he has been in. They lie in layers behind each other, which would hide one another, so that each layer is
     * higher up here than the one before it, and thin lines go from one to the other where there is a way.
     */
    private fun Pen.whole(v: GamePanelFrame, dungeon: Dungeon, seen: List<Int>, here: Int, x: Float, y: Float, w: Float, h: Float) {
        val rooms = dungeon.rooms
        val layers = seen.map { rooms[it].layer }.distinct().sorted()
        fun lift(room: Room): Float = -layers.indexOf(room.layer) * LAYER
        val left = seen.minOf { rooms[it].mapX }
        val right = seen.maxOf { rooms[it].mapX + rooms[it].w }
        val upper = seen.minOf { rooms[it].mapY + lift(rooms[it]) }
        val lower = seen.maxOf { rooms[it].mapY + rooms[it].h + lift(rooms[it]) }
        val k = min(MOST, min(w / (right - left), h / (lower - upper)))
        val ox = x + (w - (right - left) * k) / 2 - left * k
        val oy = y + (h - (lower - upper) * k) / 2 - upper * k
        fun atX(room: Room, of: Float) = ox + (room.mapX + of - room.x) * k
        fun atY(room: Room, of: Float) = oy + (room.mapY + of - room.y + lift(room)) * k
        for (index in seen.sortedByDescending { rooms[it].layer }) {
            val room = rooms[index]
            cut("floors", room, atX(room, room.x), atY(room, room.y), room.w * k, room.h * k, if (index == here) HERE else SAND)
            cut("walls", room, atX(room, room.x), atY(room, room.y), room.w * k, room.h * k, WALL)
        }
        for (exit in dungeon.exits) {
            if (exit.to < 0 || exit.room !in seen || exit.to !in seen || rooms[exit.room].layer >= rooms[exit.to].layer) continue
            val a = rooms[exit.room]
            val b = rooms[exit.to]
            line(atX(a, exit.x), atY(a, exit.y), atX(b, exit.toX), atY(b, exit.toY), 0xfffff0b0.toInt(), 3f)
            disc(atX(a, exit.x), atY(a, exit.y), 4f, 0xfffff0b0.toInt())
            disc(atX(b, exit.toX), atY(b, exit.toY), 4f, 0xfffff0b0.toInt())
        }
        if (here < 0) return
        val room = rooms[here]
        gem(atX(room, v[Field.East].toFloat()), atY(room, v[Field.North].toFloat()) - 8f, 13f)
    }

    /** The room that he is in, with all that the game's small map has in it. */
    private fun Pen.room(v: GamePanelFrame, dungeon: Dungeon, seen: Set<Int>, here: Int, x: Float, y: Float, w: Float, h: Float) {
        val rooms = dungeon.rooms
        val room = rooms[here]
        val k = min(NEAR, (h - 26f) / room.h)
        val east = v[Field.East].toFloat()
        // The room stays where it is as long as all of it fits. Else the map goes with him.
        val ox = if (room.w * k < w - 40f) x + (w - room.w * k) / 2 - room.x * k else {
            val most = x + 20f - room.x * k
            (x + w / 2 - east * k).coerceIn(x + w - 20f - (room.x + room.w) * k, most)
        }
        val oy = y + (h - room.h * k) / 2 - room.y * k
        for (index in seen) {
            val other = rooms[index]
            if (other.layer != room.layer || index == here) continue
            val left = ox + (other.mapX - room.mapX + room.x) * k
            val top = oy + (other.mapY - room.mapY + room.y) * k
            if (left > x + w || left + other.w * k < x) continue
            cut("floors", other, left, top, other.w * k, other.h * k, FAINT)
            cut("walls", other, left, top, other.w * k, other.h * k, WALL_FAINT)
        }
        cut("floors", room, ox + room.x * k, oy + room.y * k, room.w * k, room.h * k, HERE)
        cut("walls", room, ox + room.x * k, oy + room.y * k, room.w * k, room.h * k, WALL)
        for (exit in dungeon.exits) {
            if (exit.room != here) continue
            val ex = (ox + exit.x * k).coerceIn(x + 18f, x + w - 18f)
            val ey = (oy + exit.y * k).coerceIn(y + 18f, y + h - 18f)
            when (exit.form) {
                0 -> arrow(ex, ey, -1f, 0f)
                1 -> arrow(ex, ey, 1f, 0f)
                2 -> arrow(ex, ey, 0f, -1f)
                3 -> arrow(ex, ey, 0f, 1f)
                4 -> sign("E", ex, ey, CREAM)
                5 -> sign("S", ex, ey, SAVE)
            }
        }
        for (i in 0 until v[Field.Nearby].coerceIn(0, 12)) {
            val place = v.word(BODIES + i * 2)
            val size = v.word(BODIES + i * 2 + 1)
            val wide = max(12f, (size shr 16) * k)
            val high = max(16f, size.toShort() * k)
            val left = ox + (place shr 16) * k
            val feet = oy + place.toShort() * k
            box(left - 2f, feet - high - 2f, wide + 4f, high + 4f, WALL, 0f)
            box(left, feet - high, wide, high, 0xffc02030.toInt(), 0f)
        }
        gem(ox + east * k, oy + v[Field.North] * k - 18f, 24f)
    }

    /** Where he is: the green stone of the game's map. */
    private fun Pen.gem(x: Float, y: Float, size: Float) {
        for ((grown, color) in listOf(1.25f to 0xff1c3a1a.toInt(), 1f to 0xff58c850.toInt())) {
            path.rewind()
            path.moveTo(x, y - size * grown)
            path.lineTo(x + size * .55f * grown, y)
            path.lineTo(x, y + size * grown)
            path.lineTo(x - size * .55f * grown, y)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
        path.rewind()
        path.moveTo(x, y - size)
        path.lineTo(x + size * .55f, y)
        path.lineTo(x, y)
        path.close()
        fill(0xffa8f09a.toInt())
        canvas.drawPath(path, paint)
    }

    private fun Pen.arrow(x: Float, y: Float, dx: Float, dy: Float) {
        for ((size, color) in listOf(17f to WALL, 13f to 0xfffff0b0.toInt())) {
            path.rewind()
            path.moveTo(x + dx * size * 1.4f, y + dy * size * 1.4f)
            path.lineTo(x - dx * size * .6f - dy * size, y - dy * size * .6f + dx * size)
            path.lineTo(x - dx * size * .6f + dy * size, y - dy * size * .6f - dx * size)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
    }

    private fun Pen.sign(letter: String, x: Float, y: Float, color: Int) {
        disc(x, y - 12f, 18f, 0xff20264a.toInt())
        write(letter, x, y - 12f, 22f, color, CENTER)
    }

    // ---- A fight ----

    private fun Pen.fight(v: GamePanelFrame) {
        val members = members(v)
        val from = top + 10f
        val until = bottom - 12f
        // The field is higher than wide, and so it takes the left side from top to bottom.
        val wide = min(FIELD_W / FIELD_H * (until - from), 660f)
        battlefield(v, members, EDGE, from, wide, until - from)
        val x = EDGE + wide + GAP
        val w = WIDTH - EDGE - x
        // The button that brings the others back is in the upper right corner.
        val head = from + 62f
        val gauges = 112f
        points(v, x, head, w, gauges)
        val each = grow(176f, 192f)
        val half = (w - 8f) / 2
        for (member in members) {
            // As the buttons lie to each other in the game's list: two and two.
            val at = head + gauges + 10f + member.button / 2 * (each + 8f)
            fighter(v, member, x + member.button % 2 * (half + 8f), at, half, each, member === members.getOrNull(v[Field.Leading]))
        }
        foes(v, x, head + gauges + 10f + 2 * (each + 8f), w, until - (head + gauges + 10f + 2 * (each + 8f)))
    }

    /** The points for actions, and below them the heat as the game has it: five beads that go out one after the other. */
    private fun Pen.points(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        val row = h * .31f
        val action = v[Field.ActionPoints].coerceIn(0, 100)
        write("AP", x + 24f, y + row, 24f, 0xffe8564a.toInt())
        val from = x + 84f
        val long = w - 84f - 98f
        box(from, y + row - 12f, long, 24f, 0xff0c0b0a.toInt(), 3f)
        if (action > 0) box(from + 2f, y + row - 10f, (long - 4f) * action / 100, 20f, AP, 2f)
        for (i in 1 until 5) box(from + long * i / 5 - 1.5f, y + row - 12f, 3f, 24f, 0xff0c0b0a.toInt(), 0f)
        write("$action", x + w - 24f, y + row, 26f, AP, RIGHT)

        val low = h * .72f
        write("Heat", x + 24f, y + low, 20f, SKY)
        val heat = v[Field.HeatLeft].coerceIn(0, 100)
        val start = x + 118f
        val step = (w - 118f - 116f) / 4
        line(start, y + low, start + 4 * step, y + low, 0xff6b675c.toInt(), 3f)
        for (i in 0 until 5) {
            val part = ((heat - i * 20) / 20f).coerceIn(0f, 1f)
            disc(start + i * step, y + low, 15f, 0xff0c0b0a.toInt())
            if (part > 0) disc(start + i * step, y + low, 12f * (.35f + .65f * part), if (part < 1) 0xffc86428.toInt() else 0xfff08a30.toInt())
            stroke(0xff8f8f80.toInt(), 2.5f)
            canvas.drawCircle(start + i * step, y + low, 15f, paint)
        }
        write("$heat", x + w - 24f, y + low, DIGITS, 0xfff0a050.toInt(), RIGHT)
    }

    /** Somebody with the attacks that the button makes, one after the other. */
    private fun Pen.fighter(v: GamePanelFrame, member: Member, x: Float, y: Float, w: Float, h: Float, leads: Boolean) {
        plate(x, y, w, h)
        val fallen = member.health == 0
        val size = if (japanese) 0f else min(h - 8f, 118f)
        if (!japanese) face(member, x + w - size - 8f, y + h - size - 3f, size, fallen)
        val sign = member.button * 26 + 2
        if (!pictures.part(canvas, "signs", sign, 2, sign + 24, 26, x + 10f, y + 6f, 40f, 40f)) button(member.button, x + 30f, y + 26f, 17f)
        val label = if (japanese) "LV ${member.level}" else text(pictures, "people", member.name)
        write(label, x + 56f, y + 26f, 23f, if (leads) GOLD else WHITE, room = w - 74f)
        val low = member.health * 4 < member.most
        // The bar says how much that is of all he can have, as in the game.
        val health = if (japanese) "${member.health} / ${member.most}" else "${member.health}"
        write(health, x + 20f, y + 64f, 30f, if (low) ALARM else WHITE, room = w - size - 26f)
        gauge(x + 20f, y + 84f, w - size - 34f, 13f, member.health, member.most, low)
        val outfits = outfits(v)
        val row = (1 + member.button) * OUTFIT + ATTACKS
        if (japanese) {
            write("Next", x + 20f, y + 124f, CAPTION, SKY)
            write("%,d".format(Locale.US, member.next), x + w - 16f, y + 124f, DIGITS, align = RIGHT, room = w - 104f)
        } else if (outfits != null && row + 3 <= outfits.size) {
            for (i in 0 until 3) {
                val attack = outfits[row + i].toInt()
                if (attack > 0) write(text(pictures, "attacks", attack - 1), x + 20f, y + 112f + i * 24f, CAPTION, if (fallen) DIM else SOFT, room = w - size - 18f)
            }
        }
        if (!fallen) ills(member, x + w - 42f, y + h - 38f, 30f, -33f)
        if (leads) {
            stroke(GOLD, 3f)
            canvas.drawRoundRect(x + 1f, y + 1f, x + w - 1f, y + h - 1f, 8f, 8f, paint)
        }
    }

    /** The game's signs for somebody's ailments, one beside the other. They come with the first fight, and poison outlasts one. */
    private fun Pen.ills(member: Member, x: Float, y: Float, size: Float, step: Float) {
        var next = x
        for ((i, bit) in ILLS.withIndex()) {
            if (member.ill and bit == 0) continue
            if (!pictures.part(canvas, "signs", i * 18 + 2, 30, i * 18 + 18, 46, next, y, size, size)) {
                if (bit != POISON) continue
                for ((bx, by, r) in BUBBLES) disc(next + bx * size, y + by * size, r * size, 0xff9a40c8.toInt())
            }
            next += step
        }
    }

    private fun Pen.face(member: Member, x: Float, y: Float, size: Float, fallen: Boolean) {
        val index = if (member.name < 17) member.name - 1 else member.name - 4
        val left = index % 8 * 128
        val top = index / 8 * 128
        if (index >= 0) pictures.part(canvas, "faces", left, top, left + 128, top + 128, x, y, size, size, if (fallen) FALLEN else 0)
    }

    /** The foes that still stand, each with the bar that the game has for the one that it points at. */
    private fun Pen.foes(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val count = v[Field.Nearby].coerceIn(0, FOES)
        window(x, y, w, h)
        val columns = if (count > 4) 2 else 1
        val rows = max(3, (count + columns - 1) / columns)
        val each = min((h - 24f) / rows, 84f)
        val wide = (w - 28f) / columns
        for (i in 0 until count) {
            val left = x + 14f + i / rows * wide
            val at = y + 12f + i % rows * each
            val who = v.word(FOES_AT + i * 4 + 3)
            val target = i == v[Field.Selected]
            if (target) box(left, at + 2f, wide - 4f, each - 4f, 0x40d8b45a, 6f)
            heading(left + 24f, at + each * .46f, 15f, 0f, FOE, target)
            val rest = who ushr 16
            val name = if (japanese) "${(rest + 9) / 10}%" else text(pictures, "foes", who and 0xffff)
            write(name, left + 48f, at + each * .34f, (each * .34f).coerceIn(CAPTION, 24f), if (target) GOLD else WHITE, room = wide - 66f)
            box(left + 48f, at + each * .68f, wide - 72f, 13f, 0xff0c0b0a.toInt(), 6f)
            box(left + 50f, at + each * .68f + 2f, max(9f, (wide - 76f) * rest / 1000), 9f, if (rest < 250) ALARM else HEALTH, 4f)
        }
    }

    /** An arrow as on the game's round map, with an edge around it for the one that counts. */
    private fun Pen.heading(x: Float, y: Float, size: Float, degrees: Float, color: Int, marked: Boolean) {
        canvas.save()
        canvas.rotate(degrees, x, y)
        path.rewind()
        path.moveTo(x, y - size * 1.25f)
        path.lineTo(x + size * .85f, y + size)
        path.lineTo(x, y + size * .5f)
        path.lineTo(x - size * .85f, y + size)
        path.close()
        stroke(if (marked) WHITE else 0xff101214.toInt(), if (marked) 5f else 3f)
        canvas.drawPath(path, paint)
        fill(color)
        canvas.drawPath(path, paint)
        canvas.restore()
    }

    /** All of the battlefield, with everybody on it, which way he looks, and what the foes see. */
    private fun Pen.battlefield(v: GamePanelFrame, members: List<Member>, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h, 0xff14181f.toInt(), 0xff0d1016.toInt())
        if (!field(pictures)) return
        // As large as the part of the field where there is ground has room.
        val part = pictures.numbers("field")?.takeIf { it.size >= 5 && it[3] > it[1] && it[4] > it[2] } ?: return
        val east = (part[1] + part[3]) / 512 * FIELD_W
        val south = (part[2] + part[4]) / 512 * FIELD_H
        val k = min((w - 54f) / ((part[3] - part[1]) / 256 * FIELD_W), (h - 54f) / ((part[4] - part[2]) / 256 * FIELD_H))
        val ox = x + w / 2 - east * k
        val oy = y + h / 2 - south * k
        canvas.save()
        canvas.clipRect(x + 7f, y + 7f, x + w - 7f, y + h - 7f)
        pictures.part(canvas, "ground", 0, 0, 256, 256, ox, oy, FIELD_W * k, FIELD_H * k, GROUND)
        val count = v[Field.Nearby].coerceIn(0, FOES)
        fun atX(word: Int) = ox + (word shr 16) * k
        fun atY(word: Int) = oy + word.toShort() * k
        for (i in 0 until count) {
            val at = v.word(FOES_AT + i * 4)
            val looks = v.word(FOES_AT + i * 4 + 1)
            val reach = v.word(FOES_AT + i * 4 + 2)
            val wide = (looks ushr 9).toFloat()
            if (wide <= 0) continue
            val far = (reach shr 16) * k
            val near = reach.toShort() * k
            path.rewind()
            // Along the far edge and back along the near one, in steps of about ten degrees.
            val steps = max(2, (wide / 10).toInt())
            for (step in 0..2 * steps + 1) {
                val there = step <= steps
                val turn = Math.toRadians((looks and 0x1ff) - wide / 2.0 + wide * (if (there) step else 2 * steps + 1 - step) / steps)
                val r = if (there) far else near
                val px = atX(at) + sin(turn).toFloat() * r
                val py = atY(at) - cos(turn).toFloat() * r
                if (step == 0) path.moveTo(px, py) else path.lineTo(px, py)
            }
            path.close()
            fill(SIGHT)
            canvas.drawPath(path, paint)
            stroke(0xff0a0a0a.toInt(), 3f)
            canvas.drawPath(path, paint)
        }
        for (i in 0 until count) {
            val at = v.word(FOES_AT + i * 4)
            heading(atX(at), atY(at), 19f, (v.word(FOES_AT + i * 4 + 1) and 0x1ff).toFloat(), FOE, i == v[Field.Selected])
        }
        // The one whom the player moves comes last, on top of the others.
        for (i in members.indices.sortedBy { it == v[Field.Leading] }) {
            val at = v.word(STANDS + i * 2)
            heading(atX(at), atY(at), 17f, (v.word(STANDS + i * 2 + 1) and 0x1ff).toFloat(), if (members[i].health == 0) FALLEN else ALLY, i == v[Field.Leading])
        }
        canvas.restore()
    }

    // ---- The sealstones ----

    private fun Pen.stones(v: GamePanelFrame, at: Int, count: Int): List<String> =
        List(count) { v.byte(at, it) }.filter { it != 0 }.map { text(pictures, "effects", it) }

    /** What the sealstones do, those that the party holds and those that work where it is. A tap shows all when there are more than fit. */
    private fun Pen.effects(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val held = stones(v, HELD, 8)
        val around = stones(v, AROUND, 16)
        val half = (w - 10f) / 2
        effects("Party Effect", held, x, y, half, h)
        effects("Area Effect", around, x + half + 10f, y, half, h)
        if (open == STONES || max(held.size, around.size) > lines(h)) onTap(x, y, w, h, holds = false) { open = if (open == STONES) -1 else STONES }
    }

    private fun lines(h: Float): Int = ((h - 58f) / EFFECT).toInt()

    private fun Pen.effects(title: String, lines: List<String>, x: Float, y: Float, w: Float, h: Float) {
        window(x, y, w, h)
        write(title, x + 24f, y + 30f, 20f, SKY)
        line(x + 18f, y + 48f, x + w - 18f, y + 48f, RED_LINE, 2f)
        if (lines.isEmpty()) write("None", x + 24f, y + 72f, 21f, DIM)
        val room = lines(h)
        val shown = if (lines.size > room) lines.take(room - 1) + "+${lines.size - room + 1}" else lines
        for ((i, text) in shown.withIndex()) write(text, x + 24f, y + 54f + EFFECT * (i + .5f), DIGITS, room = w - 48f)
    }

    companion object {
        const val WIDTH = 1280f
        const val EDGE = 14f
        const val GAP = 14f

        /** The least heights of capitals: of what has numbers, and of a caption. */
        const val DIGITS = 23.6f
        const val CAPTION = 19.4f

        /** The height of a line for what a sealstone does. */
        const val EFFECT = 32f

        /** What is open when it is nobody's equipment but all that the sealstones do. */
        const val STONES = 4

        /** Where the party starts. */
        const val SIDE = 838f

        const val DUNGEON = 2
        const val FIGHT = 3

        // The parts of Points, as GamePanels.h has them.
        const val HELD = 16
        const val AROUND = 18
        const val REST = 22
        const val BODIES = 24
        const val STANDS = 22
        const val FOES_AT = 30
        const val FOES = 8

        /** The battlefield in its own unit. */
        const val FIELD_W = 3000f
        const val FIELD_H = 4000f

        /** The bits of the ailments in the order of the game's signs for them. */
        val ILLS = intArrayOf(1, 4, 8, 0x10, 0x80, 0x20)

        /** Poison, and its sign as long as there is no picture of it: where each bubble is, and its radius. */
        const val POISON = 8
        val BUBBLES = listOf(Triple(.5f, .65f, .22f), Triple(.18f, .42f, .13f), Triple(.52f, .18f, .13f), Triple(.84f, .36f, .11f), Triple(.88f, .74f, .12f))

        /** How many numbers a line of the game's texts, a room and an exit have. */
        const val LINE = 14
        const val ROOM = 12
        const val EXIT = 7

        /**
         * The numbers of somebody's outfit: the button, five abilities, nine items, how far each skill is learned, of 1000 and with IN_USE
         * more when it is, and up to three attacks in use, each with the number of its name and 1 more.
         */
        const val SKILLS = 51
        const val IN_USE = 2000
        const val ATTACKS = 1 + 5 + 9 + SKILLS
        const val OUTFIT = ATTACKS + 3

        /** How far a layer of the whole map is above the one before it, the most units of the page to the map's, and the same for one room. */
        const val LAYER = 1500f
        const val MOST = .1f
        const val NEAR = .22f

        const val AP = 0xffd6cc2e.toInt()
        const val FOE = 0xffc43038.toInt()
        const val ALLY = 0xff3f8fe0.toInt()
        const val SIGHT = 0x90a05a28.toInt()
        const val GROUND = 0xff4a515d.toInt()
        const val WHITE = 0xfff2efe6.toInt()
        const val GOLD = 0xffd8b45a.toInt()
        const val NIGHT = 0xff17150f.toInt()
        const val ROCK = 0xff0b0a08.toInt()
        const val SKY = 0xff7fd6e8.toInt()
        const val SOFT = 0xffcfcabc.toInt()
        const val CREAM = 0xfffff0cc.toInt()
        const val SAND_DARK = 0xffe8c890.toInt()
        const val DIM = 0xffa9a698.toInt()
        const val ALARM = 0xffff6a50.toInt()
        const val HEALTH = 0xff4fb6a4.toInt()
        const val FALLEN = 0xff6d6a66.toInt()
        const val STONE = 0xff4a443a.toInt()
        const val SHADE = 0x9c0c0a08.toInt()
        const val BAND = 0xf0332c20.toInt()
        const val RED_LINE = 0xffa8432c.toInt()
        const val FRAME = 0xff8f8f80.toInt()
        const val FRAME_DARK = 0xff2b2a25.toInt()
        const val BLUE_TOP = 0xff24365e.toInt()
        const val BLUE_LOW = 0xff101a3a.toInt()
        const val SAND_TOP = 0xffa87446.toInt()
        const val SAND_LOW = 0xff70502a.toInt()
        const val SAND = 0xffc79c5c.toInt()
        const val HERE = 0xfff0d08c.toInt()
        const val FAINT = 0x90c79c5c.toInt()
        const val WALL = 0xff4a3216.toInt()
        const val WALL_FAINT = 0x904a3216.toInt()
        const val SAVE = 0xff9aa4ff.toInt()

        val BUTTONS = intArrayOf(0xffe08ac8.toInt(), 0xff7f9cf0.toInt(), 0xff58c890.toInt(), 0xfff0706a.toInt())

        /** The game's lettering in its own order, and where the capitals are in their cells. */
        val LETTERS = Sheet(
            "letters", "0123456789-+% !\"#$&'()*,./:;<=>?@" + String(CharArray(62) { 'A' + it }), 16, 32, 28, shaped = true, gap = 1, space = 7,
        )
        const val CAPITAL = 14.5f
        const val MIDDLE = 14.5f
    }
}
