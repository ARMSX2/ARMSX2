// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

import java.util.Locale

/** A match clock, both line-ups and the overhead view. The teams keep their colours when they change ends. */
internal class FifaGauges : GameGauges() {
    override val bar = BarColours(NIGHT, WHITE, GOLD)
    override fun draws(pictures: Pictures) = setOf(Item.Map)

    override fun Pen.ground() {
        canvas.drawColor(NIGHT)
        box(0f, top, 1280f, 146f * tall, STRIP, 0f)
        for (i in 0..11) {
            box(256f + 64 * i, at(171f), 64f, 526f * tall, if (i % 2 == 0) GRASS else TURF, 0f)
        }
        stroke(CHALK, 3f)
        canvas.drawRect(269f, at(187f), 1011f, at(681f), paint)
        canvas.drawCircle(640f, at(434f), 64f, paint)
        for (left in listOf(269f, 893f)) {
            val goal = if (left == 269f) 269f else 971f
            canvas.drawRect(left, at(289f), left + 118f, at(579f), paint)
            canvas.drawRect(goal, at(368f), goal + 40f, at(500f), paint)
        }
        line(640f, at(187f), 640f, at(681f), CHALK, 3f)
        for (x in listOf(348f, 640f, 932f)) disc(x, at(434f), 4f, CHALK)
        for (x in listOf(261f, 1011f)) box(x, at(405f), 8f, 58f * tall, WHITE, 0f)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val seconds = v[Field.LapTime] / 1000
        val time = "%02d:%02d".format(Locale.ROOT, seconds / 60, seconds % 60)
        label(time, 640f, at(129f), 39f * tall, GOLD, Pen.CENTER, true, 207f)
        label("${v[Field.Score]}  –  ${v[Field.Goals]}", 640f, at(77f), 76f * tall, WHITE, Pen.CENTER, true, 236f)

        for (side in 0..1) {
            val team = GamePanelFrame.POINT_COUNT + side * 192
            val colour = v.values[Field.Points.ordinal + 23 + side]
            val shirt = 22f + 1020f * side
            val centre = 315f + 650f * side
            box(16f + 1020f * side, at(22f), 228f, 10f * tall, colour, 0f)
            label(v.utf8(team, 4), 130f + 1020f * side, at(109f), 74f * tall, WHITE, Pen.CENTER, true, 206f)
            label(v.utf8(team + 4, 12), centre + (1 - 2 * side) * 59, at(92f), 50f * tall, WHITE, Pen.CENTER, true, 248f)
            var selected = ""
            for (i in 0..10) {
                val player = team + (i + 1) * 16
                val name = v.utf8(player, 15)
                val number = v.utf8(player + 15, 1)
                val active = v[Field.Selected] and (1 shl (side * 11 + i)) != 0
                val y = 171f + 48f * i
                if (active) selected = "$number   $name"
                if (active || i % 2 == 0) box(shirt - 11f, at(y), 238f, 46f * tall, if (active) GOLD else STRIP, 0f)
                label(number, shirt + 22f, at(y + 34), 33f * tall, if (active) NIGHT else GOLD, Pen.CENTER, true, 47f)
                val short = if (labelWidth(name, 26f, active) > 167f) name.substringAfter(". ") else name
                var text = short
                if (labelWidth(text, 26f, active) > 167f) {
                    while (text.isNotEmpty() && labelWidth("$text…", 26f, active) > 167f) text = text.dropLast(1)
                    text += "…"
                }
                label(text, shirt + 52f, at(y + 33), 27f * tall, if (active) NIGHT else WHITE, bold = active, width = 167f)
            }
            box(16f + 635f * side, at(719f), 613f, 68f * tall, STRIP, 0f)
            box(16f + 1228f * side, at(719f), 20f, 68f * tall, colour, 0f)
            label(selected.ifEmpty { v.utf8(team + 4, 12) }, 323f + 634f * side, at(768f), 42f * tall,
                if (selected.isEmpty()) SILVER else GOLD, Pen.CENTER, true, 550f)
        }
        // Draw the ball and highlighted players above overlapping markers.
        for (highlighted in listOf(false, true)) {
            for (i in 0..21) {
                if ((v[Field.Selected] and (1 shl i) != 0) != highlighted) continue
                val x = east(v, i)
                val y = south(v, i)
                if (highlighted) disc(x, y, 23f, GOLD)
                disc(x, y, 17f, NIGHT)
                disc(x, y, 14f, WHITE)
                disc(x, y, 12f, v.values[Field.Points.ordinal + 23 + i / 11])
            }
        }
        val x = east(v, 22)
        val y = south(v, 22)
        disc(x, y, 12f, NIGHT)
        if (!pictures.part(canvas, "pitch", 105, 21, 123, 39, x - 10f, y - 10f, 20f, 20f)) {
            disc(x, y, 8f, WHITE)
            disc(x, y, 3.5f, NIGHT)
        }
    }

    private fun east(v: GamePanelFrame, i: Int) = 640f + v.pointX(i).coerceIn(-1000, 1000) * .371f
    private fun Pen.south(v: GamePanelFrame, i: Int) = at(434f + v.pointY(i).coerceIn(-1000, 1000) * .247f)

    private companion object {
        const val NIGHT = 0xff0c1720.toInt()
        const val STRIP = 0xff182a38.toInt()
        const val GOLD = 0xffffd14c.toInt()
        const val WHITE = 0xfff5fafb.toInt()
        const val SILVER = 0xff92aabd.toInt()
        const val GRASS = 0xff267557.toInt()
        const val TURF = 0xff237052.toInt()
        const val CHALK = 0xaad9efea.toInt()
    }
}
