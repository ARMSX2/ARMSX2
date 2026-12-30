// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import java.util.Locale
import kotlin.math.ceil
import kotlin.math.cos
import kotlin.math.sin

/** Samurai Champloo: Sidetracked: the game's own mixing desk, with a record, the combo window and the map below it. */
internal class SamuraiChamplooGauges : GameGauges() {
    /** Only the map of the area changes, which is the eleventh of the game's pictures in memory. */
    override val ofScene: Int get() = GamePanelNative.DISC_PART shl 11
    override fun stays(name: String): Boolean = name != "area"

    override fun draws(pictures: Pictures): Set<Item> = if (NEEDED.all { it in pictures }) DRAWN else emptySet()

    override val bar = BarColours(0xff4a2415.toInt(), WHITE, 0xffff9ad0.toInt())

    private val steel = Paint().apply {
        shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, 0xff34353b.toInt(), 0xff17181b.toInt(), Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(steel)

    override fun Pen.draw(v: GamePanelFrame) {
        val plate = grow(PLATE_HEIGHT * SCALE, 480f)
        // The plates let through a little of what is behind them.
        box(0f, top, 1280f, plate, 0xff9a9ca6.toInt(), 0f)
        enlarged(1f, 0f, 0f, 0f, top) {
            hero(v, plate / PLATE_HEIGHT)
            money(v, plate / PLATE_HEIGHT)
        }
        val y = top + plate + 10
        val high = bottom - 10 - y
        record(v, 172f, y + high / 2, grow(160f, 164f))
        combo(v, 344f, y, 546f, high)
        map(v, 902f, y, 368f, high)
    }

    // ---- The desk: both plates are laid out in pixels of their pictures, [k] units high each ----

    private fun Pen.hero(v: GamePanelFrame, k: Float) {
        val panel = SamuraiChamplooFrame(v)
        picture(HEROES[panel.hero.coerceIn(HEROES.indices)], 0f, 0f, 640f, PLATE_HEIGHT * k)
        lamps(panel.health, 46f * k, 13f * k)
        lamps(panel.weapon, 66f * k, 7f * k)
    }

    /** Ten pairs of lamps: three red, four yellow, three green. */
    private fun Pen.lamps(share: Int, y: Float, h: Float) {
        val lit = lampsLit(share)
        for (i in 0 until lit) {
            val color = if (i < 3) 0xffff5a32.toInt() else if (i < 7) 0xffffd83c.toInt() else 0xff52f06a.toInt()
            val x = (34 + i * 8) * SCALE
            box(x - 4, y - 4, 5 * SCALE + 8, h + 8, color and 0xffffff or 0x38000000, 8f)
            for (half in 0..1) box(x + half * 3 * SCALE, y, 2 * SCALE, h, color, 3f)
        }
    }

    private fun Pen.money(v: GamePanelFrame, k: Float) {
        val panel = SamuraiChamplooFrame(v)
        picture("money", 640f, 0f, 640f, PLATE_HEIGHT * k)
        digits(RED, padded(panel.gold, 6), 18f, 26.5f, k)
        digits(RED, padded(panel.coins, 6), 81f, 26.5f, k)
        digits(YELLOW, padded(panel.trick, 6), 18f, 62.5f, k)
        // The game shows its seconds like this, with a space after the hundreds.
        val seconds = panel.seconds
        digits(PINK, "${seconds / 100}", 101f, 62.5f, k)
        digits(PINK, padded(seconds % 100, 2), 114f, 62.5f, k)
    }

    private fun Pen.digits(sheet: Sheet, text: String, x: Float, y: Float, k: Float) {
        pictures.text(canvas, sheet, text, 640 + x * SCALE, y * k, 8 * SCALE, 16 * k, 0)
    }

    // ---- The record: its ring fills up with the tension ----

    private fun Pen.record(v: GamePanelFrame, x: Float, y: Float, radius: Float) {
        disc(x, y, radius, 0xff0c0d0f.toInt())
        val inner = radius - 24
        // The picture has the record in its upper left corner, a little smaller than itself, and something else below it.
        canvas.save()
        canvas.clipRect(x - inner, y - inner, x + inner, y + inner - 6)
        picture("record", x - inner, y - inner, inner * 80 / 39, inner * 80 / 39)
        canvas.restore()
        val share = SamuraiChamplooFrame(v).tension / 1000f
        ring(x, y, radius - 12, 1f, 0xff2b3a42.toInt())
        if (share > 0) ring(x, y, radius - 12, share, 0xff6fd6f5.toInt())
    }

    private fun Pen.ring(x: Float, y: Float, radius: Float, share: Float, color: Int) {
        // Clockwise from the top, in pieces of up to 3 degrees.
        val turn = 6.2831855f * share.coerceAtMost(1f)
        val pieces = ceil(share.coerceAtMost(1f) * 120).toInt()
        path.rewind()
        path.moveTo(x, y - radius)
        for (i in 1..pieces) path.lineTo(x + radius * sin(turn * i / pieces), y - radius * cos(turn * i / pieces))
        stroke(color, 16f)
        paint.strokeCap = Paint.Cap.BUTT
        canvas.drawPath(path, paint)
    }

    // ---- The windows ----

    private fun Pen.window(name: String, x: Float, y: Float, w: Float, h: Float) {
        box(x, y, w, h, EDGE, 6f)
        box(x + 4, y + 4, w - 8, TITLE - 6, 0xffa9adb8.toInt(), 3f)
        box(x + 4, y + TITLE, w - 8, h - TITLE - 4, GREY, 3f)
        label(name, x + 16, y + 32, 28f, 0xff16171a.toInt(), bold = true)
    }

    private fun Pen.combo(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        window("COMBO", x, y, w, h)
        val panel = SamuraiChamplooFrame(v)
        val steps = (0 until panel.steps.coerceIn(0, SamuraiChamplooFrame.MAX_STEPS)).map { Step(panel, it) }
        val area = h - TITLE
        // As large as it is in the game's own window, unless the moves would not fit then.
        val across = ((w - 90) / (steps.maxOfOrNull { it.right } ?: 1).coerceAtLeast(1)).coerceAtMost(STEP_SIZE)
        val down = ((area - 68) / (steps.maxOfOrNull { it.down } ?: 1).coerceAtLeast(1)).coerceAtMost(STEP_SIZE)
        fun column(step: Step) = x + 46 + step.right * across
        fun row(step: Step) = y + TITLE + 34 + step.down * down
        for (step in steps) {
            val before = steps.getOrNull(step.before) ?: continue
            line(column(before), row(before), column(before), row(step), WHITE, 5f)
            line(column(before), row(step), column(step), row(step), WHITE, 5f)
        }
        for (step in steps) {
            val cx = column(step)
            val cy = row(step)
            if (step.now) disc(cx, cy, 34f, WHITE)
            if (step.button in BUTTONS.indices) {
                picture(BUTTONS[step.button], cx - 27, cy - 27, 54f, 54f)
                if (!step.now) disc(cx, cy, 26f, SHADE)
            } else {
                disc(cx, cy, 21f, if (step.now) 0xffa46cf0.toInt() else 0xff6d5590.toInt())
                disc(cx, cy, 8f, WHITE)
            }
        }
    }

    private fun Pen.map(v: GamePanelFrame, x: Float, y: Float, w: Float, h: Float) {
        val panel = SamuraiChamplooFrame(v)
        window("MAP", x, y, w, h)
        if (panel.map != 1) return
        val cx = x + w / 2
        val cy = y + TITLE + (h - TITLE - 4) / 2
        canvas.save()
        canvas.clipRect(x + 4, y + TITLE, x + w - 4, y + h - 4)
        pictures.draw(
            canvas, "area", cx - panel.across / 16f * MAP_ACROSS, cy - panel.down / 16f * MAP_DOWN,
            AREA * MAP_ACROSS, AREA * MAP_DOWN,
        )
        canvas.restore()
        for (i in 0 until panel.nearby.coerceIn(0, SamuraiChamplooFrame.MAX_FOES)) {
            val fx = cx + panel.foeRight(i) / 16f * MAP_ACROSS
            val fy = cy + panel.foeDown(i) / 16f * MAP_DOWN
            if (fx > x + 14 && fx < x + w - 14 && fy > y + TITLE + 10 && fy < y + h - 14) box(fx - 9, fy - 9, 18f, 18f, 0xff8a2f2f.toInt(), 2f)
        }
        // He faces the way that the red end points.
        val angle = Math.toRadians(panel.angle.toDouble())
        val ahead = sin(angle).toFloat()
        val below = cos(angle).toFloat()
        fun wedge(back: Float, front: Float, half: Float, color: Int) {
            path.rewind()
            path.moveTo(cx + ahead * front, cy + below * front)
            path.lineTo(cx + ahead * back + below * half, cy + below * back - ahead * half)
            path.lineTo(cx + ahead * back - below * half, cy + below * back + ahead * half)
            path.close()
            fill(color)
            canvas.drawPath(path, paint)
        }
        wedge(-17f, 26f, 19f, 0xff2fbf3a.toInt())
        wedge(9f, 26f, 8f, 0xffe03030.toInt())
    }

    /** One value of the combo window: GamePanels::CHAMPLOO_STEP. */
    internal class Step(panel: SamuraiChamplooFrame, i: Int) {
        /** The place in [BUTTONS], or -1 for the start. */
        val button = panel.button(i) - 1
        val before = panel.before(i) - 1
        val right = panel.stepRight(i)
        val down = panel.stepDown(i)
        val now = panel.current(i)
    }

    internal companion object {
        /** How many of ten lamps the game lights for so many thousandths. */
        fun lampsLit(share: Int) = ((share * 10 + 500) / 1000).coerceIn(0, 10)

        /** With the digits that the game's pictures have, whatever the device's language writes. */
        fun padded(value: Int, digits: Int) = "%0${digits}d".format(Locale.ROOT, value)

        private val HEROES = listOf("jin", "mugen", "worso")
        private val BUTTONS = listOf("square", "triangle", "circle", "cross")

        /** Only the map is not among them, for not every place has one. */
        val NEEDED = HEROES + BUTTONS + listOf("money", "digits", "record")
        private val DRAWN = setOf(Item.Map, Item.Health, Item.Weapon, Item.Money, Item.Score, Item.Clock, Item.Style, Item.Energy)

        private const val PLATE_HEIGHT = 92f
        private const val SCALE = 640f / 144
        private val YELLOW = Sheet("digits", "1234567890", 10, 8, 16)
        private val RED = Sheet("digits", "1234567890", 10, 8, 16, top = 16)
        private val PINK = Sheet("digits", "1234567890", 10, 8, 16, top = 32)

        private const val TITLE = 44f
        private const val STEP_SIZE = 4.8f
        private const val AREA = 512

        /** Units for a pixel of the map, in the proportions of the game's screen. */
        private const val MAP_ACROSS = 3.2f
        private const val MAP_DOWN = 2.74f

        private const val WHITE = 0xfff4f4f4.toInt()
        private const val EDGE = 0xff2a2b2e.toInt()
        private const val GREY = 0xff858587.toInt()
        private const val SHADE = 0x48858587
    }
}
