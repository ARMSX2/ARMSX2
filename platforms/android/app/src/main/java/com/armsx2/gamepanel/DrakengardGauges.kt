// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader
import java.util.Locale

/** Drakengard: the mission's painted map with every soldier on it, and beside it the state of Caim and his weapon. */
internal class DrakengardGauges : GameGauges() {
    /** Only the mission's map changes, which is the first of the game's pictures in memory. */
    override val ofScene: Int get() = GamePanelNative.DISC_PART shl 1
    override fun stays(name: String): Boolean = name != "field"

    override fun draws(pictures: Pictures): Set<Item> = when (NEEDED.filter { it !in pictures }) {
        emptyList<String>() -> DRAWN
        listOf("field") -> DRAWN - Item.Map
        else -> emptySet()
    }

    override val bar = BarColours(0xff14110d.toInt(), CREAM, GOLD)

    private val night = Paint().apply {
        shader = LinearGradient(0f, 0f, 0f, GamePanelFit.HEIGHT, 0xff2b2720.toInt(), 0xff100e0b.toInt(), Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(night)

    override fun Pen.draw(v: GamePanelFrame) {
        val side = pick(768f, 850f)
        field(v, 14f, GamePanelFit.HEIGHT / 2 - side / 2, side)

        val left = 14 + side + 16
        val wide = 1272 - left
        // A strip that is longer than the page, for its torn ends are not to be seen.
        canvas.save()
        canvas.clipRect(left, top, left + wide, bottom)
        pictures.draw(canvas, "paper", left, top - (bottom - top) * .12f, wide, (bottom - top) * 1.32f)
        canvas.restore()
        val x = left + 68
        val end = left + wide - 26

        val seconds = v.value(SECONDS)
        if (seconds >= 0) time(seconds, (x + end) / 2, at(38f), 68f)

        val chain = v.value(CHAIN)
        if (chain > 0) {
            val many = chain > 99
            val high = if (many) 52f else 72f
            picture("owl", x, at(126f), 112f, 91f)
            val right = number(chain, x + 122, at(134f) + 72 - high, high)
            if (many) picture("chain", right + 8, at(134f) + 50, 84f, 21f) else picture("chain", right + 12, at(134f) + 44, 104f, 26f)
        }

        val bars = x + 116
        picture("emblem", x - 14, at(236f), 148f, 120f)
        beads(bars, at(250f), end - bars, v.value(MAGIC).toFloat() / v.value(MOST_MAGIC).coerceAtLeast(1), MAGIC_COLOUR)
        beads(bars, at(250f) + 48, end - bars, v.value(HEALTH).toFloat() / v.value(MOST_HEALTH).coerceAtLeast(1), HEALTH_COLOUR)
        label("${v.value(HEALTH)} / ${v.value(MOST_HEALTH)}", end, at(250f) + 116, 32f, CREAM, Pen.RIGHT)

        val weaponLevel = v.value(WEAPON_LEVEL)
        if (weaponLevel > 0) {
            val needs = v.value(WEAPON_NEEDS)
            label(v.text(WEAPON_NAME, NAME_SIZE), x, at(586f), 42f, CREAM, bold = true, width = end - x)
            label("Lv. $weaponLevel", x, at(586f) + 42, 32f, SAND)
            if (needs > 0) label("${v.value(WEAPON_KILLS)} / $needs", end, at(586f) + 42, 32f, SAND, Pen.RIGHT)
            progress(x, at(586f) + 56, end - x, if (needs > 0) v.value(WEAPON_KILLS).toFloat() / needs else 1f)
        }

        label("Level ${v.value(LEVEL)}", x, at(742f), 42f, CREAM, bold = true)
        progress(x, at(742f) + 16, end - x, v.value(EXPERIENCE) / 1000f)

        picture("dragon", end - 160, at(396f), 160f, 128f)
        val kills = v.value(KILLS)
        val size = if (kills > 9999) 52f else 72f
        number(kills, end - 172 - widthOf(kills, size), at(396f) + 100 - size, size)
    }

    private fun GamePanelFrame.value(at: Int) = values[Field.Points.ordinal + at]

    private fun Pen.field(v: GamePanelFrame, x: Float, y: Float, side: Float) {
        picture("field", x, y, side, side)
        val soldiers = (0 until v[Field.Nearby].coerceIn(0, GamePanelFrame.CROWD_COUNT)).map { Spot(v.values[CROWD + it]) }
        // The markers point at the ground with their lower ends.
        for (soldier in soldiers) if (!soldier.target) marker("soldier", soldier, x, y, side, 21f, 21f, 19f)
        for (soldier in soldiers) if (soldier.target) disc(x + soldier.right * side, y + soldier.down * side - 14, 27f, GLOW)
        for (soldier in soldiers) if (soldier.target) marker("target", soldier, x, y, side, 46f, 46f, 34f)
        val hero = v.value(HERO)
        if (hero >= 0) marker("hero", Spot(hero), x, y, side, 42f, 70f, 35f)
    }

    private fun Pen.marker(name: String, spot: Spot, x: Float, y: Float, side: Float, w: Float, h: Float, above: Float) {
        picture(name, x + spot.right * side - w / 2, y + spot.down * side - above, w, h)
    }

    /** One place of GamePanels::Crowd, as a part of the map's side. */
    internal class Spot(packed: Int) {
        val right = (packed ushr 16) / 32767f
        val down = (packed ushr 1 and 0x7fff) / 32767f
        val target = packed and 1 != 0
    }

    /** Ten beads, as the game has them. The last one that is lit can be so in part. */
    private fun Pen.beads(x: Float, y: Float, w: Float, share: Float, color: Int) {
        box(x, y, w, 36f, SOCKET, 6f)
        val step = (w - 12) / BEADS
        for (i in 0 until BEADS) {
            val lit = (share * BEADS - i).coerceIn(0f, 1f)
            if (lit > 0) box(x + 6 + i * step + 1, y + 7, step - 3, 22f, (55 + lit * 200).toInt() shl 24 or color, 9f)
        }
    }

    private fun Pen.progress(x: Float, y: Float, w: Float, share: Float) {
        box(x, y, w, 18f, SOCKET, 4f)
        if (share > 0) box(x + 3, y + 3, (w - 6) * share.coerceAtMost(1f), 12f, GOLD, 3f)
    }

    /** A number in the game's digits from [x] on. Returns where it ends. */
    private fun Pen.number(value: Int, x: Float, y: Float, size: Float): Float {
        pictures.text(canvas, DIGITS, "$value", x, y, size * 2 / 3, size, 0)
        return x + widthOf(value, size)
    }

    private fun widthOf(value: Int, size: Float) = "$value".length * size * 2 / 3

    private fun Pen.time(seconds: Int, middle: Float, y: Float, size: Float) {
        val cell = size * 2 / 3
        val gap = cell / 2
        pictures.text(canvas, DIGITS, twoDigits(seconds / 60), middle - gap / 2 - cell * 2, y, cell, size, 0)
        pictures.text(canvas, DIGITS, twoDigits(seconds % 60), middle + gap / 2, y, cell, size, 0)
        for (part in listOf(.36f, .7f)) disc(middle, y + size * part, size / 14, YELLOW)
    }

    internal companion object {
        const val HERO = 0
        const val SECONDS = 1
        const val HEALTH = 2
        const val MOST_HEALTH = 3
        const val MAGIC = 4
        const val MOST_MAGIC = 5
        const val CHAIN = 6
        const val KILLS = 7
        const val LEVEL = 8
        const val EXPERIENCE = 9
        const val WEAPON_LEVEL = 10
        const val WEAPON_KILLS = 11
        const val WEAPON_NEEDS = 12
        const val WEAPON_NAME = 13
        const val NAME_SIZE = 6

        val CROWD = Field.Points.ordinal + GamePanelFrame.POINT_COUNT

        val NEEDED = listOf("field", "digits", "chain", "owl", "soldier", "target", "hero", "paper", "dragon", "emblem")
        private val DRAWN = setOf(Item.Map, Item.Health, Item.Magic, Item.Style, Item.Score)
        private val DIGITS = Sheet("digits", "0123456789", 10, 16, 24)

        /** With the digits that the game's picture has, whatever the device's language writes. */
        fun twoDigits(value: Int) = "%02d".format(Locale.ROOT, value)

        private const val BEADS = 10
        private const val HEALTH_COLOUR = 0xe8d62a
        private const val MAGIC_COLOUR = 0x2fc24a
        private const val SOCKET = 0xff1a1612.toInt()
        private const val CREAM = 0xfff3e8cf.toInt()
        private const val SAND = 0xffd9c8a0.toInt()
        private const val GOLD = 0xffd9a441.toInt()
        private const val YELLOW = 0xffffe08a.toInt()
        private const val GLOW = 0x70ffc83a
    }
}
