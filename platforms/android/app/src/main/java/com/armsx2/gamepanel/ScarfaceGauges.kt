// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import com.armsx2.gamepanel.Pen.Companion.BLACK
import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.DIM
import com.armsx2.gamepanel.Pen.Companion.INK
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import com.armsx2.i18n.I18n
import java.util.Locale
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * Scarface: The World Is Yours: Miami, the islands or the floor of a building with the game's marks, and beside it the money,
 * his health and balls, the heat of the police and the gangs, and what he holds or drives. While the game has no map on its
 * screen, there is none here, and the film's poster has its place.
 */
internal class ScarfaceGauges : GameGauges() {
    override val mapColumns: Int get() = 8

    /** The floors of a building lie over each other, each with a map of the same part of the world. */
    override fun beside(scene: Int, other: Int): Boolean = isFloor(scene) && isFloor(other) && scene / FLOORS == other / FLOORS

    /** The others are made larger as they come. */
    override fun stays(name: String): Boolean = name == "title" || name.startsWith("icon")

    /** The game draws its title brighter than it is in the file. */
    override fun recolour(name: String, pixels: IntArray) {
        if (name != "title") return
        for (i in pixels.indices) {
            val c = pixels[i]
            fun channel(shift: Int) = ((c ushr shift and 0xff) * 5 / 2).coerceAtMost(255) shl shift
            pixels[i] = (c and (255 shl 24)) or channel(16) or channel(8) or channel(0)
        }
    }

    /** What is drawn in one colour gets smooth edges at a larger size. */
    override fun pictures(textures: Map<String, Bitmap>): Map<String, Bitmap> =
        textures.mapValues { (name, image) -> if (name == "map" || stays(name)) image else enlarge(image) }

    /** Four times as large, with the edge of a shape where its alpha is a half. */
    private fun enlarge(image: Bitmap): Bitmap {
        val large = Bitmap.createBitmap(image.width * 4, image.height * 4, Bitmap.Config.ARGB_8888)
        Canvas(large).drawBitmap(image, null, Rect(0, 0, large.width, large.height), Paint(Paint.FILTER_BITMAP_FLAG))
        val pixels = IntArray(large.width * large.height)
        large.getPixels(pixels, 0, large.width, 0, 0, large.width, large.height)
        for (i in pixels.indices) {
            val alpha = (((pixels[i] ushr 24) - 128) * 3 + 128).coerceIn(0, 255)
            pixels[i] = (alpha shl 24) or 0xffffff
        }
        large.setPixels(pixels, 0, large.width, 0, 0, large.width, large.height)
        return large
    }

    private var zoom = 1

    /** The zoom to go back to when the police no longer look for him, or -1 while they do not. */
    private var calm = -1

    /** An area that the police look for him in is wider than the map at first, so its edge would be out of sight. */
    override fun sample(v: GamePanelFrame, now: Long): Boolean {
        val wanted = !isFloor(v[Field.Scene]) && (0 until v[Field.Circles]).any { Circle(v, it).radius > LEAST_AREA }
        if (wanted == calm >= 0) return false
        if (wanted) {
            calm = zoom
            zoom = max(zoom, AREA_ZOOM)
        } else {
            reset()
        }
        return true
    }

    override fun reset() {
        if (calm >= 0) zoom = calm
        calm = -1
    }

