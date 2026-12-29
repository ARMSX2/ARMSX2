// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

package com.armsx2.gamepanel

/** The ornaments and life gauge from Player Data. The finder and the filament remain on the game screen. */
internal class FatalFrameGauges : GameGauges() {
    override val bar = BarColours(EBONY, PAPER, GOLD)

    override fun Pen.ground() {
        canvas.drawColor(EBONY)
    }

    override fun Pen.draw(v: GamePanelFrame) {
        val p = Field.Points.ordinal
        val data = v.values
        val banner = pictures.part(canvas, "life", 0, 0, 256, 59, 23f, at(26f), 768f, 177f * tall)
        if (!banner) {
            border(23f, 26f, 768f, 177f)
            caption("LIFE", 363f, 73f)
            caption("FILM", 363f, 156f)
            caption("STONE", 684f, 156f)
        }
        val dial = grow(170f, 192f)
        pictures.part(canvas, "dial", 0, 0, 162, 153, 220f - dial / 2, at(114f) - dial / 2, dial, dial)
        box(319f, at(82f), 436f, 19f * tall, BLACK, 1f)
        val left = v[Field.Health] * 436f / 500
        box(319f, at(82f), left, 19f * tall, if (left > 108) ICE else BLOOD, 0f)
        box(319f, at(82f), left, 5f * tall, 0x51ffffff, 0f)
        val film = if (v[Field.Held] == 0) "–" else "×${v[Field.Clip]}"
        number(film, 499f, 177f, 57f, 139f)
        number("×${data[p + 4]}", 685f, 192f, 41f, 137f)

        border(818f, 26f, 435f, 177f)
        caption("SCORE", 1036f, 84f)
        number(v[Field.Score].toString(), 1036f, 171f, 85f, 393f)

        pane(27f, 559f)
        if (!pictures.part(canvas, "camera", 13, 3, 115, 27, 167f, at(255f), 279f, 58f * tall)) {
            caption("CAMERA", 306f, 300f)
        }
        for (i in 0..3) {
            val y = 328f + i * 62
            val active = i + 1 == v[Field.Held]
            if (active) {
                box(57f, at(y), 500f, 61f * tall, 0x80426376.toInt(), 4f)
                box(57f, at(y), 6f, 61f * tall, ICE, 2f)
            }
            label(TYPES[i], 89f, at(y + 46), 44f * tall, if (active) ICE else PAPER)
            label("×${data[p + i]}", 526f, at(y + 47), 49f * tall, PAPER, Pen.RIGHT)
        }
        rule(52f, 560f, 591f)
        for (i in 0..2) {
            val y = 643f + 54 * i
            label(UPGRADES[i], 76f, at(y), 39f * tall, PAPER, width = 250f)
            for (k in 0..2) {
                val x = 345f + 65 * k
                box(x, at(y - 28), 56f, 24f * tall, BRASS, 3f)
                box(x + 3, at(y - 25), 50f, 18f * tall, if (k < data[p + 8 + i]) ICE else EBONY, 2f)
            }
        }

        pane(618f, 635f)
        caption("ITEMS", 935f, 300f)
        for (i in 0..2) {
            val y = 392f + 71f * i
            label(ITEMS[i], 664f, at(y), 45f * tall, PAPER, width = 414f)
            label("×${data[p + 5 + i]}", 1209f, at(y), 52f * tall, PAPER, Pen.RIGHT)
        }
        rule(645f, 1226f, 578f)
        for (i in 0..1) {
            val y = 649f + 79f * i
            label(RECORDS[i], 664f, at(y), 44f * tall, PAPER, width = 337f)
            label(data[p + 11 + i].toString(), 1209f, at(y), 52f * tall, GOLD, Pen.RIGHT, width = 176f)
        }
    }

    private fun Pen.pane(x: Float, w: Float) {
        border(x, 233f, w, 548f)
        pictures.part(canvas, "flowers", 0, 0, 248, 254, x, at(233f), w, 548f * tall)
        rule(x + 15, x + w - 15, 321f)
    }

    private fun Pen.border(x: Float, y: Float, w: Float, h: Float) {
        box(x, at(y), w, h * tall, BRASS, 14f)
        box(x + 5, at(y) + 5, w - 10, h * tall - 10, BLACK, 9f)
    }

    private fun Pen.rule(x: Float, end: Float, y: Float) = line(x, at(y), end, at(y), BRASS, 3f)
    private fun Pen.caption(s: String, x: Float, y: Float) {
        label(s, x, at(y), 39f * tall, GOLD, Pen.CENTER)
    }

    private fun Pen.number(s: String, x: Float, y: Float, size: Float, width: Float) {
        label(s, x, at(y), size * tall, PAPER, Pen.CENTER, width = width)
    }

    private companion object {
        val TYPES = listOf("Type-14", "Type-37", "Type-74", "Type-90")
        val UPGRADES = listOf("Range", "Speed", "Power")
        val ITEMS = listOf("Herbal Medicine", "Sacred Water", "Stone Mirror")
        val RECORDS = listOf("Photos Shot", "Ghosts Driven")
        const val EBONY = 0xff100d0b.toInt()
        const val BLACK = 0xff181211.toInt()
        const val BRASS = 0xff986b36.toInt()
        const val PAPER = 0xfff7e8c6.toInt()
        const val GOLD = 0xffe7ba79.toInt()
        const val ICE = 0xff8adeef.toInt()
        const val BLOOD = 0xffda5347.toInt()
    }
}
