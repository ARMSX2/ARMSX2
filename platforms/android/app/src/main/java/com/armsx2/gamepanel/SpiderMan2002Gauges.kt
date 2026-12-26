// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Paint
import android.graphics.Path

/** Spider-Man, the game of the first film: the compass and the altimeter, health and web, the foes, and what a level is about. */
internal class SpiderMan2002Gauges : GameGauges() {
    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if ("frame" !in pictures) return@buildSet
        add(Item.Foe)
        add(Item.Goal)
        if ("hero" in pictures && "hero dark" in pictures) {
            add(Item.Health)
            add(Item.Ammunition)
        }
        if (COMPASS.all { it in pictures }) add(Item.Compass)
        if (ALTIMETER.all { it in pictures }) add(Item.Altitude)
        if (DIGITS.all { it in pictures }) add(Item.Clock)
    }

    /** The faces and the signs are those of a level, and of the foes that are there. */
    override fun stays(name: String) = name == "frame" || name == "foe frame" || name in COMPASS || name in ALTIMETER || name in DIGITS

    /** The old faces stand until the new ones are there. Without his the game would show its own bars again whenever a foe comes or goes. */
    override fun beside(scene: Int, other: Int) = true

    override val bar = BarColours(GROUND, 0xfffff0f0.toInt(), 0xffff6a5e.toInt())

    private val shape = Path()

    /** The dark red of the game's menus, with a web across it. */
    override fun Pen.ground() {
        canvas.drawColor(GROUND)
        val y = 470f
        for (i in 0 until STRANDS) {
            val (x1, y1) = ON_CIRCLE[i]
            line(CENTRE, y, CENTRE + x1 * 1100, y + y1 * 1100, WEB, 2.5f)
            val (x2, y2) = ON_CIRCLE[(i + 1) % STRANDS]
            for (ring in RINGS) {
                // Each thread hangs in a little towards the middle.
                val sag = ring * .86f
                val (mx, my) = (x1 + x2) / 2 * sag to (y1 + y2) / 2 * sag
                line(CENTRE + x1 * ring, y + y1 * ring, CENTRE + mx, y + my, WEB, 2f)
                line(CENTRE + mx, y + my, CENTRE + x2 * ring, y + y2 * ring, WEB, 2f)
            }
        }
    }

    private fun GamePanelFrame.value(at: Int) = values[Field.Points.ordinal + at]

    override fun Pen.draw(v: GamePanelFrame) {
        val parts = v.value(PARTS)
        val finds = parts and (HAS_COMPASS or HAS_ALTIMETER) != 0
        box(0f, top + 16, 1280f, 4f, RED, 0f)
        box(0f, bottom - 20, 1280f, 4f, RED, 0f)
        if (parts and HAS_HERO != 0) hero(v, parts, finds)
        if (parts and HAS_COMPASS != 0) compass(v, parts)
        if (parts and HAS_ALTIMETER != 0) altimeter(v)
        foes(v, finds)
        if (v.value(CHASE) >= 0) chase(v.value(CHASE), finds)
        if (parts and HAS_CLOCK != 0) clock(v)
        val counts = v.value(COUNT) >= 0 || parts and HAS_COUNT != 0
        if (counts) count(v, parts, if (v.value(KEYS) != 0) 76f else 0f)
        if (v.value(KEYS) != 0) keys(v.value(KEYS), counts)
    }

    // ---- The bars ----

    /** A bar in the frame's picture, from [x] and up to [wide] long, [slant] shorter at its foot. Everything in the picture's pixels. */
    private fun Pen.fill(x: Float, y: Float, wide: Float, high: Float, slant: Float, share: Float, color: Int) {
        if (share <= 0) return
        shape.rewind()
        shape.moveTo(x, y)
        shape.lineTo(x + wide * share, y)
        shape.lineTo(maxOf(x, x + wide * share - slant), y + high)
        shape.lineTo(x, y + high)
        shape.close()
        fill(color)
        canvas.drawPath(shape, paint)
    }

    private fun Pen.hero(v: GamePanelFrame, parts: Int, finds: Boolean) {
        val k = if (finds) 3.7f else 6f
        val x = if (finds) 34f else 205f
        val y = if (finds) top + 40 else 252f
        canvas.save()
        canvas.translate(x, y)
        canvas.scale(k, k)
        canvas.translate(-LEFT, -TOP)
        pictures.draw(canvas, "frame", 0f, 0f, 256f, 64f)
        fill(71f, 31f, 76f, 10f, 9f, v.value(HEALTH) / 1000f, healthOf(v.value(FLASH)))
        fill(67f, 45f, 67f, 4f, 4f, v.value(WEB_LEFT) / 1000f, BLUE)
        pictures.draw(canvas, if (parts and IS_DARK != 0) "hero dark" else "hero", FACE_X - 32, FACE_Y - 32, 64f, 64f)
        canvas.restore()
        label("HEALTH", x + (74 - LEFT) * k, y + 17f * k, 5.4f * k + 10, PALE, bold = true)
        label("WEB", x + (74 - LEFT) * k, y + 57.5f * k, 5.4f * k + 10, PALE, bold = true)
    }

    private fun Pen.foes(v: GamePanelFrame, finds: Boolean) {
        var left = 0
        var right = 0
        for (i in 0 until FOES) {
            val at = FOES_FIRST + i * FOE_VALUES
            val look = v.value(at)
            if (look == 0) continue
            val mirrored = look and FOE_LEFT == 0
            val slot = if (mirrored) right++ else left++
            val large = mirrored && finds && slot == 0
            val k = if (large) 3.7f else 2.5f
            val y = when {
                large -> top + 40
                finds -> at(312f) + (if (mirrored) slot - 1 else slot) * 165
                else -> top + 40 + slot * 165
            }
            foe(v, at, if (mirrored) 1246f - WIDE * k else 34f, y, k, mirrored, i)
        }
    }

    private fun Pen.foe(v: GamePanelFrame, at: Int, x: Float, y: Float, k: Float, mirrored: Boolean, i: Int) {
        val health = v.value(at + 1) / 1000f
        canvas.save()
        canvas.translate(x, y)
        canvas.scale(k, k)
        if (mirrored) {
            canvas.translate(WIDE, 0f)
            canvas.scale(-1f, 1f)
        }
        canvas.translate(-LEFT, -TOP)
        if ("foe frame" in pictures) pictures.draw(canvas, "foe frame", 0f, 0f, 256f, 64f)
        else box(69f, 29f, 82f, 14f, BLACK, 0f)
        if (v.value(at) and FOE_SHIELD != 0) {
            // The glider goes first, and it is the farther half.
            fill(71f, 31f, 76f, 10f, 9f, (health + v.value(at + 2) / 1000f) / 2, BLUE)
            fill(71f, 31f, 76f, 10f, 9f, health / 2, RED)
        } else fill(71f, 31f, 76f, 10f, 9f, health, RED)
        canvas.restore()
        val face = "foe $i"
        val middle = if (mirrored) x + (WIDE - FACE_X + LEFT) * k else x + (FACE_X - LEFT) * k
        if (face in pictures) pictures.draw(canvas, face, middle - 32 * k, y + (FACE_Y - TOP - 32) * k, 64 * k, 64 * k)
    }

    // ---- The way ----

    private fun Pen.compass(v: GamePanelFrame, parts: Int) {
        val y = bottom - 44 - RADIUS
        val angle = v.value(ANGLE)
        fun dial(name: String, reach: Float) = pictures.draw(canvas, name, CENTRE - reach, y - reach, reach * 2, reach * 2)
        disc(CENTRE, y, RADIUS, BLACK)
        canvas.save()
        dial("bubble", RADIUS * .985f)
        if (angle >= 0) canvas.rotate(angle / 10f, CENTRE, y)
        if (parts and IS_THERE != 0) {
            // It has a spider of its own, so only the pointer is left of the other one.
            dial("glow", RADIUS * .9f)
            canvas.clipRect(CENTRE - 72, y - RADIUS, CENTRE + 72, y - RADIUS * .7f)
        }
        if (angle >= 0) dial("arrow", RADIUS)
        canvas.restore()
        dial("ring", RADIUS)
    }

    /** The cells from the top to the ground, his own in red and the goal's in blue. */
    private fun Pen.altimeter(v: GamePanelFrame) {
        val k = 2.95f
        val x = 930f
        val y = bottom - 40 - 154 * k
        // The upper picture has its bar at its right side, and the lower one has the same below it.
        pictures.draw(canvas, "altimeter", x - 47 * k, y, 64 * k, 128 * k)
        pictures.draw(canvas, "altimeter low", x - 47 * k, y + 128 * k, 64 * k, 32 * k)
        cell(x, y, k, v.value(GOAL_CELL), BLUE)
        cell(x, y, k, v.value(CELL), RED)
    }

    private fun Pen.cell(x: Float, y: Float, k: Float, cell: Int, color: Int) {
        val high = y + (cell * 6 + 3) * k
        // The first and the last ones are cut off along the ends.
        val from = when (cell) {
            0 -> 11f
            1 -> 7f
            else -> 2f
        }
        val to = when (cell) {
            CELLS - 1 -> 5f
            CELLS - 2 -> 10f
            else -> 14f
        }
        box(x + from * k, high, (to - from) * k, 5 * k, color, 0f)
    }

    // ---- What the level is about ----

    /** How close he is to the one he is after. */
    private fun Pen.chase(share: Int, finds: Boolean) {
        val y = if (finds) top + 150 else top + 110
        val k = 1.72f
        val x = 646f
        if ("chase" in pictures) pictures.draw(canvas, "chase", x - 6 * k, y - 16 * k, 256 * k, 32 * k)
        else box(x, y - 8, 250 * k, 16f, BLACK, 0f)
        if ("chased" in pictures) pictures.draw(canvas, "chased", x + 248 * k, y - 88, 176f, 176f)
        val at = x + share / 1000f * 250 * k
        disc(at, y, 50f, PALE)
        if ("chaser" in pictures) pictures.draw(canvas, "chaser", at - 46, y - 46, 92f, 92f)
    }

    private fun Pen.clock(v: GamePanelFrame) {
        val k = 2.1f
        val time = v.value(TIME)
        val color = if (v.value(TIME_COLOUR) == 0) 0 else BLACK or v.value(TIME_COLOUR)
        val y = bottom - 44 - 58 * k
        var x = 34f
        box(x, y - 10, 370f, 58 * k + 20, BLACK, 8f)
        fun digit(number: Int) {
            pictures.draw(canvas, "$number", x - 6 * k, y - 2 * k, 64 * k, 64 * k, color)
            x += 38 * k
        }
        fun dot(high: Float) = box(x + 2, y + high * k, 6 * k, 6 * k, color, 0f)
        x -= 6 * k
        digit(time / 600 % 10)
        x += 10 * k
        dot(18f)
        dot(36f)
        x += 1 * k
        digit(time / 100 % 6)
        digit(time / 10 % 10)
        x += 10 * k
        dot(50f)
        x += 1 * k
        digit(time % 10)
    }

    /** The sign of what is counted and the number, [above] the letters if there are any. */
    private fun Pen.count(v: GamePanelFrame, parts: Int, above: Float) {
        val y = bottom - 44 - 196 - above
        if (parts and HAS_COUNT != 0) {
            disc(1148f, y + 98, 94f, BLACK)
            if ("count" in pictures) pictures.draw(canvas, "count", 1050f, y, 196f, 196f)
        }
        if (v.value(COUNT) >= 0) label("${v.value(COUNT)}", 1148f, y - 24, 104f, 0xffffffff.toInt(), Paint.Align.CENTER, bold = true)
    }

    /** The letters for the doors, as they lie on the game's screen, or [small] and in a row below a sign. The ones that he has are lit. */
    private fun Pen.keys(keys: Int, small: Boolean) {
        val k = if (small) .5f else 1f
        val y = bottom - 44 - if (small) 62 else 248
        for ((i, place) in KEY_PLACES.withIndex()) {
            if (keys and (1 shl i) == 0) continue
            val lit = keys and (0x10 shl i) != 0
            val x = 1000f + if (small) i * 62f else place % 2 * 126f
            val high = y + if (small) 0 else place / 2 * 126
            box(x, high, 120 * k, 120 * k, if (lit) KEY_COLOURS[i] else 0xff3a3234.toInt(), 10 * k)
            label("${'A' + i}", x + 60 * k, high + 92 * k, 92 * k, if (lit) BLACK else 0xff8d8084.toInt(), Paint.Align.CENTER, bold = true)
        }
    }

    internal companion object {
        const val PARTS = 0
        const val HEALTH = 1
        const val FLASH = 2
        const val WEB_LEFT = 3
        const val ANGLE = 4
        const val CELL = 5
        const val GOAL_CELL = 6
        const val TIME = 7
        const val TIME_COLOUR = 8
        const val COUNT = 9
        const val CHASE = 10
        const val KEYS = 11
        const val FOES_FIRST = 12
        const val FOE_VALUES = 3
        const val FOES = 3

        const val HAS_HERO = 1
        const val IS_DARK = 2
        const val HAS_COMPASS = 4
        const val IS_THERE = 8
        const val HAS_ALTIMETER = 0x10
        const val HAS_CLOCK = 0x20
        const val HAS_COUNT = 0x40

        const val FOE_LEFT = 2
        const val FOE_SHIELD = 4

        /** Red, and yellow by [flash] thousandths as it warns. */
        fun healthOf(flash: Int) = 0xffc81414.toInt() + ((flash * 160 / 1000) shl 8)

        private const val CELLS = 24
        private val COMPASS = listOf("ring", "bubble", "arrow", "glow")
        private val ALTIMETER = listOf("altimeter", "altimeter low")
        private val DIGITS = List(10) { "$it" }

        /** The frame's picture: where it begins, how wide it is, and the middle of the face in it. */
        private const val LEFT = 8f
        private const val TOP = 1f
        private const val WIDE = 147f
        private const val FACE_X = 38.5f
        private const val FACE_Y = 31.5f

        private const val CENTRE = 640f
        private const val RADIUS = 218f

        private const val STRANDS = 14
        private val ON_CIRCLE = List(STRANDS) { kotlin.math.cos(it * 2 * Math.PI / STRANDS + .2).toFloat() to kotlin.math.sin(it * 2 * Math.PI / STRANDS + .2).toFloat() }
        private val RINGS = listOf(150f, 270f, 400f, 540f, 700f, 880f)

        /** Of A to D: across, and below that. */
        private val KEY_PLACES = listOf(1, 0, 2, 3)
        private val KEY_COLOURS = listOf(0xff35c84a.toInt(), 0xff3f86f0.toInt(), 0xfff2d232.toInt(), 0xffe23a34.toInt())

        private const val GROUND = 0xff26060a.toInt()
        private const val WEB = 0x30ff8a8a
        private const val RED = 0xffc81414.toInt()
        private const val BLUE = 0xff2464d8.toInt()
        private const val PALE = 0xffffd9d4.toInt()
        private const val BLACK = 0xff000000.toInt()
    }
}
