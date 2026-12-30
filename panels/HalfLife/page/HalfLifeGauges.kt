// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader

/** Half-Life: the display of the suit, with every weapon he carries where the game's own list has it. */
internal class HalfLifeGauges : GameGauges() {
    override fun draws(pictures: Pictures): Set<Item> =
        if (NEEDED.all { it in pictures }) setOf(Item.Health, Item.Energy, Item.Ammunition) else emptySet()

    override val bar = BarColours(Pen.BLACK, Pen.INK, ORANGE)

    private val glow = Paint().apply { shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, 0xff241505.toInt(), Pen.BLACK, Shader.TileMode.CLAMP) }

    override fun Pen.ground() = canvas.drawPaint(glow)

    /** What he has for a weapon. A number below 0 is none at all. */
    private class Rounds(v: GamePanelFrame, weapon: Int) {
        private val bits = v.values[Field.Points.ordinal + weapon]
        val loaded = bits shr 16
        val spare = bits.toShort().toInt()
        val most = v.values[Field.Points.ordinal + WEAPONS + weapon]
    }

    override fun Pen.draw(v: GamePanelFrame) {
        // The game goes by these for its colour, too.
        val health = v[Field.Health]
        val color = if (health > 25) ORANGE else RED
        val row = at(110f)
        part("cross", 44f, row - 48, 96f, 96f, color)
        number(health, 160f, row, 100f, color)
        box(438f, row - 60, 5f, 120f, DIM, 0f)

        // The suit fills up from below.
        val suit = v[Field.Armour]
        val full = 116f * suit.coerceIn(0, 100) / 100
        part("nosuit", 474f, row - 58, 116f, 116f, ORANGE)
        canvas.save()
        canvas.clipRect(474f, row + 58 - full, 590f, row + 58)
        part("suit", 474f, row - 58, 116f, 116f, ORANGE)
        canvas.restore()
        number(suit, 606f, row, 100f, ORANGE)

        inHand(v, row)
        for ((column, weapons) in LIST.withIndex()) for ((line, weapon) in weapons.withIndex()) {
            weapon(v, weapon, 34f + column * 246, at(290f + line * 126))
        }
    }

    /** The rounds of the weapon in his hand: those in it, those he has for it, and the others it fires. */
    private fun Pen.inHand(v: GamePanelFrame, row: Float) {
        val weapon = v[Field.Selected]
        if (weapon == 0) return
        val rounds = Rounds(v, weapon)
        if (rounds.spare < 0) return
        val other = v.values[Field.Points.ordinal]
        val y = if (other >= 0) row - 34 else row
        var right = 1236f
        part("rounds$weapon", right - 66, y - 33, 66f, 66f, ORANGE)
        right -= 74
        right -= number(rounds.spare, right, y, 78f, ORANGE, right = true)
        if (rounds.loaded >= 0) {
            box(right - 20, y - 42, 5f, 84f, DIM, 0f)
            number(rounds.loaded, right - 34, y, 78f, ORANGE, right = true)
        }
        if (other >= 0) {
            part("rounds16", 1236f - 54, row + 26, 54f, 54f, ORANGE)
            number(other, 1236f - 62, row + 53, 52f, ORANGE, right = true)
        }
    }

    /** One place of the list, which stays dark until he finds the weapon for it. */
    private fun Pen.weapon(v: GamePanelFrame, weapon: Int, x: Float, y: Float) {
        val high = pick(106f, 128f)
        val there = v[Field.Weapons] ushr weapon and 1 != 0
        val chosen = there && v[Field.Selected] == weapon
        box(x, y, CELL, high, if (chosen) 0x50ffa018 else if (there) 0x24ffa018 else 0x0effa018, 4f)
        if (!there) return
        if (!part(if (chosen) "chosen$weapon" else "weapon$weapon", x + 4, y + 4, CELL - 8, (CELL - 8) * 45 / 170, ORANGE)) {
            label(NAMES[weapon - 1], x + CELL / 2, y + 48, 32f, ORANGE, Paint.Align.CENTER, bold = true, width = CELL - 20)
        }
        if (chosen) corners(x, y, high)
        val rounds = Rounds(v, weapon)
        if (rounds.spare < 0) return
        val foot = y + high - 21
        part("rounds$weapon", x + 8, foot - 16, 32f, 32f, ORANGE)
        val count = rounds.spare + max0(rounds.loaded)
        number(count, x + CELL - 10, foot, 32f, if (count > 0) ORANGE else RED, right = true)
        // The game's list has this bar as well.
        if (rounds.most > 0) {
            box(x + 48, foot - 4, 96f, 8f, 0x60ff3018, 0f)
            box(x + 48, foot - 4, 96f * min1(rounds.spare.toFloat() / rounds.most), 8f, GREEN, 0f)
        }
    }

    private fun max0(value: Int) = if (value > 0) value else 0
    private fun min1(value: Float) = if (value < 1) value else 1f

    /** The marks the game has around the weapon that is chosen. */
    private fun Pen.corners(x: Float, y: Float, high: Float) {
        for (sx in 0..1) for (sy in 0..1) {
            box(if (sx == 0) x else x + CELL - 20, if (sy == 0) y else y + high - 4, 20f, 4f, ORANGE, 0f)
            box(if (sx == 0) x else x + CELL - 4, if (sy == 0) y else y + high - 20, 4f, 20f, ORANGE, 0f)
        }
    }

    private fun Pen.part(name: String, x: Float, y: Float, w: Float, h: Float, color: Int) = picture(name, x, y, w, h, color)

    /** A number in the game's digits, [size] high with its middle at [y], and how wide it is. [x] is its left end or its [right] one. */
    private fun Pen.number(value: Int, x: Float, y: Float, size: Float, color: Int, right: Boolean = false): Float {
        val text = value.toString()
        val cell = size * DIGITS.width / DIGITS.height
        val wide = pictures.width(DIGITS, text) * cell / DIGITS.width
        if (wide > 0) {
            pictures.text(canvas, DIGITS, text, if (right) x - wide else x, y - size / 2, cell, size, color)
            return wide
        }
        label(text, x, y + size * 0.36f, size, color, if (right) Paint.Align.RIGHT else Paint.Align.LEFT, bold = true)
        return text.length * size * 0.6f
    }

    internal companion object {
        const val ORANGE = 0xffffa018.toInt()
        const val DIM = 0x70ffa018
        const val RED = 0xfffa3010.toInt()
        const val GREEN = 0xff40d020.toInt()

        const val WEAPONS = 16
        const val CELL = 228f

        /** The weapons by their numbers, in the five columns of the game's own list. */
        val LIST = listOf(listOf(1), listOf(2, 3), listOf(4, 7, 6), listOf(8, 9, 10, 11), listOf(12, 14, 13, 15))

        /** For as long as the pictures are not here. */
        val NAMES = listOf(
            "CROWBAR", "9MM", ".357", "MP5", "", "CROSSBOW", "SHOTGUN", "RPG", "TAU", "GLUON", "HIVE HAND", "GRENADE", "TRIPMINE", "SATCHEL", "SNARK",
        )

        val DIGITS = Sheet("digits", "0123456789", 10, 24, 24, shaped = true, gap = 3)

        private val NEEDED = listOf("digits", "cross", "suit", "nosuit") +
            LIST.flatten().flatMap { listOf("weapon$it", "chosen$it") } + (listOf(16) + LIST.flatten() - 1).map { "rounds$it" }
    }
}
