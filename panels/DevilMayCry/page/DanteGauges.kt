// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.max
import kotlin.math.min

/**
 * Devil May Cry: the game's own map of the place with all rooms he knows, the doors and where the mission leads, the mission's name and
 * what there is to do, vitality and devil trigger, the arms, and what is in his bag. The game shows most of this only in its menus. A
 * tap on the map brings it near, and one on the devil arm shows the moves he has learned. The pictures and the lettering are the game's.
 */
internal class DanteGauges : GameGauges() {
    /** A part of one of the game's pictures. */
    private class Cut(val from: String, val x: Int, val y: Int, val x2: Int, val y2: Int) {
        val w get() = x2 - x
        val h get() = y2 - y
    }

    /** A room on one floor of the map, and a door. The emulator's side says what the numbers are. */
    private class Piece(n: FloatArray, at: Int) {
        val room = n[at].toInt()
        val floor = n[at + 1].toInt()
        val kind = n[at + 2].toInt()
        val page = "map${n[at + 3].toInt()}"
        val cut = Cut(page, n[at + 4].toInt(), n[at + 5].toInt(), n[at + 6].toInt(), n[at + 7].toInt())
        val x = n[at + 8]
        val y = n[at + 9]
        val x2 = n[at + 10]
        val y2 = n[at + 11]
    }

    private class Door(n: FloatArray, at: Int) {
        val floor = n[at].toInt()
        val x = n[at + 1]
        val y = n[at + 2]
        val across = n[at + 3]
        val down = n[at + 4]
        val kind = n[at + 5].toInt()
        val lock = n[at + 6].toInt()
    }

    override val ofScene: Int get() = GamePanelNative.DISC_PART
    override val bar = BarColours(GROUND, SILVER, GILT)

    /** The lettering is white with a glow on black. Here its light says how solid it is, so that it can have any colour. */
    override fun recolour(name: String, pixels: IntArray) {
        if (name !in LETTERINGS) return
        for (i in pixels.indices) {
            pixels[i] = light(pixels[i]) shl 24 or 0xffffff
        }
    }

