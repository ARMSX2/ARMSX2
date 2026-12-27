// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Shader
import com.armsx2.i18n.I18n
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/** Spider-Man 3: the city with the game's markers, health, adrenaline, hero points and what there is to do. */
internal class SpiderManGauges : GameGauges() {
    override val mapColumns: Int get() = 8

    /** The game keeps its icons upside down, in rows of 64. */
    override fun recolour(name: String, pixels: IntArray) {
        val row = IntArray(ICON_WIDTH)
        for (top in 0 until pixels.size / ICON_WIDTH / 2 * ICON_WIDTH step ICON_WIDTH) {
            val bottom = pixels.size - ICON_WIDTH - top
            pixels.copyInto(row, 0, top, top + ICON_WIDTH)
            pixels.copyInto(pixels, top, bottom, bottom + ICON_WIDTH)
            row.copyInto(pixels, bottom)
        }
    }

    private var zoom = 1

    override fun needed(v: GamePanelFrame): List<String> = List(min(v[Field.Nearby], MARKERS)) { iconNames[Marker(v, it).icon] }

    /** The game keeps its small map until the city is on the panel. */
    override fun draws(pictures: Pictures): Set<Item> =
        setOf(Item.Health, Item.Adrenaline, Item.HeroPoints) + if (pictures.hasStreets) setOf(Item.Map) else emptySet()

    override val bar = BarColours(NIGHT, Pen.INK, RED)

    private val night = Paint().apply {
        shader = LinearGradient(140f, 0f, 980f, GamePanelFit.HEIGHT, NIGHT, Pen.BLACK, Shader.TileMode.CLAMP)
    }

    /** A web spreads from the corner at the top right. */
    override fun Pen.ground() {
        canvas.drawPaint(night)
        val angles = FloatArray(9) { (PI * (.46 + it * .07)).toFloat() }
        for (a in angles) line(CORNER, 0f, CORNER + cos(a) * 1900, sin(a) * 1900, THREAD, 2f)
        path.rewind()
        for (ring in 1..11) {
            val radius = 26f * ring + 9f * ring * ring
            angles.forEachIndexed { i, a ->
                val x = CORNER + cos(a) * radius
                val y = sin(a) * radius
                // The threads between two spokes hang towards the middle.
                if (i == 0) path.moveTo(x, y)
                else ((a + angles[i - 1]) / 2).let { path.quadTo(CORNER + cos(it) * radius * .93f, sin(it) * radius * .93f, x, y) }
            }
        }
        stroke(THREAD, 2f)
        canvas.drawPath(path, paint)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val goal = goal(v)
        if (v[Field.Indoors] != 0) {
            label("SPIDER-MAN", 1236f, pick(104f, -14f), pick(58f, 72f), RED, Pen.RIGHT, bold = true)
            points(v, pick(158f, 188f), pick(152f, 48f), pick(110f, 140f))
            if (high && goal.isEmpty()) {
                health(v, 48f, 450f, 1188f, 120f)
                adrenaline(v, 48f, 752f, 1188f, 112f)
                return
            }
            health(v, 48f, pick(346f, 322f), 1188f, pick(60f, 84f))
            adrenaline(v, 48f, pick(482f, 516f), 1188f, pick(46f, 66f))
            if (goal.isNotEmpty()) {
                val lines = wrap(goal, 2, pick(32f, 26f).toInt())
                val alone = high && lines.size == 1
                val y = pick(572f, if (alone) 696f else 646f)
                line(48f, y, 1236f, y, RED, 4f)
                label("MISSION", 48f, y + pick(45f, 58f), pick(30f, 40f), RED, bold = true)
                lines.forEachIndexed { i, s ->
                    label(s, 48f, y + pick(113f, if (alone) 168f else 150f) + i * pick(66f, 88f), pick(56f, if (alone) 84f else 72f), bold = true,
                        width = 1188f)
                }
            }
            return
        }
        // In a high page the map is larger, and his health and adrenaline have the room below it.
        enlarged(pick(1f, 1.17f), CX, CY, pick(CX, 402f), pick(CY, 270f)) { map(v) }
        onTap(left, top, pick(706f, 800f) - left, pick(bottom, 710f) - top) { zoom = (zoom + 1) % 3 }
        if (high) {
            label("SPIDER-MAN", 1246f, -52f, 64f, RED, Pen.RIGHT, bold = true)
            // The points take the room of a mission that there is not.
            val r = if (goal.isEmpty()) 160f else 122f
            val y = if (goal.isEmpty()) 190f else 116f
            ring(v, 1024f, y, r)
            label("HERO POINTS", 1024f, y + r + 56, 46f, align = Pen.CENTER, bold = true)
            label(next(v), 1024f, y + r + 104, 40f, BLUE, Pen.CENTER, bold = true)
            if (goal.isNotEmpty()) {
                line(806f, 376f, 1246f, 376f, RED, 4f)
                label("MISSION", 806f, 420f, 34f, RED, bold = true)
                wrap(goal, 5, 18).forEachIndexed { i, s -> label(s, 806f, 476f + i * 54f, 46f, bold = true, width = 440f) }
            }
            health(v, 34f, 762f, 1212f, 52f)
            adrenaline(v, 34f, 860f, 1212f, 42f)
            return
        }
        label("SPIDER-MAN", 1236f, 88f, 50f, RED, Pen.RIGHT, bold = true)
        points(v, 800f, 214f, 80f)
        health(v, 719f, 372f, 517f, 44f)
        adrenaline(v, 719f, 488f, 517f, 32f)
        if (goal.isNotEmpty()) {
            line(719f, 562f, 1236f, 562f, RED, 4f)
            label("MISSION", 719f, 602f, 24f, RED, bold = true)
            wrap(goal, 3, 26).forEachIndexed { i, s -> label(s, 719f, 650f + i * 46f, 38f, bold = true, width = 517f) }
        }
    }

