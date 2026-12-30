// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import android.graphics.Bitmap

/** The two wanted columns, objective range and falling altimeter. The map stays on the main screen. */
internal class JustCauseGauges : GameGauges() {
    override val bar = BarColours(DARK, WHITE, LIME)
    override val gameFont = GameFont(
        "type", GameFont.Table("type letters"), capital = 10f, base = 13f, space = 5, steady = true, scale = 3,
    )
    private val large = LargerLetters(gameFont)

    override fun pictures(textures: Map<String, Bitmap>) = large.of(textures)

    override fun draws(pictures: Pictures): Set<Item> = buildSet {
        if ("objective" in pictures) add(Item.Goal)
        if ("altimeter" in pictures) add(Item.Altitude)
    }

    override fun Pen.ground() {
        canvas.drawColor(DARK)
        for (i in -8..24) {
            val x = i * 64f
            line(x, top, x, bottom, GRID)
            line(left, x, right, x, GRID)
        }
        for (i in -40..240) line(left, i * 5f, right, i * 5f, 0x1d020905)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = JustCauseFrame(v)
        val altitude = panel.altitude
        val levels = panel.heat >= 0 || panel.wanted >= 0
        if (levels) {
            label("WANTED", 199f, at(83f), 50f * tall, LIME, Pen.CENTER, true, 315f)
            column(57f, 11, panel.heat)
            column(203f, 10, panel.wanted)
        }
        if (altitude >= 0) {
            label("ALT", 1148f, at(83f), 50f * tall, LIME, Pen.CENTER, true, 152f)
            altimeter(altitude, panel.height, panel.opacity)
        }
        val start = if (levels) 384f else 48f
        val end = if (altitude >= 0) 1024f else 1232f
        objective(start, end, panel.reach, panel.miles != 0)
    }

    private fun Pen.column(x: Float, badge: Int, value: Int) {
        if (value < 0) return
        for (row in 0..5) {
            val y = at(116f + 109f * row)
            val h = 101f * tall
            val lit = row < 5 && value == 5 - row
            box(x, y, 137f, h, BLACK, 0f)
            val cell = if (row == 5) badge else (if (lit) 9 else 4) - row
            if (!pictures.cell(canvas, "levels", cell, 16, 16, 16, x, y, 137f, h)) {
                val fill = when {
                    row == 5 -> if (badge == 11) PURPLE else TEAL
                    lit -> RED
                    else -> GRID
                }
                box(x + 6, y + 6, 125f, h - 12, fill, 0f)
                if (lit) label(value.toString(), x + 68, y + h * .8f, 81f * tall, WHITE, Pen.CENTER, true, 114f)
            }
        }
    }

    private fun Pen.altimeter(altitude: Int, terrain: Int, opacity: Int) {
        val x = 1077f
        val y = at(116f)
        val h = 646f * tall
        if (!picture("altimeter", x, y, 142f, h)) {
            box(x, y, 142f, h, BLACK, 0f)
            for (tick in 0..20) {
                val mark = y + (.04f + .046f * tick) * h
                line(x + (if (tick % 5 == 0) 22f else 74f), mark, x + 119f, mark, GRID, 6f)
            }
        }
        if (terrain > 0) box(x + 34, y + h * (.96f - terrain / 1000f), 74f, h * terrain / 1000f, WHITE, 0f)
        val hand = y + h * (1 - altitude / 1000f)
        line(x + 34, hand, x + 108, hand, (opacity shl 24) or 0x00ffffff, 16f * tall)
    }

    private fun Pen.objective(start: Float, end: Float, distance: Int, yards: Boolean) {
        val x = (start + end) / 2
        val width = end - start
        val size = grow(330f, 416f)
        val y = at(337f)
        label("OBJECTIVE", x, at(83f), 50f * tall, LIME, Pen.CENTER, true, width - 30)
        val active = distance >= 0
        disc(x, y, size * .556f, GRID)
        disc(x, y, size * .543f, DARK)
        disc(x, y, size * .48f, BLACK)
        if (active && !picture("objective", x - size / 2, y - size / 2, size, size)) {
            disc(x, y, size * .43f, WHITE)
            disc(x, y, size * .4f, RED)
        }
        if (!active) line(x - 68, y, x + 68, y, GRID, 12f)
        box(start, at(570f), width, 192f * tall, BLACK, 0f)
        line(start, at(570f), end, at(570f), GRID, 5f)
        if (active) {
            label(distance.toString(), end - 171f, at(728f), 171f * tall, WHITE, Pen.RIGHT, true, width - 188f)
            label(if (yards) "YD" else "M", end - 30f, at(728f), 89f * tall, WHITE, Pen.RIGHT, true, 124f)
        } else {
            label("--", x, at(722f), 155f * tall, GRID, Pen.CENTER, true)
        }
    }

    private companion object {
        const val DARK = 0xff19251f.toInt()
        const val BLACK = 0xff090f0e.toInt()
        const val GRID = 0xff354a40.toInt()
        const val WHITE = 0xffebede4.toInt()
        const val LIME = 0xffd5ef77.toInt()
        const val RED = 0xffb11d19.toInt()
        const val PURPLE = 0xff4e3a75.toInt()
        const val TEAL = 0xff009c8d.toInt()
    }
}