    private fun light(p: Int) = max(p ushr 16 and 0xff, max(p ushr 8 and 0xff, p and 0xff))

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        putAll(textures)
        textures["card"]?.let { card ->
            put("name", soft(card, NAME))
            put("task", soft(card, TASK))
            remove("card")
        }
        textures["mist"]?.let { mist ->
            for ((i, cut) in MISTS.withIndex()) put("mist$i", faint(mist, cut))
            remove("mist")
        }
    }

    /** A part of the mission's picture that fades at its edges, and where the picture is black. */
    private fun soft(from: Bitmap, cut: Cut): Bitmap {
        val pixels = IntArray(cut.w * cut.h)
        from.getPixels(pixels, 0, cut.w, cut.x, cut.y, cut.w, cut.h)
        for (i in pixels.indices) {
            val x = i % cut.w
            val y = i / cut.w
            val p = pixels[i]
            val edge = minOf(min(x, cut.w - 1 - x) / 2, min(y, cut.h - 1 - y), 12)
            val light = (3 * (light(p) - 60)).coerceIn(0, 255)
            pixels[i] = p and 0xffffff or (light * edge / 12 shl 24)
        }
        return Bitmap.createBitmap(pixels, cut.w, cut.h, Bitmap.Config.ARGB_8888)
    }

    /** A part of the mist as light as it is there, but hardly to be seen. */
    private fun faint(from: Bitmap, cut: Cut): Bitmap {
        val pixels = IntArray(cut.w * cut.h)
        from.getPixels(pixels, 0, cut.w, cut.x, cut.y, cut.w, cut.h)
        for (i in pixels.indices) pixels[i] = (pixels[i] ushr 24) * light(pixels[i]) / 900 shl 24 or 0x9aa0c0
        return Bitmap.createBitmap(pixels, cut.w, cut.h, Bitmap.Config.ARGB_8888)
    }

    // ---- What the page keeps ----

    private var near = false
    private var moves = false
    private var menu = false

    /** When the readings began, or -1 before that, and whether the game's pictures may still be loading. They come all together. */
    private var since = -1L
    private var waiting = true

    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        if (since < 0) since = now
        val before = waiting
        waiting = now - since < WAIT_MS
        menu = DevilMayCryFrame(v).inMenu != 0
        return waiting != before
    }

    override fun reset() {
        since = -1L
        waiting = true
        menu = false
        near = false
        moves = false
    }

    private fun empty(pictures: Pictures) = waiting && "bar" !in pictures

    /** The game's menu shows its gauges too, and keeps them. */
    override fun draws(pictures: Pictures): Set<Item> =
        if (menu || empty(pictures)) emptySet() else setOf(Item.Health, Item.Magic, Item.Money, Item.Style, Item.Clock, Item.Foe)

    private var readFrom: FloatArray? = null
    private var rooms = emptyList<Piece>()
    private var doorsFrom: FloatArray? = null
    private var doors = emptyList<Door>()

    private fun readMap(pictures: Pictures) {
        val pieces = pictures.numbers("rooms")
        if (pieces !== readFrom) {
            readFrom = pieces
            rooms = List((pieces?.size ?: 0) / PIECE) { Piece(pieces!!, it * PIECE) }
        }
        val lines = pictures.numbers("doors")
        if (lines !== doorsFrom) {
            doorsFrom = lines
            doors = List((lines?.size ?: 0) / DOOR) { Door(lines!!, it * DOOR) }
        }
    }

    // ---- Small helpers ----

    private fun Pen.cut(c: Cut, x: Float, y: Float, w: Float, h: Float, color: Int = 0) =
        pictures.part(canvas, c.from, c.x, c.y, c.x2, c.y2, x, y, w, h, color)

    /** A brush line of the game's menu. */
    private fun Pen.brush(x: Float, y: Float, w: Float, h: Float = 16f) {
        if (!cut(BRUSH, x, y - h / 2, w, h)) line(x, y, x + w, y, 0x80ffffff.toInt(), 2f)
    }

    /** A number in the figures of the game's display, [h] high, ending at [right] and no wider than [most]. Returns where it begins. */
    private fun Pen.number(text: String, right: Float, y: Float, h: Float, most: Float = 400f): Float {
        val high = min(h, most / (text.length * FIGURE))
        val step = high * FIGURE
        val start = right - text.length * step
        val top = y + (h - high) / 2
        for ((i, c) in text.withIndex()) {
            val cell = FIGURES.getOrNull(FIGURE_ORDER.indexOf(c))
            if (cell == null || !pictures.part(canvas, "orbs", cell.first, cell.second, cell.first + 32, cell.second + 40, start + i * step - high * .04f, top, high * .8f, high))
                label("$c", start + (i + .5f) * step, top + high * .82f, high * .86f, SILVER, CENTER, bold = true)
        }
        return start
    }

    // ---- The page ----

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        // The mist behind the game's menus.
        picture("mist0", left - 60f, -240f, 1000f, 900f)
        picture("mist1", 460f, 230f, 960f, 860f)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        if (empty(pictures)) return
        readMap(pictures)
        val line = at(222f)
        val belt = at(684f)
        life(v, at(2f), 1.86f * min(tall, 1.2f))
        orbs(v, at(18f))
        if (DevilMayCryFrame(v).foeCapacity > 0) foe(v, at(118f), line - at(118f) - 6f) else mission(v, at(118f), line - at(118f) - 6f)
        brush(LEFT, line, 838f)
        if (moves) moves(v, LEFT, line + 8f, SPLIT - LEFT, belt - line - 20f) else map(v, LEFT, line + 8f, SPLIT - LEFT, belt - line - 20f)
        signs(v, LEFT + 6f, belt - 20f)
        arms(v, SPLIT + 24f, line, RIGHT_EDGE - SPLIT - 24f, belt - 10f - line)
        brush(LEFT, belt - 4f, RIGHT_EDGE - LEFT)
        bag(v, belt + 4f, bottom - belt - 10f)
    }

    /** The game's own bar with the head of a dragon, and a rune for each 120 of the devil trigger below it. Its length is always the same here. */
    private fun Pen.life(v: GamePanelFrame, y: Float, k: Float) {
        val panel = DevilMayCryFrame(v)
        val x = 6f
        val from = x + 62f * k
        val end = 836f
        val most = panel.capacity.coerceAtLeast(1)
        val part = panel.health.coerceIn(0, most).toFloat() / most
        val color = if (part > .5f) LIFE else if (part > .25f) HALF else LOW
        box(from, y + 14f * k, end - from, 12f * k, BLACK, 0f)
        if (part > 0 && !cut(STRIP, from, y + 14.5f * k, (end - from) * part, 11f * k, color)) box(from, y + 14.5f * k, (end - from) * part, 11f * k, color, 4f)
        if (cut(RAIL, from - 4f, y + 4f * k, end - from + 8f, 48f * k)) {
            cut(CAP, end - 14f * k, y + 4f * k, 40f * k, 48f * k)
            cut(HEAD, x, y, 80f * k, 52f * k)
        } else {
            stroke(STEEL, 3f)
            canvas.drawRoundRect(from - 4f, y + 11f * k, end + 4f, y + 29f * k, 6f, 6f, paint)
            label("VITALITY", x, y + 25f * k, CAPTION, SILVER, bold = true, width = 54f * k)
        }

        val runes = (panel.magicCap / RUNE).coerceIn(0, RUNES)
        val size = 34f * k
        val step = (end - x - 74f * k) / RUNES
        val glow = ARM_COLOURS[panel.held.coerceIn(ARM_COLOURS.indices)]
        for (i in 0 until runes) {
            val at = x + 74f * k + i * step
            val top = y + 29f * k
            val filled = (panel.magic - i * RUNE).coerceIn(0, RUNE).toFloat() / RUNE
            val solid = RUNE_PLACES[RUNES + i]
            if (!pictures.part(canvas, "runes", solid.first, solid.second, solid.first + 35, solid.second + 35, at, top, size, size, UNLIT)) {
                disc(at + size / 2, top + size / 2, size * .3f, UNLIT)
                if (filled > 0) disc(at + size / 2, top + size / 2, size * .3f * filled, glow)
                continue
            }
            if (filled <= 0) continue
            val cut = (35 * filled).toInt().coerceAtLeast(1)
            val around = RUNE_PLACES[i]
            pictures.part(canvas, "runes", around.first, around.second, around.first + cut, around.second + 35, at, top, size * cut / 35, size, glow)
            pictures.part(canvas, "runes", solid.first, solid.second, solid.first + cut, solid.second + 35, at, top, size * cut / 35, size, bright(glow))
        }
    }

    private fun bright(color: Int) = (0..16 step 8).fold(255 shl 24) { c, bit -> c or (((color ushr bit and 0xff) + 2 * 255) / 3 shl bit) }

    private fun Pen.orbs(v: GamePanelFrame, y: Float) {
        val h = 62f * min(tall, 1.2f)
        val start = number("${DevilMayCryFrame(v).money}", RIGHT_EDGE, y + 6f, h, 318f)
        if (!cut(RED_ORB, start - h * .86f, y - 4f, h * .78f, h * 1.24f)) disc(start - h * .5f, y + h * .6f, h * .3f, CRIMSON)
    }

    private fun Pen.mission(v: GamePanelFrame, y: Float, h: Float) {
        val name = min(h / NAME.h, 1.28f)
        val task = min(h / TASK.h, (RIGHT_EDGE - LEFT - NAME.w * name) / TASK.w)
        if (picture("name", LEFT, y + (h - NAME.h * name) / 2, NAME.w * name, NAME.h * name)) {
            picture("task", RIGHT_EDGE - TASK.w * task, y + (h - TASK.h * task) / 2, TASK.w * task, TASK.h * task)
            return
        }
        val card = DevilMayCryFrame(v).card
        label(if (card >= 43) "SECRET MISSION" else "MISSION ${if (card <= 20) card - 15 else min(card - 16, 23)}", LEFT, y + h * .7f, 56f, SILVER, bold = true)
    }

    /** The one with a bar of its own, under its name from the game's files once these have it. */
    private fun Pen.foe(v: GamePanelFrame, y: Float, h: Float) {
        val panel = DevilMayCryFrame(v)
        val name = FOES[panel.foe]
        val high = min(60f * tall, h * .5f)
        if (name != null && !cut(name.letters, LEFT, y, name.letters.w * high / name.letters.h, high, SILVER))
            label(name.name, LEFT, y + high * .8f, 44f, SILVER, bold = true)
        val most = panel.foeCapacity
        val part = panel.foeHealth.coerceIn(0, most).toFloat() / most
        // The game has half of the frame and draws it twice, once turned over.
        val wide = RIGHT_EDGE - LEFT
        val half = wide / 2
        val deep = min(60f, h - high)
        val top = y + h - deep
        val color = if (part > .25f) FOE else LOW
        val start = LEFT + wide * .042f
        val length = wide * .916f
        box(start, top + deep * .27f, length, deep * .46f, BLACK, 4f)
        if (part > 0 && !cut(STRIP, start, top + deep * .27f, length * part, deep * .46f, color)) box(start, top + deep * .27f, length * part, deep * .46f, color, 4f)
        cut(FOE_FRAME, LEFT + half, top, half, deep)
        canvas.save()
        canvas.scale(-1f, 1f, LEFT + half, top)
        cut(FOE_FRAME, LEFT + half, top, half, deep)
        canvas.restore()
    }

    /** What shows for a while only: the clock, what a secret mission counts, and the word for his fighting. They end at [low]. */
    private fun Pen.signs(v: GamePanelFrame, x: Float, low: Float) {
        val panel = DevilMayCryFrame(v)
        var y = low
        val left = panel.timeLeft
        if (left >= 0) {
            val seconds = left / 100
            y -= 76f
            val text = "%02d:%02d".format(Locale.US, seconds / 60, seconds % 60)
            number(text, x + text.length * 76f * FIGURE, y, 76f)
        }
        if (panel.tally >= 0) {
            y -= 64f
            val text = "${panel.tally}"
            number(text, x + text.length * 60f * FIGURE, y, 60f)
        }
        val word = STYLES.getOrNull(panel.style - 1) ?: return
        val k = 1.6f
        val w = word.second.w * k
        val h = word.second.h * k
        if (!cut(word.second, SPLIT - FLOOR_LIST - 20f - w, low - h, w, h)) label(word.first, SPLIT - FLOOR_LIST - 30f, low - 14f, 80f, SILVER, RIGHT, bold = true)
    }

    // ---- The map ----

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = DevilMayCryFrame(v)
        onTap(x, y, w, h, holds = false) { near = !near }
        val floor = panel.storey
        val known = panel.room >= 0
        val stage = panel.stage
        if (known && rooms.isNotEmpty()) {
            canvas.save()
            // The names of the floors have the right edge.
            val room = w - FLOOR_LIST
            canvas.clipRect(x, y, x + room, y + h)
            val here = panel.east / 10f
            val there = panel.north / 10f
            val left = rooms.minOf { it.x }
            val top = rooms.minOf { it.y }
            val right = rooms.maxOf { it.x2 }
            val low = rooms.maxOf { it.y2 }
            val whole = min((room - 30f) / (right - left), (h - 30f) / (low - top)).coerceAtMost(NEAR)
            val k = if (near) NEAR else whole
            val toX = if (near) x + room / 2 - here * k else x + room / 2 - (left + right) / 2 * k
            val toY = if (near) y + h / 2 - there * k else y + h / 2 - (top + low) / 2 * k
            for (far in 9 downTo 1) for (it in rooms) if (it.floor == floor + far || it.floor == floor - far) piece(it, k, toX, toY, false, false)
            for (it in rooms) if (it.floor == floor) piece(it, k, toX, toY, true, it.room == panel.room)
            for (door in doors) if (door.floor == floor) {
                val locked = door.kind and 1 != 0 && !isOpen(v, door.lock)
                val color = if (!locked) DOOR_OPEN else if (door.kind == 3) DOOR_RED else DOOR_GREEN
                val size = max(1f, 9f / (k * 12.5f))
                line(toX + (door.x - door.across * size) * k, toY + (door.y - door.down * size) * k,
                    toX + (door.x + door.across * size) * k, toY + (door.y + door.down * size) * k, color, 9f)
            }
            goal(v, k, toX, toY, floor)
            player(toX + here * k, toY + there * k, panel.facing.toFloat())
            canvas.restore()
        }
        // What the place is called, and its floors with the one he is on.
        val title = if (!known) TITLES[0] else TITLES[TITLE_OF.getOrElse(stage) { 0 }]
        val high = 56f
        if (!cut(title, x + 4f, y + 4f, title.w * high / title.h, high, SILVER)) label(NAMES[TITLES.indexOf(title)], x + 8f, y + 44f, 40f, SILVER, bold = true)
        if (!known) return
        val floors = rooms.map { it.floor }.distinct().sortedDescending()
        val step = min(h / floors.size.coerceAtLeast(1), 66f)
        for ((i, f) in floors.withIndex()) {
            val cut = FLOORS.getOrNull(f + 3) ?: continue
            val color = if (f == floor) GILT else FAINT
            val size = min(step - 6f, 52f)
            val at = y + (h - floors.size * step) / 2 + i * step
            if (!cut(cut, x + w - size * 1.4f, at, size * cut.w / cut.h, size, color))
                label(if (f >= 0) "${f + 1}F" else "B${-f}", x + w - 8f, at + size * .74f, 40f, color, RIGHT, bold = true)
        }
    }

    private fun Pen.piece(it: Piece, k: Float, toX: Float, toY: Float, here: Boolean, in_it: Boolean) {
        val x = toX + it.x * k
        val y = toY + it.y * k
        val w = (it.x2 - it.x) * k
        val h = (it.y2 - it.y) * k
        val color = if (in_it) IN_ROOM else ROOM_COLOURS[it.kind.coerceIn(ROOM_COLOURS.indices)]
        if (here) cut(it.cut, x, y, w, h)
        cut(it.cut, x, y, w, h, if (here) color else color and 0xffffff or 0x34000000)
    }

    private fun Pen.goal(v: GamePanelFrame, k: Float, toX: Float, toY: Float, floor: Int) {
        val panel = DevilMayCryFrame(v)
        val its = panel.goalFloor
        if (its == NO_GOAL) return
        val x = toX + panel.goalX * k
        val y = toY + panel.goalY * k
        // On another floor it is only a ring, as the game has its light on its own floor only.
        if (its == floor) {
            disc(x, y, 26f, 0x3cffe9a0)
            disc(x, y, 17f, 0x70ffe9a0)
            disc(x, y, 9f, 0xfffff6d8.toInt())
        } else {
            stroke(0xb0ffe9a0.toInt(), 4f)
            canvas.drawCircle(x, y, 15f, paint)
        }
    }

    private fun Pen.player(x: Float, y: Float, facing: Float) {
        canvas.save()
        // The game's arrow points down, and he is nearer to its tip.
        canvas.rotate(facing + 180f, x, y)
        disc(x, y - 9f, 25f, 0x5a000000)
        if (!cut(ARROW, x - 21f, y - 30f, 42f, 42f, CYAN)) {
            path.rewind()
            path.moveTo(x, y + 20f)
            path.lineTo(x - 14f, y - 12f)
            path.lineTo(x + 14f, y - 12f)
            path.close()
            fill(CYAN)
            canvas.drawPath(path, paint)
        }
        canvas.restore()
    }

    // ---- The arms and the moves ----

    private fun Pen.arms(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = DevilMayCryFrame(v)
        val half = h / 2
        val arm = panel.held
        val gun = GUN_OF.getOrElse(panel.equipped) { -1 }
        arm(ARMS.getOrNull(arm), x, y, w, half)
        onTap(x, y, w, half, holds = false) { moves = !moves }
        if (gun >= 0) arm(GUNS[gun], x, y + half, w, half) else arm(null, x, y + half, w, half)
        // What else he can choose in the menu.
        val others = (0..8).filter { panel.weapons ushr it and 1 != 0 && it != gun && it != ARM_ITEMS + arm }
        val blades = others.mapNotNull { ARMS.getOrNull(it - ARM_ITEMS) }
        small(blades, x, y + half - 64f, w)
        small(others.filter { it < ARM_ITEMS }.map { GUNS[it] }, x, y + h - 64f, w)
    }

    private class Name(val name: String, val letters: Cut)
    private class Weapon(val name: String, val icon: Cut, val letters: Cut)

    private fun Pen.arm(it: Weapon?, x: Float, y: Float, w: Float, h: Float) {
        brush(x, y, w)
        if (it == null) return
        val letters = min(60f * tall, h * .3f)
        val room = h - letters - 66f
        val k = min(w * .8f / it.icon.w, room / it.icon.h)
        if (!cut(it.letters, x, y + 8f, it.letters.w * letters / it.letters.h, letters, GILT)) label(it.name, x, y + 46f, 40f, GILT, bold = true, width = w)
        cut(it.icon, x + (w - it.icon.w * k) / 2, y + 6f + letters + (room - it.icon.h * k) / 2, it.icon.w * k, it.icon.h * k)
    }

    private fun Pen.small(them: List<Weapon>, x: Float, y: Float, w: Float) {
        if (them.isEmpty()) return
        val step = w / max(them.size, 4)
        for ((i, it) in them.withIndex()) {
            val k = min((step - 10f) / it.icon.w, 54f / it.icon.h)
            val left = x + i * step + (step - it.icon.w * k) / 2
            val top = y + (56f - it.icon.h * k) / 2
            if (cut(it.icon, left, top, it.icon.w * k, it.icon.h * k)) cut(it.icon, left, top, it.icon.w * k, it.icon.h * k, DIMMED)
            else label(it.name, x + i % 2 * w / 2, y + 26f + i / 2 * 32f, CAPTION, FAINT, bold = true, width = w / 2 - 10f)
        }
    }

    /** What he can do with the devil arm in his hand, with the buttons, as the game's menu has it. */
    private fun Pen.moves(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = DevilMayCryFrame(v)
        onTap(x, y, w, h, holds = false) { moves = false }
        // The other one with Alastor has all that belongs to it.
        val held = if (panel.held == 4) 1 else panel.held
        val known = MOVES.filter { (it.arm < 0 || it.arm == held) && (it.bit < 0 || panel.powers ushr it.bit and 1 != 0) }
        val shown = known.filter { move -> known.none { it.better == move } }
        val columns = if (shown.size > 5) 2 else 1
        val rows = (shown.size + columns - 1) / columns
        val step = min(h / rows.coerceAtLeast(1), 120f)
        val wide = w / columns
        for ((i, move) in shown.withIndex()) {
            val left = x + i / rows * wide
            val top = y + i % rows * step
            val high = min(step * .5f, 54f)
            if (!cut(move.letters, left, top, min(move.letters.w * high / move.letters.h, wide - 10f), high, if (move.arm < 0) SILVER else bright(ARM_COLOURS[held.coerceIn(ARM_COLOURS.indices)])))
                label(move.name, left + 6f, top + high * .74f, 34f, SILVER, bold = true, width = wide - 16f)
            press(move.press, left + 14f, top + high + (step - high) * .44f, min((step - high) * .8f, 50f))
        }
    }

    /** What to press, from left to right, with signs [k] high. */
    private fun Pen.press(input: String, from: Float, y: Float, k: Float) {
        var x = from
        for (c in input) {
            when (c) {
                'R' -> { padButton("r1", x, y - k / 2, k); x += k * 1.46f }
                'L' -> { padButton("l1", x, y - k / 2, k); x += k * 1.46f }
                'O' -> { padButton("circle", x, y - k / 2, k); x += k }
                'T' -> { padButton("triangle", x, y - k / 2, k); x += k }
                'X' -> { padButton("cross", x, y - k / 2, k); x += k }
                'S' -> { padButton("square", x, y - k / 2, k); x += k }
                'f' -> { padStick(x + k / 2, y, k, 0f, -1f); x += k }
                'b' -> { padStick(x + k / 2, y, k, 0f, 1f); x += k }
                's' -> { padStick(x + k / 2, y, k, 1f, 0f); x += k }
                'd' -> { padStick(x + k / 2, y, k, 0f, 0f); x += k }
                '+' -> { label("+", x + k * .3f, y + k * .3f, k * .8f, FAINT, CENTER, bold = true); x += k * .6f }
                else -> WORDS[c]?.let { (word, wide) -> label(word, x, y + 11f, 30f, FAINT, bold = true, width = wide - 8f); x += wide }
            }
            x += 4f
        }
    }

    // ---- The bag ----

    private fun Pen.bag(v: GamePanelFrame, y: Float, h: Float) {
        val panel = DevilMayCryFrame(v)
        val icon = min(h, 112f)
        val step = 150f
        for ((i, thing) in BAG.withIndex()) {
            val x = LEFT + i * step
            val count = panel.itemCount(thing.first)
            // The blue orb is there in four parts.
            val cut = if (thing.first == BLUE_ORB) BLUE_ORBS[count.coerceIn(1, 4) - 1] else thing.second
            val size = icon * .78f
            val top = y + (h - size) / 2
            if (!cut(cut, x - 6f, top, size, size)) disc(x + size / 2, top + size / 2, size * .32f, thing.third)
            else if (count == 0) cut(cut, x - 6f, top, size, size, DIMMED)
            val text = if (thing.first == BLUE_ORB) "$count/4" else "$count"
            if (count == 0) label(text, x + step - 14f, top + size * .76f, 42f, FAINT, RIGHT, bold = true)
            else number(text, x + step - 14f, top + size * .3f, 46f, step - size + 8f)
        }
        val keys = (0 until DevilMayCryFrame.KEYS).map { panel.key(it) }.takeWhile { it != 0 }.mapNotNull { KEY_CUTS[it] }
        if (keys.isEmpty()) return
        val from = LEFT + BAG.size * step + 14f
        val room = RIGHT_EDGE - from
        val rows = if (keys.size > 4) 2 else 1
        val each = room / max((keys.size + rows - 1) / rows, if (rows == 1) 4 else 6)
        for ((i, cut) in keys.withIndex()) {
            val row = i * rows / keys.size
            val column = i - (row * keys.size + rows - 1) / rows
            val k = min((each - 6f) / cut.w, h / rows * .9f / cut.h)
            cut(cut, from + column * each + (each - cut.w * k) / 2, y + (row + .5f) * h / rows - cut.h * k / 2, cut.w * k, cut.h * k)
        }
    }

    private class Move(val name: String, val arm: Int, val bit: Int, val letters: Cut, val press: String, val better: Move? = null)

    companion object {
        /** After this time without the game's pictures the page comes without them. */
        const val WAIT_MS = 4000L

        /** Whether the door with this number of a lock has been opened. */
        fun isOpen(v: GamePanelFrame, lock: Int): Boolean =
            lock in 0 until 64 && DevilMayCryFrame(v).doorLocks(lock / 32) and (Int.MIN_VALUE ushr lock % 32) != 0

        private const val LEFT = 14f
        private const val SPLIT = 846f
        private const val RIGHT_EDGE = 1266f
        private const val CAPTION = 27f

        private const val PIECE = 12
        private const val DOOR = 7
        private const val NO_GOAL = -100
        private const val BLUE_ORB = 5

        /** Of the devil trigger. */
        private const val RUNE = 120
        private const val RUNES = 10

        /** The map's scale after a tap, and the most without one. */
        private const val NEAR = 1.7f
        private const val FLOOR_LIST = 96f

        private val GROUND = 0xff050508.toInt()
        private val BLACK = 0xff000000.toInt()
        private val SILVER = 0xffdcdce2.toInt()
        private val GILT = 0xffe8d25a.toInt()
        private val FAINT = 0xff8b8b94.toInt()
        private val DIMMED = 0xa008070a.toInt()
        private val STEEL = 0xff77787f.toInt()
        private val CRIMSON = 0xffc21c4c.toInt()
        private val CYAN = 0xff38e6e0.toInt()

        // Of the bars, as the game has them.
        private val LIFE = 0xff52b514.toInt()
        private val HALF = 0xffe07e00.toInt()
        private val LOW = 0xff8a0000.toInt()
        private val FOE = 0xffffc934.toInt()
        private val UNLIT = 0xff2c2d36.toInt()

        /** The colours that the game's map has for rooms: of earlier missions, of this one, and where this one leads. */
        private val ROOM_COLOURS = intArrayOf(0x8c3440c0.toInt(), 0x8c8c8c94.toInt(), 0x9c30b040.toInt())
        private val IN_ROOM = 0xa8d03030.toInt()
        private val DOOR_OPEN = 0xffd2d28c.toInt()
        private val DOOR_RED = 0xffff4a3c.toInt()
        private val DOOR_GREEN = 0xff4ce060.toInt()

        private val LETTERINGS = setOf("menu", "arms0", "arms1", "title0", "title1", "moves", "foes0", "foes1", "foes2")

        private val NAME = Cut("card", 70, 78, 440, 182)
        private val TASK = Cut("card", 52, 336, 460, 396)

        private val BRUSH = Cut("menu", 0, 0, 205, 14)
        private val MISTS = arrayOf(Cut("mist", 0, 132, 118, 256), Cut("mist", 132, 140, 256, 256))
        private val HEAD = Cut("bar", 154, 0, 234, 52)
        private val CAP = Cut("bar", 72, 10, 112, 58)
        private val RAIL = Cut("bar", 0, 10, 72, 58)
        private val STRIP = Cut("bar", 2, 0, 150, 10)
        private val FOE_FRAME = Cut("foe", 0, 0, 256, 24)
        private val RED_ORB = Cut("orbs", 122, 0, 158, 56)
        private val ARROW = Cut("title2", 0, 128, 30, 158)

        /** The runes with a glow around them, and then the same without. */
        private val RUNE_PLACES = arrayOf(
            112 to 10, 112 to 45, 147 to 52, 182 to 52, 217 to 52, 0 to 58, 35 to 58, 70 to 58, 105 to 80, 140 to 87,
            175 to 87, 210 to 87, 0 to 93, 35 to 93, 70 to 93, 105 to 115, 140 to 122, 175 to 122, 210 to 122, 0 to 128,
        )

        private const val FIGURE_ORDER = "0123456789+x:/"
        private const val FIGURE = .62f
        private val FIGURES = arrayOf(
            168 to 0, 200 to 0, 168 to 40, 200 to 40, 0 to 48, 32 to 48, 64 to 48, 96 to 56, 128 to 56, 160 to 80, 192 to 80, 224 to 80, 0 to 88, 32 to 88,
        )

        /** "Unknown", then the castle, the garden, the ship and the underworld. */
        private val TITLES = arrayOf(
            Cut("title0", 0, 64, 176, 128), Cut("title0", 128, 128, 248, 192), Cut("title0", 0, 128, 128, 192),
            Cut("title0", 0, 192, 104, 256), Cut("title0", 0, 0, 224, 64),
        )
        private val TITLE_OF = intArrayOf(0, 1, 2, 1, 4, 3)
        private val NAMES = arrayOf("Unknown", "Castle", "Garden", "Ship", "Underworld")

        /** From the third one below the ground up. */
        private val FLOORS = arrayOf(
            Cut("title0", 176, 64, 240, 112), Cut("title0", 104, 192, 168, 240), Cut("title0", 168, 192, 232, 240),
            Cut("title1", 0, 0, 64, 48), Cut("title1", 64, 0, 128, 48), Cut("title1", 128, 0, 192, 48), Cut("title1", 192, 0, 256, 48),
            Cut("title1", 0, 48, 64, 96), Cut("title1", 64, 48, 128, 96),
        )

        /** In the order of the game's menu, which has the name of the first one for the last one too. */
        private val ARMS = arrayOf(
            Weapon("Force Edge", Cut("arms2", 104, 120, 208, 180), Cut("arms0", 0, 192, 173, 256)),
            Weapon("Alastor", Cut("arms2", 130, 0, 250, 60), Cut("arms1", 0, 118, 144, 172)),
            Weapon("Ifrit", Cut("arms2", 130, 60, 240, 120), Cut("arms0", 176, 124, 256, 180)),
            Weapon("Force Edge", Cut("arms2", 0, 0, 130, 78), Cut("arms0", 0, 120, 176, 184)),
        )

        /** The number in his bag of the first of them. */
        private const val ARM_ITEMS = 5

        /** By their number in his bag. */
        private val GUNS = arrayOf(
            Weapon("Handgun", Cut("arms2", 0, 134, 92, 184), Cut("arms1", 0, 176, 128, 226)),
            Weapon("Shotgun", Cut("arms2", 0, 78, 104, 134), Cut("arms1", 128, 176, 256, 226)),
            Weapon("Needlegun", Cut("arms2", 92, 180, 184, 230), Cut("arms1", 0, 60, 150, 110)),
            Weapon("Grenadegun", Cut("arms2", 0, 184, 92, 234), Cut("arms1", 0, 0, 168, 56)),
            Weapon("Nightmare-\u03b2", Cut("arms3", 0, 0, 92, 50), Cut("arms0", 0, 64, 192, 120)),
        )

        /** The gun in his bag that has this number in his hand. */
        private val GUN_OF = intArrayOf(-1, 0, 1, 3, 4, 2)
        private val ARM_COLOURS = intArrayOf(0xffc8c8d0.toInt(), 0xff3f8cff.toInt(), 0xffff6428.toInt(), 0xffc8c8d0.toInt(), 0xff3f8cff.toInt())

        /** The words for his fighting, from the lowest. */
        private val STYLES = arrayOf(
            "Dull" to Cut("words", 68, 208, 152, 255), "Cool" to Cut("words", 72, 156, 172, 208), "Bravo" to Cut("words", 68, 108, 184, 156),
            "Absolute" to Cut("words", 40, 50, 188, 108), "Stylish" to Cut("words", 16, 0, 256, 56),
        )

        /** Those who can have a bar, by their number in the game's files from 1. */
        private val FOES = mapOf(
            9 to Name("Phantom", Cut("foes2", 0, 168, 128, 216)), 11 to Name("Nelo Angelo", Cut("foes1", 0, 0, 168, 56)),
            13 to Name("Griffon", Cut("foes2", 136, 96, 248, 152)),
            18 to Name("Nightmare", Cut("foes1", 0, 112, 152, 168)),
            20 to Name("Mundus", Cut("foes2", 136, 0, 256, 48)),
        )

        private val BAG = arrayOf(
            Triple(0, Cut("things0", 112, 112, 168, 168), 0xff3fae3f.toInt()), Triple(1, Cut("things0", 168, 112, 224, 168), 0xffa040a8.toInt()),
            Triple(2, Cut("things0", 0, 168, 56, 224), 0xffd09a40.toInt()), Triple(3, Cut("things0", 56, 168, 112, 224), 0xff3a78b8.toInt()),
            Triple(4, Cut("things0", 56, 56, 112, 112), 0xffa8a82c.toInt()), Triple(BLUE_ORB, Cut("things0", 56, 112, 112, 168), 0xff2050c0.toInt()),
        )
        private val BLUE_ORBS = arrayOf(
            Cut("things0", 112, 56, 168, 112), Cut("things0", 168, 56, 224, 112), Cut("things0", 0, 112, 56, 168), Cut("things0", 56, 112, 112, 168),
        )

        private fun keys(group: Int, sheet: String, vararg cuts: IntArray?) =
            cuts.withIndex().filter { it.value != null }.associate { (i, c) -> (group shl 8 or i) to Cut(sheet, c!![0], c[1], c[2], c[3]) }

        /** What he has to carry with him, by the game's groups and numbers. */
        private val KEY_CUTS: Map<Int, Cut> =
            keys(1, "things0", intArrayOf(169, 0, 225, 56), intArrayOf(0, 56, 56, 112)) +
                mapOf(
                    (2 shl 8 or 14) to Cut("things0", 99, 0, 169, 56), (2 shl 8 or 15) to Cut("things0", 0, 0, 99, 56),
                    (2 shl 8 or 16) to Cut("things0", 112, 168, 168, 224), (2 shl 8 or 17) to Cut("things0", 168, 168, 224, 224),
                ) +
                keys(4, "things1", intArrayOf(0, 0, 104, 56), intArrayOf(104, 0, 208, 56), intArrayOf(0, 56, 104, 112), intArrayOf(150, 112, 206, 168),
                    intArrayOf(104, 56, 208, 112), intArrayOf(0, 112, 75, 168), intArrayOf(75, 112, 150, 168)) +
                keys(5, "things2", intArrayOf(70, 0, 126, 56), intArrayOf(126, 0, 182, 56), intArrayOf(182, 0, 238, 56), intArrayOf(0, 56, 56, 112),
                    intArrayOf(56, 56, 112, 112), intArrayOf(112, 56, 168, 112), intArrayOf(0, 0, 70, 56), intArrayOf(168, 56, 224, 112)) +
                keys(6, "things3", intArrayOf(0, 0, 56, 56), intArrayOf(56, 0, 112, 56), intArrayOf(112, 0, 168, 56), intArrayOf(168, 0, 224, 56),
                    intArrayOf(0, 56, 56, 112), null, intArrayOf(56, 56, 112, 112))

        /** With the room they take. */
        private val WORDS = mapOf('a' to ("AIR" to 66f), 'h' to ("HOLD" to 96f), 'w' to ("WALL" to 92f), 't' to ("DEVIL" to 100f), 'o' to ("/" to 22f))

        private val MOVES: List<Move> = run {
            fun name(x: Int, y: Int, x2: Int, y2: Int) = Cut("moves", x, y, x2, y2)
            val stinger = Move("Stinger", 1, 28, name(0, 56, 208, 112), "R+fO")
            val vortex = Move("Vortex", 1, 26, name(200, 192, 392, 240), "tadO")
            val kick = Move("Kick 13", 2, 21, name(216, 0, 432, 48), "R+fO")
            val meteor = Move("Meteor", 2, 19, name(200, 144, 400, 192), "tR+bO")
            listOf(
                Move("Devil Trigger", -1, -1, name(0, 328, 152, 376), "L"),
                Move("High Time", -1, -1, name(0, 376, 144, 432), "R+bO"),
                Move("Roll", -1, -1, name(432, 0, 512, 48), "R+sT"),
                Move("Kick Jump", -1, -1, name(336, 288, 488, 336), "waT"),
                Move("Air Hike", 1, 30, name(144, 400, 272, 448), "aT"), Move("Round Trip", 1, 29, name(168, 288, 336, 336), "hO"),
                stinger, Move("Stinger 2", 1, 27, name(0, 0, 216, 56), "R+fO", stinger),
                vortex, Move("Vortex 2", 1, 25, name(208, 96, 408, 144), "tadO", vortex),
                Move("Air Raid", 1, 24, name(367, 240, 511, 288), "taRXoS"),
                Move("Rolling Blaze", 2, 23, name(0, 112, 200, 168), "dT"), Move("Magma Drive", 2, 22, name(0, 216, 184, 272), "R+bO"),
                kick, Move("Kick 13 2", 2, 20, name(216, 48, 432, 96), "R+fO", kick),
                meteor, Move("Meteor 2", 2, 18, name(0, 168, 200, 216), "tR+bO", meteor),
                Move("Inferno", 2, 17, name(400, 144, 512, 200), "tadO"),
            )
        }
    }
}