    // ---- The instruments ---------------------------------------------------------------------------

    /** The hero points, and beside them how far it is to the next one. */
    private fun Pen.points(v: GamePanelFrame, x: Float, y: Float, radius: Float) {
        ring(v, x, y, radius)
        label("HERO POINTS", x + radius * 1.28f, y - radius * .02f, radius * .42f, bold = true)
        label(next(v), x + radius * 1.28f, y + radius * .46f, radius * .34f, BLUE, bold = true)
    }

    private fun next(v: GamePanelFrame) = "NEXT  ${v[Field.Progress] / 10}%"

    /** The hero points, in a ring that fills up towards the next one. */
    private fun Pen.ring(v: GamePanelFrame, x: Float, y: Float, radius: Float) {
        disc(x, y, radius, Pen.BLACK)
        disc(x, y, radius * .72f, Pen.SLATE)
        arc(x, y, radius * .86f, 1000, Pen.RULE, radius * .18f)
        if (v[Field.Progress] > 0) arc(x, y, radius * .86f, v[Field.Progress], BLUE, radius * .18f)
        label("${v[Field.HeroPoints]}", x, y + radius * .27f, radius * .76f, align = Pen.CENTER, bold = true, width = radius * 1.2f)
    }

    /** Part of a circle in thousandths, clockwise from the top. */
    private fun Pen.arc(x: Float, y: Float, radius: Float, part: Int, color: Int, width: Float) {
        path.rewind()
        val steps = max(2, 72 * part / 1000)
        for (i in 0..steps) {
            val a = (2 * PI * part / 1000 * i / steps - PI / 2).toFloat()
            if (i == 0) path.moveTo(x + cos(a) * radius, y + sin(a) * radius) else path.lineTo(x + cos(a) * radius, y + sin(a) * radius)
        }
        stroke(color, width)
        canvas.drawPath(path, paint)
    }

