// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Shader

/** Batman: Rise of Sin Tzu: the gauges and gadgets of both players in the game's own frames, and above them the goals and the time. */
internal class SinTzuGauges : GameGauges() {
    override fun draws(pictures: Pictures): Set<Item> = if (NEEDED.all { it in pictures }) setOf(Item.Health) else emptySet()

    override val bar = BarColours(0xff0c1019.toInt(), Pen.INK, RED)

    private val dusk = Paint().apply {
        shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, 0xff0c1019.toInt(), 0xff3c1016.toInt(), Shader.TileMode.CLAMP)
    }

    private val path = Path()

    override fun Pen.ground() = canvas.drawPaint(dusk)

    private class Player(v: GamePanelFrame, val number: Int) {
        private val values = List(PLAYER_VALUES) { v.values[Field.Points.ordinal + PLAYERS + number * PLAYER_VALUES + it] }
        val there = values[0] != 0
        val sign = values[1]
        val health = values[2] / 1000f
        val power = values[3] / 100f
        val count = values[4]
        val gadget = values[5]
    }

    override fun Pen.draw(v: GamePanelFrame) {
        goals(v)
        val players = (0..1).map { Player(v, it) }.filter { it.there }
        if (players.size == 1) player(players[0], at(470f) + grow(0f, 20f), grow(1.2f, 1.3f))
        else for (player in players) player(player, if (player.number == 0) at(340f) + grow(0f, 20f) else at(640f) + grow(0f, 125f), grow(1f, 1.1f))
    }

    /** The usual goal is on the left, the other one on the right, and the time between them. Alone, a goal is in the middle. */
    private fun Pen.goals(v: GamePanelFrame) {
        fun value(at: Int) = v.values[Field.Points.ordinal + at]
        val seconds = value(SECONDS)
        val y = at(110f) - grow(0f, 55f)
        // Some have an icon and no numbers.
        val there = (0..1).filter { value(it * GOAL_VALUES + GOAL_ALL) >= 0 || value(it * GOAL_VALUES + GOAL_ICON) >= 0 }
        val both = there.size == 2
        for (goal in there) {
            val from = goal * GOAL_VALUES
            val text = if (value(from + GOAL_ALL) >= 0) "${value(from + GOAL_DONE)}/${value(from + GOAL_ALL)}" else ""
            val icon = value(from + GOAL_ICON)
            val size = if (both) minOf(54f, 54f * MOST_WIDE / (wide(text, 54f) + 87f)) else 76f
            val sign = if (icon >= 0) size * 1.6f else 0f
            val wide = wide(text, size) + sign
            val left = if (both) (if (goal == 0) 40f else 1240 - wide) else (if (seconds >= 0) 400f else 640f) - wide / 2
            if (icon >= 0) picture("goal$icon", left - 8, y - sign / 2, sign, sign)
            number(text, left + wide, y, size, Paint.Align.RIGHT)
        }
        if (seconds >= 0) {
            number("%02d:%02d".format(java.util.Locale.ROOT, seconds / 60, seconds % 60), if (both || there.isEmpty()) 640f else 860f, y, if (both) 70f else 96f, Paint.Align.CENTER)
        }
    }

    /** The first one looks to the right and the second one to the left, as in the game. */
    private fun Pen.player(player: Player, y: Float, size: Float) {
        val k = 4.2f * size
        val right = player.number == 1
        val color = if (right) BLUE else SILVER
        // From here on in the units of the game's screen, from the outer end of the frame.
        val across = 200 * k
        val outer = if (size > 1.15f) (1280 - across) / 2 else 40f
        val top = if (size > 1.15f) y - 32 * k - 60 else y - 32 * k
        fun x(from: Float, wide: Float) = if (right) 1280 - outer - (from + wide) * k else outer + from * k

        mirrored(right) {
            for ((i, end) in FRAME_ENDS.withIndex()) {
                val start = if (i == 0) 0 else FRAME_ENDS[i - 1]
                picture("frame$i", outer + start * k, top, (end - start) * k, 64 * k, color)
            }
            bar("health", outer + 37 * k, top + 2.5f * k, 108 * k, 11.5f * k, 12, 57, player.health, 0)
            if (player.power >= 1) stretched("glow", outer + 43 * k, top + 14.5f * k, 136 * k, 12 * k, 5, 59, GLOW)
            bar("power", outer + 43 * k, top + 14.5f * k, 136 * k, 12 * k, 8, 60, player.power, if (player.power >= 1) YELLOW else 0)
        }
        if (player.sign >= 0) picture("sign${player.sign}", x(2f, 40f), top + 2 * k, 64 * k, 64 * k)
        number("${player.count}", x(163.5f, 0f), top + 7.5f * k, 9.5f * k, Paint.Align.CENTER)

        // In a page for one player the gadget is below the gauges, otherwise next to them.
        if (size > 1.15f) gadget(player.gadget, 640f, top + 64 * k + grow(10f, 40f), 2.5f * size, color)
        else gadget(player.gadget, if (right) 215f else 1065f, y - 130, 2.5f, color)
    }

    /** Draws as if the page were seen in a mirror. */
    private inline fun Pen.mirrored(yes: Boolean, draw: () -> Unit) {
        canvas.save()
        if (yes) canvas.scale(-1f, 1f, 640f, 0f)
        draw()
        canvas.restore()
    }

    /** A picture of 64 by 32 whose bar, from [from] to [to] and in the 12 rows from the tenth on, comes to be in this place. */
    private fun Pen.stretched(name: String, x: Float, y: Float, w: Float, h: Float, from: Int, to: Int, color: Int) {
        val across = w / (to - from)
        val down = h / 12
        picture(name, x - from * across, y - 10 * down, 64 * across, 32 * down, color)
    }

    /** Only [part] of a bar, with a slanted end. What is left of [from] is its dark edge. */
    private fun Pen.bar(name: String, x: Float, y: Float, w: Float, h: Float, from: Int, to: Int, part: Float, color: Int) {
        if (part <= 0) return
        val end = x + w * part
        canvas.save()
        path.rewind()
        path.moveTo(x, y)
        path.lineTo(if (part < 1) end - h * .3f else end, y)
        path.lineTo(end, y + h)
        path.lineTo(x, y + h)
        path.close()
        canvas.clipPath(path)
        stretched(name, x, y, w, h, from, to, color)
        canvas.restore()
    }

    /** The gadget between the wings of its frame, which is 151 by 75 in the game. */
    private fun Pen.gadget(number: Int, x: Float, y: Float, k: Float, color: Int) {
        for (side in 0..1) {
            mirroredAt(side == 1, x) {
                picture("wing0", x - 18 * k, y + 5 * k, 16 * k, 16 * k, color)
                picture("wing1", x - 33 * k, y + 30 * k, 8 * k, 16 * k, color)
                picture("wing2", x - 65 * k, y + 50 * k, 64 * k, 16 * k, color)
                picture("wing3", x - 17 * k, y + 66 * k, 16 * k, 8 * k, color)
            }
        }
        disc(x, y + 42 * k, 21f * k, color)
        disc(x, y + 42 * k, 19f * k, 0xff10141e.toInt())
        if (number >= 0) picture("gadget$number", x - 18 * k, y + 24 * k, 36 * k, 36 * k)
    }

    private inline fun Pen.mirroredAt(yes: Boolean, x: Float, draw: () -> Unit) {
        canvas.save()
        if (yes) canvas.scale(-1f, 1f, x, 0f)
        draw()
        canvas.restore()
    }

    private fun Pen.wide(text: String, size: Float): Float {
        val wide = pictures.width(DIGITS, text)
        return if (wide > 0) wide * size / DIGITS.height else text.length * size * .8f
    }

    /** A number in the game's digits, [size] high with its middle at [y]. */
    private fun Pen.number(text: String, x: Float, y: Float, size: Float, align: Paint.Align) {
        val wide = wide(text, size)
        val left = if (align == Paint.Align.RIGHT) x - wide else x - wide / 2
        if (!pictures.text(canvas, DIGITS, text, left, y - size / 2, size * DIGITS.width / DIGITS.height, size, 0)) {
            label(text, x, y + size * 0.36f, size, Pen.INK, align, bold = true)
        }
    }

    internal companion object {
        const val GOAL_ICON = 0
        const val GOAL_DONE = 1
        const val GOAL_ALL = 2
        const val GOAL_VALUES = 3
        const val SECONDS = 6
        const val PLAYERS = 7
        const val PLAYER_VALUES = 6

        /** Where the pieces of the frame end. */
        private val FRAME_ENDS = listOf(16, 48, 56, 136, 200)

        /** How wide each of two goals can be next to the time. */
        private const val MOST_WIDE = 420f

        private const val RED = 0xffff5a50.toInt()
        private const val SILVER = 0xffc4ccd8.toInt()
        private const val BLUE = 0xff3c8cf0.toInt()
        private const val YELLOW = 0xffffb800.toInt()
        private const val GLOW = 0xffffe860.toInt()

        private val DIGITS = Sheet("digits", "0123456789:/", 12, 38, 34, shaped = true, gap = -2)

        val NEEDED = listOf("digits", "health", "power", "glow") + (0..3).map { "sign$it" } + (0..6).map { "gadget$it" } + (0..2).map { "goal$it" } +
            (0..3).map { "wing$it" } + (0..4).map { "frame$it" }
    }
}
