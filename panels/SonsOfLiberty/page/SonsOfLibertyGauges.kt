// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Rect
import com.armsx2.gamepanel.Pen.Companion.BLACK
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.sin

/** Metal Gear Solid 2: the radar, his life, breath and grip, and the weapon and the item in use. */
internal class SonsOfLibertyGauges(val radarDepth: Float) : GameGauges() {
    // ---- The game's pictures ---------------------------------------------------------------------

    override val ofScene: Int get() = WALLS

    override fun stays(name: String): Boolean = name != "walls"

    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> = buildMap {
        for (name in arrayOf("walls", "gear", "noise")) textures[name]?.let { put(name, it) }
        textures["type"]?.let { put("letters", enlarged(it)) }
    }

    /** The lettering is drawn many times as large as it is, so its shapes get edges of their own. */
    private fun enlarged(type: Bitmap): Bitmap {
        val large = blank(LETTERS.columns * LETTERS.width, 3 * LETTERS.height)
        val canvas = Canvas(large)
        val filter = Paint(Paint.FILTER_BITMAP_FLAG)
        for (i in LETTERS.characters.indices) {
            // Each on its own, without the empty column at its right, because the next one begins right after that.
            val x = i % LETTERS.columns * LETTERS.width
            val y = i / LETTERS.columns * LETTERS.height
            val target = Rect(x, y, x + LETTERS.width - ENLARGED, y + LETTERS.height)
            canvas.drawBitmap(type, Rect(x / ENLARGED, y / ENLARGED, target.right / ENLARGED, target.bottom / ENLARGED), target, filter)
        }
        val pixels = IntArray(large.width * large.height)
        large.getPixels(pixels, 0, large.width, 0, 0, large.width, large.height)
        for (i in pixels.indices) pixels[i] = ((4 * (pixels[i] ushr 24) - 300).coerceIn(0, 255) shl 24) or 0xffffff
        large.setPixels(pixels, 0, large.width, 0, 0, large.width, large.height)
        return large
    }