    /** The bar is as long as the player's health can be now, in front of what it can become, and has the part that heals by itself. */
    private fun Pen.health(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        label("HEALTH", x, y - h * .32f, h * .66f, bold = true)
        label("${v[Field.Health] / 10}%", x + w, y - h * .32f, h * .66f, LIFE, Pen.RIGHT, bold = true)
        box(x, y + h * .34f, w, h * .32f, Pen.SLATE, h * .16f)
        gauge(x, y, w * min(v[Field.Capacity], 1000) / 1000, h, v[Field.Health] / 1000f, v[Field.Healing] / 1000f, LIFE, 0xff76303a.toInt())
    }

    private fun Pen.adrenaline(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        label("ADRENALINE", x, y - h * .36f, h * .8f, bold = true)
        label("${v[Field.Adrenaline] / 10}%", x + w, y - h * .36f, h * .8f, BLUE, Pen.RIGHT, bold = true)
        gauge(x, y, w, h, v[Field.Adrenaline] / 1000f, 0f, BLUE, 0)
    }

    private fun Pen.gauge(x: Float, y: Float, w: Float, h: Float, part: Float, behind: Float, color: Int, behindColor: Int) {
        box(x, y, w, h, Pen.INK, h * .24f)
        box(x + 3, y + 3, w - 6, h - 6, Pen.BLACK, h * .18f)
        if (behind > part) box(x + 6, y + 6, (w - 12) * min(1f, behind), h - 12, behindColor, h * .12f)
        if (part > 0) box(x + 6, y + 6, (w - 12) * min(1f, part), h - 12, color, h * .12f)
    }

    // ---- The city ----------------------------------------------------------------------------------

    private val iconNames = Array(64) { "icon$it" }
    private val labelled = FloatArray(2 * MARKERS)

    private fun Pen.map(v: GamePanelFrame) {
        // Metres from the middle to the rim, and units of the drawing to a decimetre.
        val radius = 160 shl zoom
        val k = 28f / radius
        val east = v[Field.East]
        val north = v[Field.North]
        disc(CX, CY + 5, 324f, Pen.BLACK)
        disc(CX, CY, 317f, RED)
        disc(CX, CY, 308f, Pen.BLACK)
        disc(CX, CY, RIM, LAND)
        if (!pictures.streets(canvas, CX, CY, RIM + 1, east, north, k, DECIMETRES_TO_PIXEL)) {
            canvas.save()
            path.rewind()
            path.addCircle(CX, CY, RIM, Path.Direction.CW)
            canvas.clipPath(path)
            for (i in -5..5) {
                val x = CX + i * 70 - (east * k) % 70
                val y = CY + i * 70 + (north * k) % 70
                line(x, CY - RIM, x, CY + RIM, Pen.RULE)
                line(CX - RIM, y, CX + RIM, y, Pen.RULE)
            }
            canvas.restore()
        }
        disc(CX, 68f, 35f, Pen.BLACK)
        label("N", CX, 82f, 40f, align = Pen.CENTER, bold = true)

        // The first markers go on top, and the player's below those that are his goals.
        val count = min(v[Field.Nearby], MARKERS)
        for (i in count - 1 downTo 0) if (Marker(v, i).near) marker(v, i, k)
        player(v[Field.Facing])
        for (i in count - 1 downTo 0) if (!Marker(v, i).near) marker(v, i, k)
        var labels = 0
        for (i in 0 until count) if (!Marker(v, i).near) labels = distance(v, i, k, labels)

        // In a high page closer to the map, as there is more below it.
        val row = pick(753f, 727f)
        label(I18n.get("secondScreen.gauges.tapZoom"), 58f, row, 25f, bold = true, width = 425f)
        line(514f, row - 10, 584f, row - 10, RED, 5f)
        line(514f, row - 18, 514f, row - 2, RED, 4f)
        line(584f, row - 18, 584f, row - 2, RED, 4f)
        label("${radius / 4} m", 686f, row, pick(26f, 28f), align = Pen.RIGHT, bold = true)
    }

    /** Hands [use] a marker's place in the drawing. One beyond the rim stays on it, or is left out if it shows only on the map. */
    private inline fun place(v: GamePanelFrame, marker: Marker, k: Float, use: (Float, Float) -> Unit) {
        val dx = (marker.east - v[Field.East]) * k
        val dy = (v[Field.North] - marker.north) * k
        val distance = hypot(dx, dy)
        if (marker.near && distance > RIM) return
        val scale = min(1f, RIM / max(1f, distance))
        use(CX + dx * scale, CY + dy * scale)
    }