    /** The game keeps its small map until the city is on the panel. */
    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Health, Item.Rage, Item.Weapon, Item.Money, Item.Heat) + if (pictures.hasStreets) setOf(Item.Map) else emptySet()

    override val bar = BarColours(BLACK, INK, RED)

    private val Pen.split get() = pick(SPLIT, 790f)

    /** White beside black, as on the film's poster. */
    override fun Pen.ground() {
        canvas.drawColor(BLACK)
        val y = if (high) GamePanelFit.HEIGHT - bottom else 0f
        box(left, y, split - left, GamePanelFit.HEIGHT - 2 * y, PAPER, 0f)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val mapped = v.shows(MAP)
        // The poster is black at the left, and his face looks out of it to the right.
        if (mapped) enlarged(pick(1f, 1.12f), CX, CY, pick(CX, 395f), pick(CY, 263f)) { map(v) }
        else enlarged(pick(1f, 1.15f), CX, CY, pick(CX, 395f), pick(CY, 386f)) { picture("poster", CX - 420, CY - 390, 840f, 840f, BLACK) }
        val edge = pick(EDGE, 1244f)
        enlarged(pick(1f, 1.42f), EDGE, 18f, edge, pick(18f, -112f)) {
            if (!picture("title", EDGE - 278, 18f, 296f, 148f)) label("SCARFACE", EDGE, 118f, 84f, RED, RIGHT, bold = true, width = pick(500f, 290f))
        }
        if (mapped) onTap(left, top, split - left, bottom - top) { zoom = (zoom + 1) % STREET_ZOOMS.size }
        if (v[Field.Vehicle] != 0) onTap(split, top, right - split, bottom - top) { GamePanel.toggleMiles() }

        // In a high page the map is larger, and two parts that can be as wide as it stand below it.
        val below = high && mapped
        if (below) stack(life(v, BLACK, OFF_ON_PAPER), 36f, 722f, 754f, 904f)
        stack(parts(v, if (below) emptyList() else life(v, INK, OFF)), pick(COLUMN, 824f), pick(TOP, 130f), edge, pick(BOTTOM, 904f), inHand(v))
    }

    /**
     * Parts below each other. They share the room, but do not drift apart when there are few. In a high page the [last] ones
     * are at its foot.
     */
    private fun Pen.stack(parts: List<Part>, x: Float, from: Float, right: Float, until: Float, last: List<Part> = emptyList()) {
        val k = pick(1f, 1.15f)
        val all = parts + last
        fun height(of: List<Part>) = of.sumOf { it.height.toDouble() }.toFloat() * k
        val gap = min((until - from - height(all)) / max(1, all.size - 1), 40f)
        var y = from
        all.forEachIndexed { i, part ->
            if (high && i == parts.size) y = until - height(last) - (last.size - 1) * gap
            enlarged(k, x, y) { with(part) { draw(x, y, (right - x) / k) } }
            y += part.height * k + gap
        }
    }

    /** Writes with the game's own letters, on the baseline [y] and as high as [label] would, or with that one without them. */
    private fun Pen.write(
        s: String, x: Float, y: Float, size: Float, color: Int = INK, align: Paint.Align = Paint.Align.LEFT, width: Float = Float.MAX_VALUE,
    ) {
        val wide = pictures.width(LETTERS, s)
        if (wide > 0) {
            val k = min(size * .72f / CAPITAL, width / wide)
            val from = if (align == RIGHT) x - wide * k else x
            if (pictures.text(canvas, LETTERS, s, from, y - BASELINE * k, LETTERS.width * k, LETTERS.height * k, color)) return
        }
        label(s, x, y, size, color, align, bold = true, width = width)
    }

    // ---- The values ----------------------------------------------------------------------------

    private class Part(val height: Float, val draw: Pen.(x: Float, y: Float, w: Float) -> Unit)

    /** His health and balls, where [ink] is the colour of what is written and [off] that of an empty bar. */
    private fun life(v: GamePanelFrame, ink: Int, off: Int): List<Part> = buildList {
        if (v.shows(HEALTH)) {
            add(Part(72f) { x, y, w ->
                val most = v[Field.Capacity].coerceAtLeast(1)
                val low = v[Field.Health] * 4 <= most
                meter("HEALTH", "${percent(v[Field.Health], most)}%", null, x, y, w, 72f, v[Field.Health].toFloat() / most, if (low) RED else ink, ink, off)
            })
        }
        if (v.shows(BALLS)) {
            add(Part(72f) { x, y, w ->
                val full = v[Field.Balls] >= 1000
                val says = if (v[Field.Raging] != 0) "BLIND RAGE" else "${v[Field.Balls] / 10}%"
                meter("BALLS", says, null, x, y, w, 72f, v[Field.Balls] / 1000f, if (full || v[Field.Raging] != 0) RED else GOLD, ink, off)
            })
        }
    }

    /** The money, his [life] unless that is below the map, and who is after him. */
    private fun Pen.parts(v: GamePanelFrame, life: List<Part>): List<Part> = buildList {
        val sums = arrayOf(CASH, BANK, DRUGS).count { v.shows(it) }
        if (sums > 0) add(Part(pick(124f, 12f + 56f * sums)) { x, y, w -> money(v, x, y, w) })
        addAll(life)
        // The game shows a heat only when it is high or somebody is after him.
        if (v.shows(COPS or GANGS)) {
            fun Pen.cops(x: Float, y: Float, w: Float) =
                meter("COPS", "${v[Field.CopHeat] / 10}%", "cops", x, y, w, 64f, v[Field.CopHeat] / 1000f, BLUE, INK, OFF)
            fun Pen.gangs(x: Float, y: Float, w: Float) =
                meter("GANGS", "${v[Field.GangHeat] / 10}%", "gangs", x, y, w, 64f, v[Field.GangHeat] / 1000f, RED, INK, OFF)
            if (!high && v.shows(COPS) && v.shows(GANGS)) {
                add(Part(64f) { x, y, w ->
                    val each = (w - 28) / 2
                    cops(x, y, each)
                    gangs(x + w - each, y, each)
                })
            } else {
                if (v.shows(COPS)) add(Part(64f) { x, y, w -> cops(x, y, w) })
                if (v.shows(GANGS)) add(Part(64f) { x, y, w -> gangs(x, y, w) })
            }
        }
    }

    /** What he drives and what he holds. */
    private fun Pen.inHand(v: GamePanelFrame): List<Part> = buildList {
        val armed = v.shows(WEAPON) && v[Field.Held] != 0
        if (v[Field.Vehicle] != 0) add(Part(pick(136f, 208f)) { x, y, w -> vehicle(v, x, y, w) })
        if (armed) {
            if (v[Field.Vehicle] != 0) add(Part(48f) { x, y, w -> weapon(v, x, y, w, 48f) })
            else add(Part(120f) { x, y, w -> weapon(v, x, y, w, 96f) })
        }
    }

    /** A number with the game's picture for it at the right of it, as on the game's screen. */
    private fun Pen.sum(text: String, icon: String, x: Float, y: Float, size: Float, right: Float, color: Int) {
        val side = size * .72f
        val room = if (picture(icon, right - side, y - side, side, side, color)) side + 14 else 0f
        write(text, right - room, y, size, color, RIGHT, width = right - room - x)
    }

    private fun Pen.money(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        val drugs = "%,d".format(Locale.US, v[Field.Drugs]) + if ("drugs" in pictures) "" else " g"
        if (high) {
            // Each in a row of its own.
            var row = y + 64
            if (v.shows(CASH)) sum(dollars(v[Field.Money]), "cash", x, row, 88f, x + w, INK) else row -= 56
            if (v.shows(BANK)) sum(dollars(v[Field.Bank]), "bank", x, row + 56, 54f, x + w, GOLD) else row -= 56
            if (v.shows(DRUGS)) sum(drugs, "drugs", x, row + 112, 54f, x + w, DIM)
            return
        }
        if (v.shows(CASH)) sum(dollars(v[Field.Money]), "cash", x, y + 64, 88f, x + w, INK)
        val half = w * .62f
        if (v.shows(BANK)) sum(dollars(v[Field.Bank]), "bank", x, y + 120, 48f, x + half, GOLD)
        if (v.shows(DRUGS)) sum(drugs, "drugs", x + half + 20, y + 120, 48f, x + w, DIM)
    }

    /** A caption with its value, and a bar below them. All of it has the height [h]. */
    private fun Pen.meter(
        name: String, value: String, icon: String?, x: Float, y: Float, w: Float, h: Float, part: Float, color: Int, ink: Int, off: Int,
    ) {
        val room = if (icon != null && picture(icon, x, y - 2, 30f, 30f, color)) 38f else 0f
        write(name, x + room, y + 25, 30f, ink)
        // Gold on paper is too pale for a number.
        write(value, x + w, y + 25, 30f, if (color == RED || ink == INK) color else ink, RIGHT)
        box(x, y + 38, w, h - 38, off, 0f)
        if (part > 0) box(x, y + 38, w * part.coerceIn(.01f, 1f), h - 38, color, 0f)
    }

    private fun Pen.vehicle(v: GamePanelFrame, x: Float, y: Float, w: Float) {
        val kind = v[Field.Vehicle]
        val condition = v[Field.Condition] / 1000f
        val miles = GamePanel.miles
        val speed = "${if (miles) (v[Field.Speed] * .621371f).roundToInt() else v[Field.Speed]}"
        val hint = I18n.get("secondScreen.gauges.tapUnits").replace("%s", if (miles) "KM/H" else "MPH")
        // In a high page the vehicle is below its speed and not beside it.
        val row = pick(y, y + 88)
        if (!picture("vehicle$kind", x, row - 8, 112f, 112f, INK)) write(VEHICLES.getOrElse(kind - 1) { "VEHICLE" }, x, row + 66, 30f, DIM, width = 116f)
        write("${percent(v[Field.Condition], 1000)}%", x + 124, row + 66, 32f, if (condition <= .25f) RED else INK)
        write(speed, x + w - 118, y + pick(88f, 94f), pick(118f, 130f), INK, RIGHT, width = w - pick(311f, 118f))
        write(if (miles) "MPH" else "KM/H", x + w, y + 46, 40f, RED, RIGHT)
        val room = pick(104f, w - 210)
        if (high && hint.length <= 11) { // a longer one would be too small to read in one row
            label(hint, x + w, row + 64, 24f, DIM, RIGHT, bold = true, width = room)
        } else {
            // In two rows, as there is little room. In some languages it is long.
            val cut = hint.lastIndexOf(' ')
            val second = pick(y + 97, row + 76)
            if (cut > 0) label(hint.take(cut), x + w, second - pick(23f, 26f), pick(22f, 24f), DIM, RIGHT, bold = true, width = room)
            label(hint.drop(cut + 1), x + w, second, pick(22f, 24f), DIM, RIGHT, bold = true, width = room)
        }
        box(x, y + pick(112f, 184f), w, 24f, OFF, 0f)
        if (condition > 0) box(x, y + pick(112f, 184f), w * condition, 24f, if (condition <= .25f) RED else INK, 0f)
    }

    /** What he holds, with its rounds and grenades. A low one stands below the vehicle and has no room for the name. */
    private fun Pen.weapon(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val low = h < 60
        val number = WEAPON_PICTURE[v[Field.Held].coerceIn(WEAPON_PICTURE.indices)]
        val pictured = picture("weapon$number", x, y, h * 2, h, INK)
        val grenades = v[Field.Magazine] > 0 && !low
        if (!low || !pictured) {
            write(WEAPONS[number].orEmpty(), x, if (low) y + 34 else y + h + 24, pick(26f, 28f), DIM, width = w * if (high && grenades) .46f else .55f)
        }
        if (v[Field.Clip] >= 0) {
            write("${v[Field.Clip]} / ${v[Field.Reserve]}", x + w, if (low) y + 38 else y + 72, if (low) 40f else 68f, INK, RIGHT,
                width = min(w * .52f, w - h * 2 - 6))
        }
        if (grenades) write("GRENADES  ${v[Field.Magazine]}", x + w, y + h + 24, pick(26f, 28f), GOLD, RIGHT, width = w * pick(.42f, .54f))
    }

    // ---- The map -------------------------------------------------------------------------------

    private val iconNames = Array(64) { "icon$it" }

    private fun Pen.map(v: GamePanelFrame) {
        // Metres from the middle to the rim, units of the drawing to a decimetre, and decimetres to a pixel.
        val inside = isFloor(v[Field.Scene])
        val radius = (if (inside) FLOOR_ZOOMS else STREET_ZOOMS)[zoom]
        val k = RIM / (radius * 10)
        val east = v[Field.East]
        val north = v[Field.North]
        disc(CX, CY, RIM + 28, BLACK)
        disc(CX, CY, RIM, SEA)
        val there = v[Field.Scene] != 0 && pictures.streets(canvas, CX, CY, RIM + 1, east, north, k, if (inside) 2f else 20f)
        canvas.save()
        path.rewind()
        path.addCircle(CX, CY, RIM, Path.Direction.CW)
        canvas.clipPath(path)
        if (!there) {
            for (i in -5..5) {
                val x = CX + i * 70 - (east * k) % 70
                val y = CY + i * 70 + (north * k) % 70
                line(x, CY - RIM, x, CY + RIM, Pen.RULE)
                line(CX - RIM, y, CX + RIM, y, Pen.RULE)
            }
        }
        // Where the police look for him, and what policemen see. Two of them on each other are darker, as in the game.
        for (i in 0 until v[Field.Circles]) {
            val circle = Circle(v, i)
            disc(CX + (circle.east - east) * k, CY + (north - circle.north) * k, circle.radius * k, ZONE)
        }
        canvas.restore()
        // The game has this on the frame of its map: white for what the police have seen of him, and red over it once they are after him.
        arc(v[Field.Seen], INK)
        arc(v[Field.Seen] - 1000, RED)
        disc(CX, CY - RIM - 5, 33f, BLACK)
        label("N", CX, CY - RIM + 9, 40f, align = CENTER, bold = true)

        // The first marks are the nearest and go on top, those that wait on the rim above all others.
        for (i in min(v[Field.Nearby], MARKS) - 1 downTo 0) mark(v, Marker(v, i), k)
        player(v[Field.Facing])

        label(I18n.get("secondScreen.gauges.tapZoom"), 58f, 753f, 25f, BLACK, bold = true, width = 425f)
        val end = pick(584f, 566f)
        line(end - 70, 743f, end, 743f, RED, 5f)
        line(end - 70, 735f, end - 70, 751f, RED, 4f)
        line(end, 735f, end, 751f, RED, 4f)
        label("${(70 / k / 10).roundToInt()} m", 676f, 753f, pick(26f, 29f), BLACK, RIGHT, bold = true, width = 96f)
    }

    /** A part of the ring around the map, clockwise from the north to the north, of 1000. */
    private fun Pen.arc(part: Int, color: Int) {
        if (part <= 0) return
        val radius = RIM + 14
        val steps = 2 + part.coerceAtMost(1000) / 10
        path.rewind()
        for (step in 0..steps) {
            val angle = Math.toRadians(8 + 344.0 * part.coerceAtMost(1000) / 1000 * step / steps)
            val x = CX + radius * sin(angle).toFloat()
            val y = CY - radius * cos(angle).toFloat()
            if (step == 0) path.moveTo(x, y) else path.lineTo(x, y)
        }
        stroke(color, 13f)
        canvas.drawPath(path, paint)
    }

    /** A mark beyond the rim stays on it, or is left out if the game shows it only where it is. */
    private fun Pen.mark(v: GamePanelFrame, mark: Marker, k: Float) {
        val dx = (mark.east - v[Field.East]) * k
        val dy = (v[Field.North] - mark.north) * k
        val distance = hypot(dx, dy)
        if (mark.near && distance > RIM) return
        val scale = min(1f, RIM / max(1f, distance))
        val x = CX + dx * scale
        val y = CY + dy * scale
        // The game's icons are dark, so they get a light rim.
        val icon = iconNames[mark.icon]
        for ((right, down) in AROUND) picture(icon, x - ICON / 2 + right * 3, y - ICON / 2 + down * 3, ICON, ICON, INK)
        if (!picture(icon, x - ICON / 2, y - ICON / 2, ICON, ICON)) {
            disc(x, y, 15f, BLACK)
            disc(x, y, 11f, if (mark.near) INK else GOLD)
        }
        when (level(mark)) {
            1 -> wedge(x + 38, y, -1)
            -1 -> wedge(x + 38, y, 1)
        }
    }

    /** The sign for a mark on another level, which points up or [down]. */
    private fun Pen.wedge(x: Float, y: Float, down: Int) {
        for ((size, color) in ARROWS) {
            path.rewind()
            path.moveTo(x, y + (12 + size) * down)
            path.lineTo(x + 11 + size, y - (7 + size * .6f) * down)
            path.lineTo(x - 11 - size, y - (7 + size * .6f) * down)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
    }

    /** An arrow the way he faces, in degrees clockwise from north. */
    private fun Pen.player(facing: Int) {
        canvas.save()
        canvas.rotate(facing.toFloat(), CX, CY)
        for ((size, color) in ARROWS) {
            path.rewind()
            path.moveTo(CX, CY - 30 - size * 1.8f)
            path.lineTo(CX + 21 + size, CY + 24 + size)
            path.lineTo(CX, CY + 13 + size * .4f)
            path.lineTo(CX - 21 - size, CY + 24 + size)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
        canvas.restore()
    }

    internal companion object {
        const val RED = 0xffeb343a.toInt()
        const val BLUE = 0xff5a9be0.toInt()
        const val GOLD = 0xffd9a441.toInt()
        const val PAPER = 0xffe8e6e1.toInt()
        const val OFF = 0xff2e2e33.toInt()
        const val OFF_ON_PAPER = 0xffc4c0b8.toInt()

        /** The sea around the game's maps. */
        const val SEA = 0xff182436.toInt()

        /** The red that the game lays over its map. */
        const val ZONE = 0x80480000.toInt()

        /** Where the white half ends, and the values beside the map between their edges. In a page that is not high, as the rest here. */

        const val SPLIT = 700f
        const val COLUMN = 734f
        const val EDGE = 1236f
        const val TOP = 186f
        const val BOTTOM = 768f

        /** The middle of the map and its radius, and the size of a mark on it. */
        const val CX = 352f
        const val CY = 366f
        const val RIM = 296f
        const val ICON = 60f

        /** Metres from the middle of the map to its rim. The last takes in most of Miami. */
        val STREET_ZOOMS = intArrayOf(150, 300, 700, 1800)

        /** The first zoom that takes in all of an area that the police look for him in, which has 361 metres to its edge. */
        const val AREA_ZOOM = 2

        /** The circles around policemen are smaller than this, in decimetres. */
        const val LEAST_AREA = 1500
        val FLOOR_ZOOMS = intArrayOf(12, 25, 50, 100)
        val AROUND = listOf(-1f to 0f, 1f to 0f, 0f to -1f, 0f to 1f, -.7f to -.7f, .7f to -.7f, -.7f to .7f, .7f to .7f)
        val ARROWS = arrayOf(7f to BLACK, 0f to INK)

        /** The game's letters, each in a cell of its own, and in the pixels of the file how high a capital is and where it stands. */
        val LETTERS = Sheet(
            "letters", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789$,./%-", columns = 42, width = 24 * 4, height = 28 * 4, shaped = true, gap = 4, space = 6 * 4,
        )
        const val CAPITAL = 16f * 4
        const val BASELINE = 21f * 4

        /** The bits of [Field.Shown]: GamePanels::ScarfaceDisplay. */
        const val MAP = 1
        const val HEALTH = 2
        const val BALLS = 4
        const val WEAPON = 8
        const val CASH = 16
        const val BANK = 32
        const val DRUGS = 64
        const val COPS = 128
        const val GANGS = 256
        const val MARKS = 32

        /** The scenes from here on are floors of buildings, with so many numbers for each building. */
        const val FLOORS = 8
        fun isFloor(scene: Int): Boolean = scene >= FLOORS

        /** One of the circles on the map, all in decimetres. They are at the end of the frame, the first one last. */
        class Circle(v: GamePanelFrame, index: Int) {
            private val at = GamePanelFrame.POINT_COUNT - (index + 1) * 2
            val east = v.pointX(at)
            val north = v.pointY(at)
            val radius = v.values[Field.Points.ordinal + at + 1]
        }

        /** Whether a mark is on a higher level than he is (1), or on a lower one (-1). */
        fun level(mark: Marker): Int = when (mark.color and 3) { 1 -> 1; 2 -> -1; else -> 0 }

        fun GamePanelFrame.shows(bits: Int): Boolean = this[Field.Shown] and bits != 0

        fun dollars(value: Int): String = "$%,d".format(Locale.US, value)

        /** Only 0 is 0, and only all of it 100. */
        fun percent(value: Int, most: Int): Int = if (value <= 0) 0 else (value * 100L / most).toInt().coerceAtLeast(1)

        /** The number of the picture for each of the game's weapons. */
        val WEAPON_PICTURE = intArrayOf(0, 1, 2, 2, 1, 5, 6, 7, 8, 9, 10, 11, 11, 13, 13, 15, 15, 17, 18, 18, 20, 21, 22, 22, 24, 24, 24)
        val WEAPONS = mapOf(
            1 to "LEAD PIPE", 2 to "MACHETE", 5 to "CHAINSAW", 6 to "COLT .45", 7 to "PPK", 8 to "DESERT EAGLE", 9 to "SHOTGUN",
            10 to "SPAS-12", 11 to "AK-47", 13 to "M16", 15 to "SNIPER RIFLE", 17 to "UZI", 18 to "MAC-10", 20 to "LAW",
            21 to "LAW, FOUR ROCKETS", 22 to "M79", 24 to "M240",
        )
        val VEHICLES = listOf("CAR", "BOAT", "HELICOPTER", "PLANE", "VEHICLE")
    }
}
