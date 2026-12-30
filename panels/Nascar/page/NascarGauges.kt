// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import com.armsx2.gamepanel.Pen.Companion.CENTER
import com.armsx2.gamepanel.Pen.Companion.RIGHT
import java.util.Locale

internal class NascarGauges : GameGauges() {
    override val bar = BarColours(STEEL, WHITE, ORANGE)
    override fun draws(pictures: Pictures) = setOf(Item.Speed, Item.Rank, Item.Lap, Item.Times)

    override fun Pen.ground() {
        canvas.drawColor(STEEL)
        for (i in -80..80) {
            val x = 20f * i
            line(x + top, top, x + bottom, bottom, RIB, 7f)
        }
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val panel = NascarFrame(v)
        strip(44f, 24f, 478f, 118f, 256f)
        strip(540f, 24f, 696f, 118f, 736f)
        label("pos", 150f, at(101f), 58f * tall, ORANGE, CENTER, true, 175f)
        label(panel.rank.toString(), 466f, at(117f), 96f * tall, WHITE, RIGHT, true, 173f)
        label("lap", 638f, at(101f), 58f * tall, ORANGE, CENTER, true, 162f)
        label("${panel.lap}/${panel.laps}", 1192f, at(117f), 96f * tall, WHITE, RIGHT, true, 424f)

        dash(v)
        time("prev lap", panel.lastLap, 523f)
        time("lap time", panel.lapTime, 610f)
        time("best lap", panel.bestLap, 697f)
    }

    private fun Pen.strip(x: Float, y: Float, w: Float, h: Float, split: Float) {
        box(x, at(y) + 3, w, h * tall, BLACK, 17f)
        box(x, at(y), w, h * tall, EDGE, 17f)
        box(x + 3, at(y) + 3, w - 6, h * tall - 6, GLASS, 15f)
        box(x + 5, at(y) + 5, split - x - 5, h * tall - 10, DARK, 12f)
        line(split, at(y) + 4, split, at(y + h) - 4, EDGE, 3f)
    }

    private fun Pen.dash(v: GamePanelFrame) {
        val panel = NascarFrame(v)
        val y = at(333f)
        box(80f, at(196f), 1120f, 276f * tall, BLACK, 20f)
        box(86f, at(201f), 1108f, 262f * tall, SILVER, 15f)
        box(260f, at(216f), 917f, 25f * tall, BLUE, 5f)
        box(260f, at(255f), 917f, 155f * tall, BLACK, 6f)
        box(260f, at(424f), 917f, 10f * tall, GREEN, 2f)
        box(260f, at(438f), 917f, 10f * tall, RED, 2f)
        for (x in listOf(64f, 1216f)) {
            disc(x, y, 26f, BLACK)
            disc(x, y, 21f, SILVER)
            line(x - 13f, y, x + 13f, y, DARK, 7f)
            line(x, y - 13f, x, y + 13f, DARK, 7f)
        }

        val x = 296f
        val radius = 170f * tall
        disc(x, y, radius, BLACK)
        disc(x, y, radius - 5f, SILVER)
        disc(x, y, radius - 17f, STEEL)
        disc(x, y, radius - 23f, BLACK)
        label(panel.speed.toString(), x, at(354f), 150f * tall, ORANGE, CENTER, true, 246f * tall)
        label("mph", x, at(417f), 48f * tall, ORANGE, CENTER, true, 154f * tall)

        label(panel.revs.toString(), 886f, at(371f), 106f * tall, WHITE, RIGHT, true, 340f)
        label("RPM", 900f, at(365f), 39f * tall, WHITE, bold = true, width = 117f)
        line(1036f, at(272f), 1036f, at(393f), GLASS, 4f)
        val gear = panel.gear
        label(if (gear < 0) "N" else RaceText.gear(gear), 1106f, at(372f), 109f * tall, ORANGE, CENTER, true, 119f)
    }

    private fun Pen.time(title: String, ms: Int, y: Float) {
        val value = when {
            ms < 0 -> "--:--.---"
            ms < 60000 -> String.format(Locale.ROOT, "%d.%03d", ms / 1000, ms % 1000)
            else -> String.format(Locale.ROOT, "%d:%02d.%03d", ms / 60000, ms / 1000 % 60, ms % 1000)
        }
        strip(44f, y, 1192f, 79f, 535f)
        label(title, 490f, at(y + 57f), 51f * tall, ORANGE, RIGHT, true, 414f)
        label(value, 1186f, at(y + 61f), 59f * tall, if (ms < 0) SILVER else WHITE, RIGHT, true, 595f)
    }

    private companion object {
        const val STEEL = 0xff151820.toInt()
        const val RIB = 0xff1d212b.toInt()
        const val BLACK = 0xff050609.toInt()
        const val DARK = 0xff151419.toInt()
        const val GLASS = 0xff292b33.toInt()
        const val EDGE = 0xff696977.toInt()
        const val SILVER = 0xffaaa9b2.toInt()
        const val WHITE = 0xffeeeeef.toInt()
        const val ORANGE = 0xffffa13f.toInt()
        const val BLUE = 0xff004678.toInt()
        const val GREEN = 0xff13502a.toInt()
        const val RED = 0xff89181b.toInt()
    }
}
