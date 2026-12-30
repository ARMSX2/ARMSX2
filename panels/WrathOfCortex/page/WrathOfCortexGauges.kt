// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Shader

/** The steel display from the pause menu, with the three counters from play and the level's title. */
internal class WrathOfCortexGauges : GameGauges() {
    override val bar = BarColours(LIGHT, NAVY, NAVY)
    override fun draws(pictures: Pictures) = setOf(Item.Score)

    private val steel = Paint().apply {
        shader = LinearGradient(0f, -80f, 130f, 800f, LIGHT, SLATE, Shader.TileMode.CLAMP)
    }

    override fun Pen.ground() = canvas.drawPaint(steel)

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = WrathOfCortexFrame(v)
        well(112f, 25f, 1056f, 130f)
        raised(panel.levelName, 640f, 118f, 77f, 986f, GOLD)
        for (x in listOf(57f, 1223f)) {
            bolt(x, at(88f))
            bolt(x, at(712f))
        }

        val crates = panel.targets
        val width = if (crates > 0) 344f else 575f
        val x = 40f + width / 2
        well(40f, 201f, width, 294f)
        fruit(x, at(260f))
        raised("WUMPA", x, 354f, 46f, 300f, GOLD)
        raised(panel.score.toString(), x, 466f, 121f, 290f, ORANGE)

        well(1240f - width, 201f, width, 294f)
        for (k in -1..1) {
            val place = 1280f - x + k * 76f
            disc(place, at(260f), 31f, BLACK)
            disc(place, at(260f), 25f, if (panel.lives > k + 1) LIME else SLATE)
            disc(place - 8, at(260f) - 9, 7f, LIGHT)
        }
        raised("LIVES", 1280 - x, 354f, 46f, 300f, GOLD)
        raised(panel.lives.toString(), 1280 - x, 466f, 121f, 290f, ORANGE)

        if (crates > 0) {
            well(420f, 201f, 440f, 294f)
            val y = at(260f)
            box(598f, y - 42, 84f, 84f, WOOD, 4f)
            box(607f, y - 33, 66f, 66f, DARK, 2f)
            label("?", 640f, y + 23, 65f, GOLD, Pen.CENTER, true)
            raised("CRATES", 640f, 354f, 46f, 352f, GOLD)
            raised("${panel.primaryDone}/$crates", 640f, 456f, 100f, 386f, GOLD)
        }

        well(111f, 550f, 1058f, 225f)
        crystal(224f, at(662f))
        raised("CRYSTALS", 497f, 630f, 44f, 390f, GOLD)
        raised("${panel.crystals}/25", 497f, 728f, 94f, 380f, ORANGE)
        line(743f, at(584f), 743f, at(741f), SLATE, 6f)
        raised("COMPLETE", 948f, 630f, 44f, 330f, GOLD)
        raised("${panel.progress}%", 948f, 728f, 94f, 333f, ORANGE)
    }

    private fun Pen.well(x: Float, y: Float, w: Float, h: Float) {
        box(x - 9, at(y) - 8, w + 18, h * tall + 18, LIGHT, 38f)
        box(x - 9, at(y) - 10, w + 18, h * tall + 12, DARK, 38f)
        box(x, at(y), w, h * tall, NAVY, 32f)
    }

    private fun Pen.raised(text: String, x: Float, y: Float, size: Float, width: Float, color: Int) {
        val h = grow(size, size * 1.16f)
        label(text, x + 4, at(y) + 8, h, BLACK, Pen.CENTER, true, width)
        label(text, x, at(y), h, color, Pen.CENTER, true, width)
    }

    private fun Pen.bolt(x: Float, y: Float) {
        disc(x, y, 26f, DARK)
        disc(x, y, 21f, LIGHT)
        disc(x, y + 3, 17f, SLATE)
        line(x - 12, y - 12, x + 12, y + 12, NAVY, 6f)
    }

    private fun Pen.fruit(x: Float, y: Float) {
        disc(x - 14, y + 5, 31f, ORANGE)
        disc(x + 14, y + 5, 31f, ORANGE)
        disc(x, y + 15, 26f, GOLD)
        disc(x - 17, y - 3, 24f, RED)
        disc(x + 17, y - 3, 24f, RED)
        line(x, y - 19, x + 6, y - 43, WOOD, 7f)
        line(x, y - 30, x - 21, y - 41, LIME, 12f)
        disc(x - 25, y - 12, 7f, LIGHT)
    }

    private fun Pen.crystal(x: Float, y: Float) {
        for (side in listOf(-1f, 1f)) {
            fill(if (side < 0) PINK else VIOLET)
            path.rewind()
            path.moveTo(x, y - 84 * tall)
            path.lineTo(x + 46 * side, y - 18 * tall)
            path.lineTo(x + 32 * side, y + 43 * tall)
            path.lineTo(x, y + 84 * tall)
            path.close()
            canvas.drawPath(path, paint)
        }
        line(x - 28, y - 18 * tall, x, y - 73 * tall, BRIGHT, 9f)
        line(x - 28, y - 18 * tall, x - 14, y + 38 * tall, BRIGHT, 9f)
    }

    private companion object {
        const val NAVY = 0xff192633.toInt()
        const val DARK = 0xff35434a.toInt()
        const val SLATE = 0xff71848c.toInt()
        const val LIGHT = 0xffebf1ff.toInt()
        const val BLACK = 0xff060811.toInt()
        const val GOLD = 0xffffd54c.toInt()
        const val ORANGE = 0xffff951a.toInt()
        const val RED = 0xffe53617.toInt()
        const val LIME = 0xffa8da39.toInt()
        const val WOOD = 0xffa55f2b.toInt()
        const val VIOLET = 0xff8324ba.toInt()
        const val PINK = 0xffe755ef.toInt()
        const val BRIGHT = 0xffffb8ff.toInt()
    }
}