    private fun Pen.marker(v: GamePanelFrame, i: Int, k: Float) {
        val marker = Marker(v, i)
        place(v, marker, k) { x, y ->
            if (!picture(iconNames[marker.icon], x - ICON / 2, y - ICON / 2, ICON, ICON)) {
                disc(x, y, 17f, Pen.INK)
                disc(x, y, 13f, marker.color)
            }
        }
    }

    /** The distance to a goal, below it. Of two in the same place only the first gets one. Returns how many have one now. */
    private fun Pen.distance(v: GamePanelFrame, i: Int, k: Float, before: Int): Int {
        var labels = before
        place(v, Marker(v, i), k) { x, y ->
            if ((0 until labels).any { abs(labelled[2 * it] - x) < 80 && abs(labelled[2 * it + 1] - y) < 34 }) return labels
            labelled[2 * labels] = x
            labelled[2 * labels++ + 1] = y
            box(x - 39, y + 27, 78f, 32f, Pen.BLACK, 16f)
            label("${v.values[Field.Points.ordinal + DISTANCES + i]}", x, y + 52, pick(26f, 28f), align = Pen.CENTER, bold = true, width = 70f)
        }
        return labels
    }

    /** The player, as the game marks him, with a point the way he faces: [facing] degrees clockwise from north. */
    private fun Pen.player(facing: Int) {
        canvas.save()
        canvas.rotate(facing.toFloat(), CX, CY)
        for ((size, color) in POINTS) {
            path.rewind()
            path.moveTo(CX, CY - 46 - size)
            path.lineTo(CX - 17 - size, CY - 17)
            path.lineTo(CX + 17 + size, CY - 17)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
        canvas.restore()
        disc(CX, CY, 25f, Pen.BLACK)
        if (!picture("icon28", CX - 23, CY - 23, 46f, 46f)) {
            disc(CX, CY, 21f, Pen.INK)
            disc(CX, CY, 16f, RED)
        }
    }

    internal companion object {
        const val RED = 0xffff6257.toInt()
        const val BLUE = 0xff5fb2f2.toInt()
        const val LIFE = 0xffe8454c.toInt()
        const val NIGHT = 0xff141f3d.toInt()
        const val THREAD = 0x1effffff
        const val LAND = 0xff35312f.toInt()

        /** The middle of the map and its radius, before it is enlarged, and the size of an icon on it. */

        const val CX = 357f
        const val CY = 362f
        const val RIM = 289f
        const val ICON = 54f
        const val CORNER = 1290f

        const val ICON_WIDTH = 64
        const val DECIMETRES_TO_PIXEL = 20f
        val POINTS = arrayOf(6f to Pen.BLACK, 0f to RED)

        /** How the reader fills [Field.Points]: WAYMARK_COUNT and the others in pcsx2/GamePanels/GamePanels.h. */
        const val MARKERS = 15
        const val DISTANCES = 30
        const val TEXT = 45

        /** What the player has to do now, or nothing. */
        fun goal(v: GamePanelFrame): String = buildString {
            for (i in 0 until (GamePanelFrame.POINT_COUNT - TEXT) * 4) {
                val letter = v.values[Field.Points.ordinal + TEXT + i / 4] ushr i % 4 * 8 and 0xff
                if (letter == 0) break
                append(letter.toChar())
            }
        }.trim()

        /** Breaks a text into at most so many [lines], which have [length] characters or as many more as it takes. */
        fun wrap(text: String, lines: Int, length: Int): List<String> {
            val rows = ArrayList<String>()
            for (word in text.split(' ')) {
                if (rows.isNotEmpty() && rows.last().length + 1 + word.length <= length) rows[rows.size - 1] += " $word" else rows += word
            }
            return if (rows.size <= lines) rows else wrap(text, lines, length + 1)
        }
    }
}