    // ---- Drawing ---------------------------------------------------------------------------------

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        addAll(listOf(Item.Health, Item.Weapon, Item.Ammunition))
        // Without the walls there is less on the page than on the game's own radar.
        if ("walls" in pictures) add(Item.Map)
    }

    override val bar = BarColours(GROUND, TEXT, GREEN)

    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        var y = floor(top / 8) * 8
        while (y < bottom) {
            line(left, y, right, y, 0xff0a1715.toInt(), 3f)
            y += 8
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = SonsOfLibertyFrame(v)
        val phase = AlertPhase.entries.getOrElse(panel.phase) { AlertPhase.None }
        val others = List(panel.others) { OtherGauge(v, it) }
        val weapon = InUse(v, 0)
        val item = InUse(v, 1)
        if (panel.radar == 0) {
            // The game shows no radar now, so the rest has the room.
            life(v, MAP_LEFT, sideLeft - 24f - MAP_LEFT)
            others(others)
            val width = (sideLeft + sideWidth - MAP_LEFT - 24f) / 2
            slot("WEAPON", weapon, panel.held, MAP_LEFT, mapTop, width, mapHeight, panel.clip, panel.magazine)
            slot("ITEM", item, panel.equipped, MAP_LEFT + width + 24f, mapTop, width, mapHeight)
            return
        }
        life(v, MAP_LEFT, phaseLeft - 24f - MAP_LEFT)
        others(others)
        if (panel.radar and WITH_WALLS_OR_MARKS != 0) {
            frame(MAP_LEFT, mapTop, mapWidth, mapHeight)
            map(v, phase)
            if (phase != AlertPhase.None) phase(phase, panel.alarm, phaseLeft, band, MAP_LEFT + mapWidth - phaseLeft, bandHeight)
        } else {
            noMap(v, phase)
        }
        val first = pick(350f, 456f)
        slot("WEAPON", weapon, panel.held, sideLeft, mapTop, sideWidth, first, panel.clip, panel.magazine)
        slot("ITEM", item, panel.equipped, sideLeft, mapTop + first + 16f, sideWidth, mapHeight - first - 16f)
    }

    /** His life, with his breath below it while the game shows that. */
    private fun Pen.life(v: GamePanelFrame, x: Float, width: Float) {
        val panel = SonsOfLibertyFrame(v)
        val weak = panel.weak != 0
        val size = pick(34f, 54f)
        write("LIFE", x, band, size, TEXT, pick(150f, 220f))
        write("${panel.health}", x + width, band, size, if (weak) ORANGE else TEXT, pick(150f, 220f), RIGHT)
        val full = panel.capacity.coerceAtLeast(1)
        val height = if (panel.breathCap > 0) pick(20f, 36f) else pick(38f, 72f)
        level(x, band + pick(38f, 62f), width, height, panel.health * 1000 / full, if (weak) ORANGE else 0xff007896.toInt(),
            if (weak) ORANGE else 0xff80c882.toInt())
        if (panel.breathCap == 0) return
        write("O2", x, band + pick(60f, 108f), pick(26f, 42f), TEXT, pick(60f, 90f))
        level(x + pick(60f, 96f), band + pick(62f, 110f), width - pick(60f, 96f), pick(20f, 36f), panel.breath, 0xff48448a.toInt(), 0xffb2a5a6.toInt())
    }

    /** The game's other gauges share the corner beside the phase. */
    private fun Pen.others(all: List<OtherGauge>) {
        val pitch = bandHeight / all.size.coerceAtLeast(2)
        all.forEachIndexed { i, gauge ->
            val y = band + i * pitch
            write(gauge.name.uppercase(Locale.US), sideLeft, y, pitch * .55f, TEXT, sideWidth)
            level(sideLeft, y + pitch * .54f, sideWidth, pitch * .36f, gauge.level, gauge.from, gauge.to)
        }
    }

    /** A bar that goes from one colour to the other over its whole width, filled up to [level] thousandths. */
    private fun Pen.level(x: Float, y: Float, width: Float, height: Float, level: Int, from: Int, to: Int) {
        box(x, y, width, height, BLACK, 0f)
        val step = (width - 6) / STEPS
        for (i in 0 until STEPS) {
            val part = (level * STEPS / 1000f - i).coerceIn(0f, 1f)
            if (part > 0) box(x + 3 + i * step, y + 3, step * part + if (part == 1f && i < STEPS - 1) 1f else 0f, height - 6, blend(from, to, i / (STEPS - 1f)), 0f)
        }
    }

    private fun Pen.frame(x: Float, y: Float, width: Float, height: Float, color: Int = WINDOW) {
        box(x - 4, y - 4, width + 8, height + 8, BLACK, 0f)
        box(x, y, width, height, color, 0f)
    }

    // ---- The radar -------------------------------------------------------------------------------

    /**
     * The radar in the game's own form: walls, doors, fields of view and marks around the player. Like there, a pixel is
     * wider than it is high, for which a high page has no need, and what is on another floor is darker.
     */
    private fun Pen.map(v: GamePanelFrame, phase: AlertPhase) {
        canvas.save()
        path.rewind()
        path.moveTo(MAP_LEFT, mapTop)
        path.lineTo(MAP_LEFT + mapWidth, mapTop)
        path.lineTo(MAP_LEFT + mapWidth, mapTop + mapHeight)
        path.lineTo(MAP_LEFT, mapTop + mapHeight)
        path.close()
        canvas.clipPath(path)
        val soliton = SolitonReading(v)
        val near = if (phase == AlertPhase.Caution) 0xff82960a.toInt() else 0xff00a048.toInt()
        val far = if (phase == AlertPhase.Caution) 0xff1f260a.toInt() else 0xff0a3228.toInt()
        if (SonsOfLibertyFrame(v).radar and WITH_WALLS != 0) {
            walls(v, far, elsewhere = true)
            for (door in soliton.doors) if (door.elsewhere && !door.locked) door(door, far)
            walls(v, near, elsewhere = false)
            for (door in soliton.doors) if (door.locked || !door.elsewhere) door(door, if (door.locked) 0xfff02040.toInt() else near)
        }
        for (blip in soliton.blips) if (blip.sees) view(blip)
        for (blip in soliton.blips.sortedBy { if (it.kind == 0) 1 else 0 }) if (blip.away) arrow(blip) else mark(blip)
        canvas.restore()
    }

    /** The radar covers 20000 units across. The European game covers the same distance in both directions. */
    private fun Pen.across(x: Float) = mapX + x * (mapWidth / 20000f)
    private fun Pen.along(y: Float) = mapY + y * (mapHeight / radarDepth)

    private fun Pen.walls(v: GamePanelFrame, color: Int, elsewhere: Boolean) {
        val panel = SonsOfLibertyFrame(v)
        val walls = pictures.numbers("walls") ?: return
        val turn = panel.facing * Math.PI / 2048
        val sine = sin(turn).toFloat()
        val cosine = cos(turn).toFloat()
        val x = panel.east.toFloat()
        val z = -panel.north.toFloat()
        val y = panel.height.toFloat()
        val top = mapTop
        val right = MAP_LEFT + mapWidth
        val bottom = top + mapHeight
        for (i in walls.indices step WALL_NUMBERS) {
            if (panel.roomsShown ushr walls[i + 8].toInt() and 1 == 0) continue
            val dx = walls[i] - x
            val dz = walls[i + 1] - z
            val dx2 = walls[i + 4] - x
            val dz2 = walls[i + 5] - z
            val px = across(dx * cosine + dz * sine)
            val py = along(dz * cosine - dx * sine)
            val px2 = across(dx2 * cosine + dz2 * sine)
            val py2 = along(dz2 * cosine - dx2 * sine)
            if (min(px, px2) > right || maxOf(px, px2) < MAP_LEFT || min(py, py2) > bottom || maxOf(py, py2) < top) continue
            val other = (walls[i + 3] < y - 1250 && walls[i + 7] < y - 1250) || (walls[i + 2] > y + 500 && walls[i + 6] > y + 500)
            if (other == elsewhere) line(px, py, px2, py2, color, pixel)
        }
    }

    private fun Pen.door(door: SolitonReading.Door, color: Int) =
        line(across(door.x), along(door.y), across(door.x2), along(door.y2), color, pixel)

    /** A field of view, brightest close to the one who looks. As in the game it begins a little in front of him. */
    private fun Pen.view(blip: SolitonReading.Blip) {
        val color = when (blip.kind) {
            0 -> 0x04ff86
            2 -> 0xeb201e
            3 -> 0xebff1e
            else -> 0x04dad7
        }
        fill((if (blip.elsewhere) 4 else 18) shl 24 or color)
        fun edge(part: Float, corners: IntProgression, to: (Float, Float) -> Unit) {
            for (k in corners) {
                val angle = (blip.direction / 4096f + (k.toFloat() / CORNERS - .5f) * blip.angle / 16f) * 2 * Math.PI
                to(across(blip.x + sin(angle).toFloat() * blip.reach * part), along(blip.y + cos(angle).toFloat() * blip.reach * part))
            }
        }
        // Many layers, each reaching a little further than the one before, make it fade out.
        for (layer in 1..LAYERS) {
            path.rewind()
            edge(VIEW_BEGINS, 0..0, path::moveTo)
            edge(VIEW_BEGINS, 1..CORNERS, path::lineTo)
            edge(VIEW_BEGINS + (1 - VIEW_BEGINS) * layer / LAYERS, CORNERS downTo 0, path::lineTo)
            path.close()
            canvas.drawPath(path, paint)
        }
    }

    private fun Pen.mark(blip: SolitonReading.Blip) {
        val x = across(blip.x)
        val y = along(blip.y)
        val color = when {
            blip.kind == 0 -> 0xffc8c8c8.toInt()
            blip.always -> 0xff5050fa.toInt()
            blip.found -> if (blip.elsewhere) 0xff282800.toInt() else 0xffa0a000.toInt()
            else -> if (blip.elsewhere) 0xff782000.toInt() else 0xffff1e00.toInt()
        }
        if (blip.heard) {
            stroke(color, 3f)
            canvas.drawCircle(x, y, 34f, paint)
        }
        val w = (if (blip.kind == 0) 2.2f else 3f) * pixel
        val h = w * pick(.86f, 1f)
        box(x - w / 2, y - h / 2, w, h, color, 0f)
    }

    /** Points to where he has to go. */
    private fun Pen.arrow(blip: SolitonReading.Blip) {
        val dx = across(blip.x) - mapX
        val dy = along(blip.y) - mapY
        val length = hypot(dx, dy).coerceAtLeast(1f)
        val sideX = -dy / length * 3 * pixel
        val sideY = dx / length * 3 * pixel
        fill(0xc0b4b6b4.toInt())
        path.rewind()
        path.moveTo(mapX + dx, mapY + dy)
        path.lineTo(mapX + dx * .8f + sideX, mapY + dy * .8f + sideY)
        path.lineTo(mapX + dx * .8f - sideX, mapY + dy * .8f - sideY)
        path.close()
        canvas.drawPath(path, paint)
    }

    // ---- The phase -------------------------------------------------------------------------------

    private class PhaseLook(val word: String, val text: Int, val ground: Int, val bar: Int, val note: String)

    private fun look(phase: AlertPhase) = when (phase) {
        AlertPhase.None, AlertPhase.Alert -> PhaseLook("ALERT", 0xffdc0a14.toInt(), 0xff1e0305.toInt(), 0xff8c050a.toInt(), "RADAR : NO USE")
        AlertPhase.Evasion -> PhaseLook("EVASION", 0xffff6e00.toInt(), 0xff1e0b02.toInt(), 0xff9b2e00.toInt(), "RADAR : NO USE")
        AlertPhase.Caution -> PhaseLook("CAUTION", 0xffb8c000.toInt(), 0xff0c1203.toInt(), 0xff466e00.toInt(), "RADAR : NORMAL")
        AlertPhase.Jammed -> PhaseLook("JAMMING", 0xff14a046.toInt(), 0xff031608.toInt(), 0xff09672c.toInt(), "RADAR : NO USE")
    }

    /** The word for the phase, and below it how much of the phase is left. */
    private fun Pen.phase(phase: AlertPhase, alarm: Int, x: Float, y: Float, width: Float, height: Float) {
        val look = look(phase)
        box(x - 4, y - 4, width + 8, height + 8, BLACK, 0f)
        box(x, y, width, height, look.ground, 0f)
        val strip = height * .36f
        write(look.word, x + width / 2, y + height * .06f, height * .5f, look.text, width * .94f, CENTER, wide = true)
        box(x, y + height - strip, width, strip, BLACK, 0f)
        box(x, y + height - strip, width * alarm / 1000, strip, look.bar, 0f)
        write(look.note, x + width / 2, y + height - strip * .92f, strip * .84f, blend(look.text, TEXT, .35f), width * .94f, CENTER)
    }

    /** Where the game has only the word for the phase, that has the radar's place. */
    private fun Pen.noMap(v: GamePanelFrame, phase: AlertPhase) {
        val panel = SonsOfLibertyFrame(v)
        frame(MAP_LEFT, mapTop, mapWidth, mapHeight, blend(look(phase).ground, WINDOW, .3f))
        if (phase == AlertPhase.Jammed) pictures.cell(canvas, "noise", panel.alarm % NOISES, NOISES, 120, 104, MAP_LEFT, mapTop, mapWidth, mapHeight)
        val height = pick(300f, 360f)
        phase(phase, panel.alarm, MAP_LEFT + 60f, mapY - height / 2, mapWidth - 120f, height)
    }

    // ---- Weapon and item -------------------------------------------------------------------------

    /** A box like the game's own, with its picture of what is in use and the rounds in a weapon one by one. */
    private fun Pen.slot(title: String, use: InUse, picture: Int, x: Float, y: Float, width: Float, height: Float, rounds: Int = 0, magazine: Int = 0) {
        frame(x, y, width, height)
        val head = pick(40f, 52f)
        box(x, y, width, head, BLACK, 0f)
        write(title, x + 14f, y + 6f, pick(28f, 40f), GREEN, 200f)
        if (use.name.isEmpty()) {
            write("NONE", x + width / 2, y + 20f + height / 2 - 24f, 48f, DIM, width, CENTER)
            return
        }
        // The text and the rounds take what they need of the box, and the picture has the rest, in the game's proportion.
        val large = width > 1.5f * sideWidth
        val size = if (large) pick(76f, 88f) else pick(42f, 52f)
        // Beside the map of a high page there is less room, and the number has a row of its own.
        val twoRows = high && !large && use.most > 0
        val text = if (twoRows) 2 * size + 10f else size
        val below = if (magazine == 0) text + 20f else if (large) pick(270f, 330f) else text + pick(106f, 134f)
        val room = height - head - below
        val along = min(room / GEAR_HEIGHT, (width - 8f) / (GEAR_WIDTH * PIXEL_SHAPE))
        val across = along * PIXEL_SHAPE
        pictures.cell(canvas, "gear", picture, GEAR_COLUMNS, GEAR_WIDTH, GEAR_HEIGHT, x + (width - GEAR_WIDTH * across) / 2,
            y + head + (room - GEAR_HEIGHT * along) / 2, GEAR_WIDTH * across, GEAR_HEIGHT * along)
        val line = y + height - below
        write(use.name.uppercase(Locale.US), x + 14f, line, size, TEXT, if (use.most > 0 && !twoRows) width * .46f else width - 28f)
        if (use.most > 0) {
            val empty = use.left == 0
            write(if (empty) "EMPTY" else "${use.left}/${use.most}", x + width - 14f, line + text - size, size, if (empty) RED else TEXT,
                if (twoRows) width - 28f else width * .5f - 20f, RIGHT)
        }
        if (magazine == 0) return
        val pitch = min(width / 13, (width - 28f) / magazine)
        val left = x + (width - pitch * magazine) / 2
        val top = line + text + 14f
        for (i in 0 until magazine)
            box(left + i * pitch + pitch * .15f, top, pitch * .7f, y + height - 22f - top, if (i < rounds) 0xffa8c4c0.toInt() else 0xff16302e.toInt(), 0f)
    }

    // ---- Lettering -------------------------------------------------------------------------------

    /** Text in the game's lettering from the upper edge [y] on, narrower where it would be wider than [width]. */
    private fun Pen.write(
        s: String, x: Float, y: Float, size: Float, color: Int, width: Float, align: Paint.Align = Paint.Align.LEFT, wide: Boolean = false,
    ) {
        val natural = pictures.width(LETTERS, s).toFloat() / LETTERS.width
        val cell = min(size * if (wide) 1.5f else .95f, width / natural.coerceAtLeast(.1f))
        val left = when (align) {
            RIGHT -> x - natural * cell
            CENTER -> x - natural * cell / 2
            else -> x
        }
        if (!pictures.text(canvas, LETTERS, s, left, y, cell, size, color))
            label(s, x, y + size * .82f, size, color, align, bold = true, width = width)
    }

    private fun blend(from: Int, to: Int, part: Float): Int {
        fun mix(shift: Int) = ((from ushr shift and 255) * (1 - part) + (to ushr shift and 255) * part).toInt() shl shift
        return 255 shl 24 or mix(16) or mix(8) or mix(0)
    }

    private companion object {
        /** The part of the pictures with the walls: the first one after the disc's. */
        const val WALLS = GamePanelNative.DISC_PART shl 1
        const val WALL_NUMBERS = 9

        /** The bits of [Field.Radar]. */
        const val WITH_WALLS = 2
        const val WITH_WALLS_OR_MARKS = 6

        const val GROUND = 0xff050d0c.toInt()
        const val WINDOW = 0xff03201e.toInt()
        const val TEXT = 0xffc8c8c8.toInt()
        const val DIM = 0xff4a625e.toInt()
        const val GREEN = 0xff4fae8c.toInt()
        const val ORANGE = 0xffe88420.toInt()
        const val RED = 0xffff3c28.toInt()

        /** The band over the page, and the radar below it. */
        val Pen.band get() = pick(32f, -98f)
        val Pen.bandHeight get() = pick(80f, 146f)
        val Pen.phaseLeft get() = pick(478f, 510f)
        const val MAP_LEFT = 36f
        val Pen.mapTop get() = pick(128f, 66f)
        val Pen.mapWidth get() = pick(861f, 940f)
        val Pen.mapHeight get() = pick(640f, 832f)
        val Pen.mapX get() = MAP_LEFT + mapWidth / 2
        val Pen.mapY get() = mapTop + mapHeight / 2

        /** The width of a line on the game's radar, which is 120 pixels wide. */
        val Pen.pixel get() = mapWidth / 120

        /** A field of view: the layers it is drawn in, the sides of its rim, and the part of its reach that is left out. */
        const val LAYERS = 16
        const val CORNERS = 4
        const val VIEW_BEGINS = 1 / 6f
        const val STEPS = 40

        val Pen.sideLeft get() = pick(921f, 996f)
        val Pen.sideWidth get() = pick(323f, 248f)

        const val NOISES = 3
        const val GEAR_COLUMNS = 8
        const val GEAR_WIDTH = 100
        const val GEAR_HEIGHT = 48

        /** How much wider than high a pixel of the game is on a screen of 4:3. */
        const val PIXEL_SHAPE = 7f / 6

        const val ENLARGED = 4

        /** The game's lettering, from the space on. */
        val LETTERS = Sheet("letters", String(CharArray(96) { ' ' + it }), 32, 12 * ENLARGED, 16 * ENLARGED, shaped = true, gap = 6, space = 24)
    }
}
